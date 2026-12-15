import { randomUUID } from 'node:crypto'
import type { DuckDBConnection } from '@duckdb/node-api'

export async function installRetention(conn: DuckDBConnection) {
  // Empty until the user explicitly saves a policy. Old stores still honor CLI defaults.
  await conn.run('CREATE TABLE IF NOT EXISTS ps_retention (singleton BOOLEAN PRIMARY KEY CHECK (singleton), seconds DOUBLE NOT NULL CHECK (seconds >= 0))')
}

export async function storedRetention(conn: DuckDBConnection, fallback: number) {
  const row = (await conn.runAndReadAll('SELECT seconds FROM ps_retention WHERE singleton')).getRowObjects()[0]
  const seconds = row ? Number(row.seconds) : fallback
  if (!Number.isFinite(seconds) || seconds < 0) throw new Error('Invalid global retention policy')
  return seconds
}

// Both boundaries must use native microseconds. Millisecond truncation before the join
// would protect the wrong rows at a sub-millisecond experiment boundary.
const protectedRow = `EXISTS (
  SELECT 1 FROM ps_experiments AS e
  WHERE e.locked AND e.object_id = poll_data.object_id
    AND epoch_us(poll_data.ts) >= CAST(e.start_ms AS HUGEINT) * 1000
    AND epoch_us(poll_data.ts) < CAST(e.end_ms AS HUGEINT) * 1000
)`
type Predicate = { sql: string; params: Array<number | string> }
function deleteUnlocked(conn: DuckDBConnection, filter: Predicate) {
  return conn.run(`DELETE FROM poll_data WHERE (${filter.sql}) AND NOT ${protectedRow}`, filter.params)
}

export interface CleanupRange { deviceIds: number[]; startMs: number; endMs: number }
interface CleanupCounts { affectedRows: number; protectedRows: number }
interface Preview extends CleanupRange, CleanupCounts { token: string; expiresAt: number }
function badRequest(message: string) { return Object.assign(new Error(message), { statusCode: 400 }) }
function stale() { return Object.assign(new Error('预览已失效、历史或实验保护范围已变化，请重新预览。'), { statusCode: 409 }) }
function validId(id: number) { return Number.isSafeInteger(id) && id > 0 && id <= 2147483647 }
function filterRange(range: CleanupRange, inclusiveEnd: boolean): Predicate {
  const { deviceIds, startMs, endMs } = range
  if (!Array.isArray(deviceIds) || !deviceIds.length || !deviceIds.every(validId)
    || new Set(deviceIds).size !== deviceIds.length) throw badRequest('请选择有效设备。')
  if (![startMs, endMs].every(ms => Number.isSafeInteger(ms) && Math.abs(ms) <= 8640000000000000)
    || startMs > endMs || (!inclusiveEnd && startMs === endMs)) throw badRequest('历史时间范围无效。')
  return {
    sql: `object_id IN (${deviceIds.map(() => '?').join(',')}) AND ts >= CAST(? AS TIMESTAMP) AND ts ${inclusiveEnd ? '<=' : '<'} CAST(? AS TIMESTAMP)`,
    params: [...deviceIds, new Date(startMs).toISOString(), new Date(endMs).toISOString()],
  }
}

/** Counts and fingerprint share the same snapshot. No history row list kept on the JS heap. */
async function inspect(conn: DuckDBConnection, filter: Predicate) {
  const [row] = (await conn.runAndReadAll(`SELECT COUNT(*) AS total,
      COUNT(*) FILTER (WHERE guarded) AS protected_count,
      SUM(CAST(hash(rid, object_id, ts, area, address, slave_id, batch_id, raw_value, quality, guarded) AS HUGEINT)) AS fingerprint
    FROM (SELECT rowid AS rid, *, ${protectedRow} AS guarded FROM poll_data WHERE ${filter.sql})`, filter.params)).getRowObjects()
  const total = Number(row.total), protectedRows = Number(row.protected_count)
  if (!Number.isSafeInteger(total)) throw new RangeError('历史数量超出可确认范围。')
  return { affectedRows: total - protectedRows, protectedRows, fingerprint: String(row.fingerprint) }
}

