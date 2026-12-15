import type { DuckDBStore } from './index.ts'
import { stat, statfs } from 'node:fs/promises'
import { dirname } from 'node:path'

const DAY = 86_400_000
async function sizes(path: string) {
  if (!path || path === ':memory:') return null
  try {
    const [file, wal] = await Promise.all([stat(path), stat(path + '.wal').catch((e: NodeJS.ErrnoException) => {
      if (e.code !== 'ENOENT') throw e
      return null
    })])
    return file.size + (wal?.size ?? 0)
  } catch { return null }
}

// Measure the real DuckDB file + WAL. Never extrapolate bytes from compressed row counts.
export async function sampleStorage(store: DuckDBStore, now = Date.now()) {
  const path = store.historyPath
  const bytes = await sizes(path)
  if (bytes == null || path !== store.historyPath) return
  await store.withHistoryWrite(async conn => {
    await conn.run('INSERT INTO ps_storage_samples VALUES (?, ?) ON CONFLICT DO NOTHING', [now, bytes])
    await conn.run('DELETE FROM ps_storage_samples WHERE measured_ms < ?', [now - 3 * DAY])
  })
}

export function storageOverview(store: DuckDBStore, now = Date.now()) {
  return store.withHistoryRead(async conn => {
    const path = store.historyPath
    const disk = path && path !== ':memory:' ? await statfs(dirname(path)).catch(() => null) : null
    const bytes = await sizes(path)
    const baseline = (await conn.runAndReadAll(
      'SELECT * FROM ps_storage_samples WHERE measured_ms BETWEEN ? AND ? ORDER BY measured_ms DESC LIMIT 1',
      [now - DAY - 3_660_000, now - DAY])).getRowObjects()[0]
    const rows = (await conn.runAndReadAll(`SELECT object_id, count(*) AS n,
        epoch_ms(min(ts)) AS first_ms, epoch_ms(max(ts)) AS last_ms,
        count(*) FILTER (WHERE ts >= epoch_ms(CAST(? AS BIGINT)) AND ts < epoch_ms(CAST(? AS BIGINT))) AS recent
        FROM poll_data GROUP BY object_id ORDER BY n DESC`, [now - DAY, now])).getRowObjects()
    return {
      now, bytes, freeBytes: disk ? disk.bavail * disk.bsize : null,
      deltaBytes: bytes != null && baseline ? bytes - Number(baseline.bytes) : null,
      baselineMs: baseline ? Number(baseline.measured_ms) : null,
      retention: store.getRetentionSeconds(),
      devices: rows.map(r => ({ id: Number(r.object_id), count: Number(r.n), recent: Number(r.recent),
        firstMs: Number(r.first_ms), lastMs: Number(r.last_ms) })),
    }
  })
}

export interface HistoryWindow { objectId: number; startMs: number; endMs: number }
const windowFilter = 'object_id = $objectId AND ts >= epoch_ms(CAST($startMs AS BIGINT)) AND ts < epoch_ms(CAST($endMs AS BIGINT))'

// Aggregate by distinct acquisition time on disk. The browser gets 24 bins and at most
// 100 holes per page, independent of the number of register words in a time window.
export function historyCoverage(store: DuckDBStore, range: HistoryWindow, gapMs: number, page: number) {
  return store.withHistoryRead(async conn => {
    const rows = (await conn.runAndReadAll(`WITH timeline AS (
      SELECT epoch_ms(ts) AS ms, count(*) AS n FROM poll_data WHERE ${windowFilter} GROUP BY ts
    ), edges AS (
      SELECT ms, n, lag(ms, 1, CAST($startMs AS BIGINT)) OVER (ORDER BY ms) AS prev
      FROM (SELECT * FROM timeline UNION ALL SELECT CAST($endMs AS BIGINT), 0)
    ), gaps AS (
      SELECT prev, ms, row_number() OVER (ORDER BY prev) AS i FROM edges WHERE ms - prev > $gapMs
    )
    SELECT 'bin' AS kind, floor((ms - $startMs) * 24.0 / ($endMs - $startMs)) AS idx,
       sum(n) AS n, min(ms) AS a, max(ms) AS b FROM edges WHERE n > 0 GROUP BY idx
    UNION ALL SELECT 'gap', i, 0, prev, ms FROM gaps WHERE i > $skip AND i <= $skip + 100
    UNION ALL SELECT 'total', 0, count(*), NULL, NULL FROM gaps ORDER BY idx`,
      { ...range, gapMs, skip: page * 100 })).getRowObjects()
    const bars = Array<number>(24).fill(0)
    const bins = rows.filter(r => r.kind === 'bin')
    for (const row of bins) bars[Number(row.idx)] = Number(row.n)
    return { ...range, gapMs, page, bars, count: bars.reduce((a, b) => a + b, 0),
      firstMs: bins.length ? Number(bins[0].a) : null, lastMs: bins.length ? Number(bins.at(-1)!.b) : null,
      gapCount: Number(rows.find(r => r.kind === 'total')?.n),
      gaps: rows.filter(r => r.kind === 'gap').map(r => ({ startMs: Number(r.a), endMs: Number(r.b) })) }
  })
}