async function remove(conn: DuckDBConnection, filter: Predicate, count: number) {
  if (count > 0 && (await deleteUnlocked(conn, filter)).rowsChanged !== count) throw stale()
}

/** The existing MCP time range is inclusive at both ends. */
export async function rangeCleanup(conn: DuckDBConnection, range: CleanupRange, dryRun: boolean) {
  const filter = filterRange(range, true)
  const { affectedRows, protectedRows } = await inspect(conn, filter)
  if (!dryRun) await remove(conn, filter, affectedRows)
  return { affectedRows, protectedRows }
}

export class HistoryCleanup {
  private readonly plans = new Map<string, Preview & { fingerprint: string }>()
  reset() { this.plans.clear() }

  async preview(conn: DuckDBConnection, range: CleanupRange): Promise<Preview> {
    const filter = filterRange(range, false)
    const { deviceIds, startMs, endMs } = range
    const { affectedRows, protectedRows, fingerprint } = await inspect(conn, filter)
    const now = Date.now()
    for (const [key, plan] of this.plans) if (plan.expiresAt <= now) this.plans.delete(key)
    if (this.plans.size >= 128) this.plans.delete(this.plans.keys().next().value!)
    const preview = { deviceIds: [...deviceIds], startMs, endMs, affectedRows, protectedRows, token: randomUUID(), expiresAt: now + 600000 }
    if (affectedRows > 0) this.plans.set(preview.token, { ...preview, deviceIds: [...deviceIds], fingerprint })
    return preview
  }

  async execute(conn: DuckDBConnection, token: string, confirmedRows: number) {
    const plan = this.plans.get(token)
    this.plans.delete(token)
    if (!plan || plan.expiresAt <= Date.now() || plan.affectedRows !== confirmedRows) throw stale()
    const filter = filterRange(plan, false)
    const current = await inspect(conn, filter)
    if (current.affectedRows !== plan.affectedRows || current.protectedRows !== plan.protectedRows || current.fingerprint !== plan.fingerprint) throw stale()
    await remove(conn, filter, plan.affectedRows)
    return { affectedRows: plan.affectedRows, protectedRows: plan.protectedRows }
  }
}

// Backups may contain durations beyond Date's range. Keep the cutoff exact in
// native microseconds, including histories imported from earlier database versions.
function expiry(now: number, seconds: number): Predicate {
  const cutoff = new Date(now - seconds * 1000)
  if (!Number.isNaN(cutoff.getTime())) return { sql: 'ts < CAST(? AS TIMESTAMP)', params: [cutoff.toISOString()] }
  if (!Number.isFinite(seconds)) throw new RangeError('Invalid retention duration')
  const whole = Math.trunc(seconds)
  const micros = BigInt(now) * 1000n - BigInt(whole) * 1000000n - BigInt(Math.trunc((seconds - whole) * 1000000))
  const floor = -(1n << 63n)
  return { sql: "(ts = TIMESTAMP '-infinity' OR epoch_us(ts) < CAST(? AS HUGEINT))", params: [(micros < floor ? floor : micros).toString()] }
}
type RetainedDevice = { id: number; dataRetainSeconds?: number | null }
export async function deleteExpired(conn: DuckDBConnection, global: number, devices: RetainedDevice[]) {
  const now = Date.now(), overrides: number[] = []
  for (const device of devices) {
    const seconds = device.dataRetainSeconds
    if (seconds == null) continue
    if (!validId(device.id) || !Number.isFinite(seconds) || seconds < 0) throw new RangeError('Invalid device retention policy')
    overrides.push(device.id)
    if (seconds > 0) {
      const cutoff = expiry(now, seconds)
      await deleteUnlocked(conn, { sql: 'object_id = ? AND ' + cutoff.sql, params: [device.id, ...cutoff.params] })
    }
  }
  if (global > 0) {
    const cutoff = expiry(now, global)
    if (overrides.length) {
      cutoff.sql += ` AND object_id NOT IN (${overrides.map(() => '?').join(',')})`
      cutoff.params.push(...overrides)
    }
    await deleteUnlocked(conn, cutoff)
  }
}
