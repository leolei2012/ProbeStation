import type { Context } from 'cordis'
import { randomUUID } from 'node:crypto'
import z from 'schemastery'
import { DuckDBInstance, type DuckDBConnection } from '@duckdb/node-api'
import { localTs, areaForFunction, registerWidth, type ModbusArea, type ModbusFunctionCode } from '@probebench/core'
import { CurveSampler } from './curve-sampling.ts'
import { ensurePollDataSchema } from './schema.ts'
import { installExperiments } from './experiments.ts'
import { installRetention, storedRetention, HistoryCleanup, deleteExpired, rangeCleanup, type CleanupRange } from './history-cleanup.ts'
import { sourceKey, validSlaveId } from '../../core/src/sample-source.ts'
import { decodeHistoricalSample } from '../../core/src/history-integrity.ts'
import { HISTORY_EXPORT_RAW_LIMIT, type HistoryExportReadRange } from '../../core/src/history-export-policy.ts'
import type { SamplePersistenceStatus } from '../../core/src/sample-persistence.ts'
import { deviceRetentionPolicy, type DeviceRetentionPolicy } from '../../core/src/retention-policy.ts'
import { closeResourceDependents, registerResourceCleanup, throwCleanupErrors } from '../../core/src/resource-close.ts'

function rawTimestampMs(value: unknown): number {
  const text = String(value)
  return Date.parse(/[zZ]$|[+-]\d{2}:?\d{2}$/.test(text) ? text : text + 'Z')
}

/** Cordis plugin name. */
export const name = 'store'
export const inject = ['config']

/** Persistence plugin config, validated by schemastery. */
export interface Config {
  dbPath: string
  flushIntervalMs: number
  flushBatchSize: number
  retentionSeconds: number
  retentionCheckMs: number
}

export const Config: z<Config> = z.object({
  dbPath: z.string(),
  flushIntervalMs: z.number().default(5000),
  flushBatchSize: z.number().default(1000),
  retentionSeconds: z.number().default(2592000), // 全局默认保留 30 天；0 = 永久
  retentionCheckMs: z.number().default(300000), // 周期清理间隔 5 分钟；0 仅停定时器，其他清理触发仍生效
})

/** 一个原始 16 位字采样，按 Modbus 地址键控（类型只是显示方式，解码在消费端做）。 */
export interface PollPoint {
  objectId: number
  area: ModbusArea
  address: number
  timestamp: string
  rawValue: number
  quality: string
  batchId?: string | null
  slaveId?: number | null
}

/** In-memory identity only; not serializable ownership, a data snapshot or a configuration revision. */
export interface ExportReadHandle { readonly version: 1; readonly storeScope: string }
export class ExportReadHandleError extends Error {
  readonly code = 'EXPORT_READ_HANDLE_INVALID'
  constructor() { super('时序库导出读取句柄已失效或尚未就绪。'); this.name = 'ExportReadHandleError' }
}
interface OwnedExportRead { ready: Promise<DuckDBConnection>; validate: () => void }
export interface ExportChunk {
  rows: Array<{ ts: string; area: ModbusArea; address: number; rawValue: number; quality: string; slaveId: number | null; batchId: string | null; timestampMs: number }>
  lastTs: string | null
  timestampCount: number
  hasMore: boolean
}
export interface ExportSnapshot {
  rawRows: number
  timestamps: number
  batches(tsLimit: number): AsyncIterable<Map<number, ExportWord[]>>
}
export type ExportWord = Omit<ExportChunk['rows'][number], 'ts'> & { subMsUs?: number }

/** One scope for estimates, web exports, timestamp selection and row reads. */
function exportScope(ranges: readonly HistoryExportReadRange[] | undefined, params: Record<string, string | number | null>) {
  if (!ranges) return ''
  if (!ranges.length) return 'AND FALSE'
  const scopes = ranges.map((range, i) => {
    params[`exportArea${i}`] = range.area
    params[`exportStart${i}`] = range.startAddress
    params[`exportEnd${i}`] = range.endAddress
    params[`exportSlave${i}`] = range.slaveId ?? null
    params[`exportFrom${i}`] = range.validFromMs == null ? null : new Date(range.validFromMs).toISOString()
    params[`exportTo${i}`] = range.validToMs == null ? null : new Date(range.validToMs).toISOString()
    return `($exportArea${i}, $exportStart${i}, $exportEnd${i}, CAST($exportSlave${i} AS INTEGER),
       CAST($exportFrom${i} AS TIMESTAMP), CAST($exportTo${i} AS TIMESTAMP))`
  })
  return `AND EXISTS (SELECT 1 FROM (VALUES ${scopes.join(',')}) AS scope(area, lo, hi, slave_id, valid_from, valid_to)
    WHERE scope.area = poll_data.area AND poll_data.address BETWEEN scope.lo AND scope.hi
      AND (scope.slave_id IS NULL OR poll_data.slave_id = scope.slave_id OR poll_data.slave_id IS NULL)
      AND (scope.valid_from IS NULL OR poll_data.ts >= scope.valid_from)
      AND (scope.valid_to IS NULL OR poll_data.ts < scope.valid_to))`
}
export class StoreClosedError extends Error {
  readonly code = 'STORE_CLOSED'
  constructor() { super('Store is closing or closed'); this.name = 'StoreClosedError' }
}

/**
 * Columnar time-series store (DuckDB) with an in-memory hot buffer.
 * The hot tier serves latest snapshots without touching disk; the cold tier
 * flushes batches into a single `poll_data` table.
 */
export class DuckDBStore {
  private ready: Promise<DuckDBConnection>
  private instance: DuckDBInstance | null = null
  private buffer: PollPoint[] = []
  private readonly latest = new Map<string, { rawValue: number; quality: string; timestamp: string; batchId?: string | null; slaveId?: number | null }>()
  private readonly sources = new Map<string, Set<number | null>>()
  private flushTimer: NodeJS.Timeout | null = null
  private retentionTimer: NodeJS.Timeout | null = null
  private dbPath: string
  private retentionSeconds: number
  private readonly cleanupPlans = new HistoryCleanup()
  private backupActive = false
  private deferredRetention = false
  private mutations: Promise<unknown> = Promise.resolve()
  private persistenceError: unknown = null
  private initError: unknown = null
  private switching = false
  private exportReadScope = randomUUID()
  private exportReadBlocked = false
  private exportReadHandles = new WeakMap<ExportReadHandle, { scope: string; ready: Promise<DuckDBConnection> }>()
  private initialization: 'opening' | 'ready' | 'failed' = 'opening'
  private flushing = false
  private lastCommitAt: string | null = null
  private lastFailureAt: string | null = null
  private closing = false
  private closeTask: Promise<void> | undefined
  private reopening: Promise<void> | undefined
  private readonly reads = new Set<Promise<unknown>>()
  private assertOpen(): void { if (this.closing) throw new StoreClosedError() }
  private read<T>(action: () => Promise<T>): Promise<T> {
    if (this.closing) return Promise.reject(new StoreClosedError())
    if (this.switching) return Promise.reject(new Error('Store is reopening'))
    const task = Promise.resolve().then(action)
    this.reads.add(task)
    void task.then(() => this.reads.delete(task), () => this.reads.delete(task))
    return task
  }
  /** Called inside an admitted read; the page's SELECTs share one MVCC snapshot. */
  private async pageSnapshot<T>(action: (conn: DuckDBConnection) => Promise<T>): Promise<T> {
    await this.mutations
    return this.historyTransaction(action)
  }
  /** Callbacks must not start a nested transaction or retain the connection. */
  private async historyTransaction<T>(action: (conn: DuckDBConnection) => Promise<T>, readOnly = false): Promise<T> {
    await this.ready
    const conn = await this.instance!.connect(), errors: unknown[] = []
    let begun = false, value: T | undefined
    try {
      await conn.run(readOnly ? 'BEGIN TRANSACTION READ ONLY' : 'BEGIN TRANSACTION'); begun = true
      value = await action(conn)
      await conn.run('COMMIT'); begun = false
    } catch (error) {
      errors.push(error)
      if (begun) try { await conn.run('ROLLBACK') } catch (rollback) { errors.push(rollback) }
    }
    try { conn.closeSync() } catch (cleanup) { errors.push(cleanup) }
    throwCleanupErrors(errors, 'History transaction and cleanup failed')
    return value!
  }
  /** A committed, read-only MVCC snapshot. Reopen and shutdown wait for the callback. */
  withHistoryRead<T>(action: (conn: DuckDBConnection) => Promise<T>): Promise<T> {
    return this.read(async () => {
      await this.mutations
      return this.historyTransaction(action, true)
    })
  }
  /** Backup only. Drain earlier maintenance and defer new deletions while copying. */
  async withHistorySnapshot<T>(action: (conn: DuckDBConnection) => Promise<T>): Promise<T> {
    const task = this.withFlushedHistory(action, false)
    this.backupActive = true
    try { return await task } finally {
      this.backupActive = false
      if (this.deferredRetention && !this.closing && !this.switching) this.background(this.cleanup())
      this.deferredRetention = false
    }
  }
  /** Mutations share the same queue as sample writes, retention and experiment locks. */
  withHistoryWrite<T>(action: (conn: DuckDBConnection) => Promise<T>): Promise<T> {
    if (this.switching) return Promise.reject(new Error('Store is reopening'))
    return this.mutate(() => this.historyTransaction(action))
  }
  /** Recovery snapshot only; an uncertain transaction must be investigated before any replay. */
  getPendingPoints(): PollPoint[] { return this.buffer.map(point => ({ ...point })) }
  /** Idempotent, terminal shutdown. Failed writes remain in memory and close errors are not swallowed. */
  close(): Promise<void> {
    if (this.closeTask) return this.closeTask
    this.closing = true
    if (this.flushTimer) clearInterval(this.flushTimer)
    if (this.retentionTimer) clearInterval(this.retentionTimer)
    this.flushTimer = this.retentionTimer = null
    this.exportReadBlocked = true; this.exportReadScope = randomUUID(); this.exportReadHandles = new WeakMap()
    return this.closeTask = this.finishClose()
  }
  private async finishClose(): Promise<void> {
    const errors = await closeResourceDependents(this)
    try { await this.reopening } catch (error) { errors.push(error) }
    await this.mutations
    await Promise.allSettled([...this.reads])
    let connection: DuckDBConnection | undefined
    try { connection = await this.ready } catch (error) { errors.push(error) }
    if (connection) {
      try { await this.flushPending(true) } catch (error) { errors.push(error) }
      if (this.persistenceError != null) errors.push(this.persistenceError)
    }
    try { connection?.closeSync() } catch (error) { errors.push(error) }
    try { this.instance?.closeSync() } catch (error) { errors.push(error) }
    this.instance = null
    throwCleanupErrors(errors, 'Store shutdown failed; inspect pending samples and cleanup errors')
  }
  private background(task: Promise<unknown>): void {
    void task.catch(error => this.onError(error instanceof Error ? error : new Error(String(error))))
  }
  getPersistenceStatus() {
    return { pendingRows: this.buffer.length, error: this.persistenceError == null ? null : String(this.persistenceError) }
  }
  private pendingRows(objectId?: number) {
    if (objectId === undefined) return this.buffer.length
    let count = 0
    for (const point of this.buffer) if (point.objectId === objectId) count++
    return count
  }
  /** Memory metadata only. The write state is shared by the service, counts may be device-filtered. */
  getSamplePersistenceStatus(objectId?: number): SamplePersistenceStatus {
    if (objectId !== undefined && (!Number.isSafeInteger(objectId) || objectId < 1)) throw new Error('Invalid persistence scope')
    if (this.closing) return Object.freeze({ version: 1, available: false, objectId: objectId ?? null })
    const failure = this.initialization === 'failed' ? 'initialization-failed' : this.initError != null ? 'write-uncertain' : this.persistenceError != null ? 'flush-failed' : null
    const phase = this.switching ? 'switching' : this.initialization === 'opening' ? 'initializing' : this.initError != null ? 'blocked' : this.persistenceError != null ? 'failed' : 'ready'
    return Object.freeze({ version: 1, available: true, objectId: objectId ?? null, stateScope: 'service', checkedAt: new Date().toISOString(), phase, failure, flushing: this.flushing, pendingRows: this.pendingRows(objectId), globalPendingRows: this.buffer.length, lastCommitAt: this.lastCommitAt, lastFailureAt: this.lastFailureAt })
  }
  private mutate<T>(action: () => Promise<T>, duringClose = false): Promise<T> {
    if (this.closing && !duringClose) return Promise.reject(new StoreClosedError())
    const result = this.mutations.then(action)
    this.mutations = result.catch(() => {})
    return result
  }

  constructor(private readonly config: Config, private readonly cfg?: any, private readonly onError: (error: Error) => void = error => console.error('[store]', error)) {
    this.dbPath = config.dbPath
    this.retentionSeconds = config.retentionSeconds
    this.ready = this.init()
    this.background(this.ready)
    if (this.config.flushIntervalMs > 0) {
      this.flushTimer = setInterval(() => { if (!this.switching) this.background(this.flush()) }, this.config.flushIntervalMs)
    }
    if (this.config.retentionCheckMs > 0) {
      this.retentionTimer = setInterval(() => { if (!this.switching) this.background(this.cleanup()) }, this.config.retentionCheckMs)
    }
    this.background(this.ready.then(() => { if (!this.closing) return this.cleanup() }))
  }

  private async init(): Promise<DuckDBConnection> {
    let instance: DuckDBInstance | undefined
    let conn: DuckDBConnection | undefined
    try {
      instance = await DuckDBInstance.create(this.dbPath)
      this.instance = instance
      conn = await instance.connect()
      await ensurePollDataSchema(conn)
      await installExperiments(conn)
      await installRetention(conn)
      this.retentionSeconds = await storedRetention(conn, this.config.retentionSeconds)
      this.initialization = 'ready'
      return conn
    } catch (error) {
      this.initError = this.persistenceError = error
      this.initialization = 'failed'; this.lastFailureAt = new Date().toISOString()
      const errors: unknown[] = [error]
      try { conn?.closeSync() } catch (cleanup) { errors.push(cleanup) }
      try { instance?.closeSync() } catch (cleanup) { errors.push(cleanup) }
      this.instance = null
      throwCleanupErrors(errors, 'Store initialization and cleanup failed')
      throw error
    }
  }

  /** 切换工作区：冲刷旧缓冲、关闭旧连接，重开新库并清空热层。 */
  async reopen(dbPath: string): Promise<void> {
    this.assertOpen()
    if (this.switching) throw new Error('Store is already reopening')
    const task = this.reopenStore(dbPath)
    this.reopening = task
    try { await task } finally { if (this.reopening === task) this.reopening = undefined }
  }
  private async reopenStore(dbPath: string): Promise<void> {
    this.exportReadBlocked = true; this.exportReadScope = randomUUID(); this.exportReadHandles = new WeakMap()
    this.switching = true
    try {
      await this.flush()
      await this.mutations
      await Promise.allSettled([...this.reads])
      const old = await this.ready
      old.closeSync()
      this.instance?.closeSync()
      this.instance = null
      this.latest.clear(); this.sources.clear()
      this.cleanupPlans.reset()
      this.dbPath = dbPath
      this.initError = this.persistenceError = null
      this.initialization = 'opening'; this.lastCommitAt = this.lastFailureAt = null
      this.ready = this.init()
      await this.ready
      this.exportReadBlocked = false
    } finally { this.switching = false }
    if (!this.closing) this.background(this.cleanup())
  }

  /** Enqueue points into the hot buffer; auto-flush when the batch is full. */
  write(points: PollPoint[]): void {
    this.assertOpen()
    if (this.switching) throw new Error('Store is reopening')
    if (this.initError) throw this.initError
    for (const p of points) {
      if (p.slaveId != null && !validSlaveId(p.slaveId)) throw new Error('PollPoint.slaveId must be an integer byte or null')
      if (!p.area) throw new Error('PollPoint.area is required')
      if (p.batchId != null && typeof p.batchId !== 'string') throw new Error('PollPoint.batchId must be a string or null')
    }
    for (const p of points) {
      const area = p.area
      this.buffer.push({ ...p })
      const key = `${p.objectId}:${area}:${p.address}`, slaveId = p.slaveId ?? null
      const value = { rawValue: p.rawValue, quality: p.quality, timestamp: p.timestamp, ...(p.batchId !== undefined ? { batchId: p.batchId } : {}), slaveId }
      this.latest.set(sourceKey(p.objectId, area, p.address, slaveId), value)
      const sources = this.sources.get(key) ?? new Set<number | null>()
      sources.add(slaveId); this.sources.set(key, sources)
      if (sources.size === 1) this.latest.set(key, value)
      else this.latest.delete(key)
    }
    if (this.buffer.length >= this.config.flushBatchSize) this.background(this.flush())
  }

  /** Flush buffered points to DuckDB. */
  async flush(): Promise<void> {
    this.assertOpen()
    return this.flushPending()
  }
  private async flushPending(duringClose = false): Promise<void> {
    await this.mutate(async () => {
      let conn: DuckDBConnection | undefined
      const errors: unknown[] = []
      try {
        if (this.initError) throw this.initError
        await this.ready
        const batch = this.buffer.slice()
        if (!batch.length) return
        this.flushing = true
        // Readers on the main connection see only committed batches between chunks.
        conn = await this.instance!.connect()
        await conn.run('BEGIN TRANSACTION')
        try {
          for (let offset = 0; offset < batch.length; offset += 500) {
            const values: Array<string | number | null> = []
            const rows = batch.slice(offset, offset + 500).map(p => {
              values.push(p.objectId, p.area, p.address, p.timestamp, p.rawValue, p.quality, p.batchId ?? null, p.slaveId ?? null)
              return '(?, ?, ?, CAST(? AS TIMESTAMP), ?, ?, ?, ?)'
            })
            await conn.run(`INSERT INTO poll_data (object_id, area, address, ts, raw_value, quality, batch_id, slave_id) VALUES ${rows.join(',')}`, values)
          }
          await conn.run('COMMIT')
        } catch (error) {
          try { await conn.run('ROLLBACK') } catch (rollback) {
            this.initError = new AggregateError([error, rollback], 'poll_data write outcome uncertain; reopen with a new store after investigation')
            throw this.initError
          }
          throw error
        }
        this.buffer.splice(0, batch.length)
        this.persistenceError = null
        this.lastCommitAt = new Date().toISOString()
      } catch (error) { errors.push(error) }
      finally {
        this.flushing = false
        try { conn?.closeSync() } catch (error) { errors.push(error) }
      }
      if (errors.length) {
        this.persistenceError = errors.length === 1 ? errors[0] : new AggregateError(errors, 'Sample write and writer cleanup failed')
        this.lastFailureAt = new Date().toISOString(); throw this.persistenceError
      }
    }, duringClose)
  }

  get historyPath(): string { return this.dbPath }
  get historyScope(): string { return this.exportReadScope }
  get retentionCheckMs(): number { return this.config.retentionCheckMs }

  private assertMaintenanceAvailable() {
    this.assertOpen()
    if (this.switching || this.backupActive) throw Object.assign(new Error('历史库正在备份或切换，请稍后再试。'), { statusCode: 409 })
  }

  /** Keep the flush and its dependent operation on the same history store. */
  private withFlushedHistory<T>(action: (conn: DuckDBConnection) => Promise<T>, writable: boolean): Promise<T> {
    this.assertMaintenanceAvailable()
    const flushed = this.flush()
    const afterFlush = async () => {
      await flushed
      return this.historyTransaction(action, !writable)
    }
    return writable ? this.mutate(afterFlush) : this.read(afterFlush)
  }
  async previewHistoryCleanup(range: CleanupRange) {
    return this.withFlushedHistory(conn => this.cleanupPlans.preview(conn, range), false)
  }
  async confirmHistoryCleanup(token: string, confirmedRows: number) {
    return this.withFlushedHistory(conn => this.cleanupPlans.execute(conn, token, confirmedRows), true)
  }

  /** The MCP contract includes both endpoints, including a single timestamp. */
  async deleteHistory(objectId: number, start: string, end: string, dryRun = true) {
    const from = new Date(start), to = new Date(end)
    if (!Number.isFinite(from.getTime()) || !Number.isFinite(to.getTime()) || from > to) throw new Error('历史时间范围无效')
    if (typeof dryRun !== 'boolean') throw new Error('Invalid dryRun')
    const range = { deviceIds: [objectId], startMs: from.getTime(), endMs: to.getTime() }
    const counts = await this.withFlushedHistory(conn => rangeCleanup(conn, range, dryRun), !dryRun)
    return { objectId, start: from.toISOString(), end: to.toISOString(), dryRun, ...counts }
  }

  getRetentionSeconds(): number { return this.retentionSeconds }

  /** Persist only explicit changes. A failed transaction leaves the old policy in effect. */
  async setRetentionSeconds(seconds: number, check?: () => void): Promise<void> {
    this.assertMaintenanceAvailable()
    if (!Number.isFinite(seconds) || seconds < 0) throw new RangeError('Invalid retention duration')
    const next = Math.floor(seconds)
    return this.mutate(async () => {
      await this.historyTransaction(async conn => {
        check?.()
        await conn.run('INSERT OR REPLACE INTO ps_retention VALUES (TRUE, CAST(? AS DOUBLE))', [String(next)])
        await deleteExpired(conn, next, this.cfg?.listObjects() ?? [])
        check?.()
      })
      this.retentionSeconds = next
    })
  }

  /** Keep SQLite policy edits ordered with DuckDB cleanup. The next retention run applies them. */
  async setDeviceRetentionSeconds(deviceId: number, seconds: number | null, check?: () => void) {
    this.assertMaintenanceAvailable()
    if (!Number.isSafeInteger(deviceId) || deviceId < 1 || (seconds !== null && (!Number.isSafeInteger(seconds) || seconds < 0))) throw new RangeError('Invalid device retention')
    return this.mutate(async () => {
      await this.ready
      check?.()
      if (!this.cfg?.getObject(deviceId)) throw Object.assign(new Error('设备已不存在。'), { statusCode: 409 })
      this.cfg.updateObject(deviceId, { dataRetainSeconds: seconds })
    })
  }

  /** Global default and nullable per-device overrides. Zero means forever. */
  async cleanup(): Promise<void> {
    this.assertOpen()
    if (this.backupActive) { this.deferredRetention = true; return }
    if (this.switching) return
    return this.withHistoryWrite(conn => deleteExpired(conn, this.retentionSeconds, this.cfg?.listObjects() ?? []))
  }

  /** Standard CHECKPOINT never forcibly interrupts a reader or drops live samples. */
  async checkpointHistory() {
    this.assertMaintenanceAvailable()
    const flushed = this.flush()
    return this.mutate(async () => {
      await flushed
      const conn = await this.ready
      const space = async () => {
        const [row] = (await conn.runAndReadAll('SELECT block_size, total_blocks, free_blocks FROM pragma_database_size() WHERE database_name = current_database()')).getRowObjects()
        return { bytes: Number(row.total_blocks) * Number(row.block_size), reusableBytes: Number(row.free_blocks) * Number(row.block_size) }
      }
      const before = await space()
      await conn.run('CHECKPOINT')
      return { before, after: await space() }
    })
  }

  /** Query the cold tier for all addresses of one object over a time range. */
  /** 把外部传入的 start/end（可能带 Z 的 UTC，或无时区的本地时间）归一成 UTC ISO，供 SQL 比较。 */
  private normalizeToUtc(s: string): string {
    if (!s) return ''
    const d = new Date(s)
    if (Number.isNaN(d.getTime())) return s
    // 无时区后缀视为服务器本地时间 → 转 UTC；带 Z/±offset 由 Date 直接解析为绝对时刻
    return d.toISOString()
  }

  async queryObject(
    objectId: number, start: string, end: string, limit?: number,
  ): Promise<Array<{ ts: string; area: ModbusArea; address: number; rawValue: number; quality: string; slaveId: number | null; batchId: string | null; timestampMs: number }>> {
    const limitClamped = limit != null ? Math.max(1, Math.min(200000, Math.trunc(limit))) : 200000
    return this.readObjectRows(objectId, start, end, limitClamped)
  }

  /** Export-only lookahead. Ordinary raw-query limits remain unchanged. */
  async queryObjectForExport(objectId: number, start: string, end: string, ranges?: readonly HistoryExportReadRange[]) {
    this.assertOpen()
    if (ranges?.length === 0) return []
    if (this.buffer.length) await this.flush()
    return this.readObjectRows(objectId, start, end, HISTORY_EXPORT_RAW_LIMIT + 1, ranges)
  }

  private assertExportReadReady() {
    if (this.closing || this.switching || this.exportReadBlocked || this.initialization !== 'ready' || this.initError) throw new ExportReadHandleError()
  }
  captureExportReadHandle(): ExportReadHandle {
    this.assertExportReadReady()
    const handle = Object.freeze({ version: 1 as const, storeScope: this.exportReadScope })
    this.exportReadHandles.set(handle, { scope: this.exportReadScope, ready: this.ready }); return handle
  }
  private exportReadOwner(handle: ExportReadHandle) {
    this.assertExportReadReady()
    const owner = handle && typeof handle === 'object' ? this.exportReadHandles.get(handle) : undefined
    if (!owner || owner.scope !== this.exportReadScope || owner.ready !== this.ready) throw new ExportReadHandleError()
    return owner
  }
  /** Metadata-only ownership check; does not wait, query, flush or hold a connection open. */
  validateExportReadHandle(handle: ExportReadHandle): void { this.exportReadOwner(handle) }
  /** Optional guarded path. Existing export callers keep their original semantics. */
  async queryObjectForExportWithHandle(handle: ExportReadHandle, objectId: number, start: string, end: string, ranges?: readonly HistoryExportReadRange[]) {
    const owner = this.exportReadOwner(handle)
    if (ranges?.length === 0) return []
    const captured = ranges && Object.freeze(ranges.map(range => Object.freeze({ ...range })))
    return this.readObjectRows(objectId, start, end, HISTORY_EXPORT_RAW_LIMIT + 1, captured, { ready: owner.ready, validate: () => { this.exportReadOwner(handle) } })
  }

  private async readObjectRows(objectId: number, start: string, end: string, limit: number, ranges?: readonly HistoryExportReadRange[], owned?: OwnedExportRead): Promise<Array<{ ts: string; area: ModbusArea; address: number; rawValue: number; quality: string; slaveId: number | null; batchId: string | null; timestampMs: number }>> {
    return this.read(async () => {
      try {
        owned?.validate()
        await this.mutations
        owned?.validate()
        const conn = await (owned?.ready ?? this.ready)
        owned?.validate()
        const startUtc = this.normalizeToUtc(start)
        const endUtc = this.normalizeToUtc(end)
        const params: Record<string, string | number | null> = { objectId, start: startUtc, end: endUtc, limit }
        const selected = exportScope(ranges, params)
        owned?.validate()
        const reader = await conn.runAndReadAll(
          `SELECT ts, area, address, raw_value, quality, batch_id, slave_id FROM poll_data
         WHERE object_id = $objectId AND ts >= $start AND ts <= $end
         ${selected}
         ORDER BY ts
         LIMIT $limit`,
          params,
        )
        owned?.validate()
        const rows = reader.getRowObjects() as Array<{ ts: unknown; area: unknown; address: unknown; raw_value: unknown; quality: unknown; batch_id: unknown; slave_id: unknown }>
        const result = rows.map(r => ({ ts: localTs(String(r.ts)), timestampMs: rawTimestampMs(r.ts), area: String(r.area ?? 'holding-register') as ModbusArea, address: Number(r.address), rawValue: Number(r.raw_value), quality: String(r.quality ?? ''), slaveId: r.slave_id == null ? null : Number(r.slave_id), batchId: r.batch_id == null ? null : String(r.batch_id) }))
        owned?.validate(); return result
      } catch (error) { owned?.validate(); throw error }
    })
  }

  private async countExportRows(conn: DuckDBConnection, objectId: number, start: string, end: string, ranges?: readonly HistoryExportReadRange[], endExclusive = false) {
    const params = { objectId, start: this.normalizeToUtc(start), end: this.normalizeToUtc(end) }
    const selected = exportScope(ranges, params)
    const reader = await conn.runAndReadAll(
      `SELECT COUNT(*) AS raw_rows, COUNT(DISTINCT ts) AS ts_count FROM poll_data
       WHERE object_id = $objectId AND ts >= $start AND ts ${endExclusive ? '<' : '<='} $end ${selected}`,
      params,
    )
    const row = reader.getRowObjects()[0]
    return { rawRows: Number(row.raw_rows), timestamps: Number(row.ts_count) }
  }

  /** Preflight counts can change before the job starts. Use the job snapshot for reconciliation. */
  async countObjectForExport(objectId: number, start: string, end: string, ranges?: readonly HistoryExportReadRange[]) {
    this.assertOpen()
    if (ranges?.length === 0) return { rawRows: 0, timestamps: 0 }
    return this.read(async () => {
      if (this.buffer.length) await this.flush()
      await this.mutations
      return this.countExportRows(await this.ready, objectId, start, end, ranges)
    })
  }

  /** One scan for the export preview. A gap means no timestamps for this scope,
   * not necessarily a communication problem (the sampling period may be long). */
  async previewExportRows(objectId: number, start: string, end: string, ranges?: readonly HistoryExportReadRange[]) {
    const params = { objectId, start: this.normalizeToUtc(start), end: this.normalizeToUtc(end) }
    const selected = exportScope(ranges, params)
    return this.read(async () => {
      if (this.buffer.length) await this.flush()
      await this.mutations
      const conn = await this.ready
      const result = await conn.runAndReadAll(`
        WITH ticks AS (
          SELECT epoch_ms(ts) AS ms, COUNT(*) AS words FROM poll_data
          WHERE object_id = $objectId AND ts >= $start AND ts < $end ${selected}
          GROUP BY ts
        ), timeline AS (
          SELECT *, lag(ms) OVER (ORDER BY ms) AS prev_ms FROM ticks
        ), totals AS (
          SELECT SUM(words) AS raw_rows, COUNT(*) AS timestamps, MIN(ms) AS first_ms, MAX(ms) AS last_ms,
            COUNT(*) FILTER (WHERE ms - prev_ms > 60000) AS gap_count FROM timeline
        ), gaps AS (
          SELECT prev_ms, ms FROM timeline WHERE ms - prev_ms > 60000
          ORDER BY ms - prev_ms DESC, ms LIMIT 20
        )
        SELECT * FROM totals LEFT JOIN gaps ON TRUE ORDER BY ms`, params)
      const rows = result.getRowObjects()
      const row = rows[0]
      return {
        rawRows: Number(row.raw_rows ?? 0), timestamps: Number(row.timestamps),
        firstMs: row.first_ms == null ? null : Number(row.first_ms),
        lastMs: row.last_ms == null ? null : Number(row.last_ms),
        gapCount: Number(row.gap_count),
        gaps: rows.filter(r => r.ms != null).map(r => ({ beforeMs: Number(r.prev_ms), afterMs: Number(r.ms) })),
      }
    })
  }

  /** Hold a single MVCC snapshot across all batches, including the authoritative count. */
  async withExportSnapshot<T>(
    objectId: number, start: string, end: string, ranges: readonly HistoryExportReadRange[] | undefined,
    consume: (snapshot: ExportSnapshot) => Promise<T>,
    endExclusive = false,
  ): Promise<T> {
    const scope = ranges?.map(range => ({ ...range }))
    return this.read(async () => {
      if (this.buffer.length) await this.flush()
      return this.pageSnapshot(async conn => {
        const totals = await this.countExportRows(conn, objectId, start, end, scope, endExclusive)
        return consume({
          ...totals,
          batches: tsLimit => this.streamExportRows(conn, objectId, start, end, scope, tsLimit, endExclusive),
        })
      })
    })
  }

  /** A single ordered scan keeps all words together even at native DuckDB chunk boundaries. */
  private async *streamExportRows(
    conn: DuckDBConnection, objectId: number, start: string, end: string, ranges: readonly HistoryExportReadRange[] | undefined, tsLimit: number,
    endExclusive: boolean,
  ) {
    const params = { objectId, start: this.normalizeToUtc(start), end: this.normalizeToUtc(end) }
    const selected = exportScope(ranges, params)
    const result = await conn.stream(
      `SELECT epoch_ms(ts) AS ms, CAST(epoch_us(ts) % 1000 AS INTEGER) AS sub_ms_us,
              area, address, raw_value, quality, batch_id, slave_id FROM poll_data
       WHERE object_id = $objectId AND ts >= $start AND ts ${endExclusive ? '<' : '<='} $end ${selected}
       ORDER BY ts`,
      params,
    )
    let batch = new Map<number, ExportWord[]>()
    for await (const rows of result.yieldRowObjects()) {
      for (const row of rows) {
        const timestampMs = Number(row.ms)
        const subMsUs = Number(row.sub_ms_us)
        let words = batch.get(timestampMs)
        // Imported DuckDB history may contain multiple distinct timestamps in one
        // millisecond. Start a new batch rather than merging unrelated register words.
        if (words && words[0].subMsUs !== subMsUs) {
          yield batch
          batch = new Map()
          words = undefined
        }
        if (!words) {
          if (batch.size >= tsLimit) {
            yield batch
            batch = new Map()
          }
          words = []
          batch.set(timestampMs, words)
        }
        words.push({
          timestampMs, subMsUs, area: String(row.area) as ModbusArea, address: Number(row.address), rawValue: Number(row.raw_value),
          quality: String(row.quality ?? ''), slaveId: row.slave_id == null ? null : Number(row.slave_id),
          batchId: row.batch_id == null ? null : String(row.batch_id),
        })
      }
    }
    if (batch.size) yield batch
  }

  /** Standalone readers still receive a consistent page when rows are added or deleted. */
  async queryObjectExportChunk(
    objectId: number, start: string, end: string, afterTs: string | null, tsLimit = 2000, ranges?: readonly HistoryExportReadRange[],
  ): Promise<ExportChunk> {
    return this.read(() => this.pageSnapshot(conn => this.readExportChunk(conn, objectId, start, end, afterTs, tsLimit, ranges)))
  }

  private async readExportChunk(
    conn: DuckDBConnection, objectId: number, start: string, end: string, afterTs: string | null, tsLimit: number, ranges?: readonly HistoryExportReadRange[],
  ): Promise<ExportChunk> {
    const batchTs = Math.max(1, Math.min(20_000, Math.trunc(tsLimit) || 2000))
    const scopeParams: Record<string, string | number | null> = { objectId }
    const selected = exportScope(ranges, scopeParams)
    const tsReader = await conn.runAndReadAll(
      `SELECT DISTINCT ts FROM poll_data
       WHERE object_id = $objectId AND ts >= $start AND ts <= $end
         AND ($afterTs IS NULL OR ts > CAST($afterTs AS TIMESTAMP)) ${selected}
       ORDER BY ts ASC LIMIT $limitPlusOne`,
      { ...scopeParams, start: this.normalizeToUtc(start), end: this.normalizeToUtc(end), afterTs, limitPlusOne: batchTs + 1 },
    )
    const rawTs = tsReader.getRowObjects().map(r => String(r.ts))
    if (rawTs.length === 0) return { rows: [], lastTs: null, timestampCount: 0, hasMore: false }
    const hasMore = rawTs.length > batchTs
    const timestampCount = Math.min(batchTs, rawTs.length)
    const lastTs = rawTs[timestampCount - 1]
    const rowReader = await conn.runAndReadAll(
      `SELECT ts, area, address, raw_value, quality, batch_id, slave_id FROM poll_data
       WHERE object_id = $objectId
         AND ts >= CAST($minTs AS TIMESTAMP)
         AND ts <= CAST($maxTs AS TIMESTAMP)
         ${selected}
       ORDER BY ts ASC`,
      { ...scopeParams, minTs: rawTs[0], maxTs: lastTs },
    )
    const rows = rowReader.getRowObjects().map(r => ({
      ts: localTs(String(r.ts)),
      timestampMs: rawTimestampMs(r.ts),
      area: String(r.area ?? 'holding-register') as ModbusArea,
      address: Number(r.address),
      rawValue: Number(r.raw_value),
      quality: String(r.quality ?? ''),
      slaveId: r.slave_id == null ? null : Number(r.slave_id),
      batchId: r.batch_id == null ? null : String(r.batch_id),
    }))
    return { rows, lastTs, timestampCount, hasMore }
  }

  /** 全局快照主键为 objectId:slave:slaveId:area:address；旧别名仅单一已观测来源保留。timestamp 输出为服务器本地时间。 */
  getLatest(): Record<string, { rawValue: number; quality: string; timestamp: string; timestampMs?: number; batchId?: string | null; slaveId?: number | null }> {
    const out: Record<string, { rawValue: number; quality: string; timestamp: string; timestampMs?: number; batchId?: string | null; slaveId?: number | null }> = {}
    for (const [k, v] of this.latest) out[k] = { ...v, timestamp: localTs(v.timestamp), timestampMs: Date.parse(v.timestamp) }
    return out
  }

  /** 单设备、单数据区的最新快照（按地址键控）。timestamp 输出为服务器本地时间。 */
  getLatestByObject(objectId: number, area: ModbusArea, slaveId?: number): Record<number, { rawValue: number; quality: string; timestamp: string; timestampMs?: number; batchId?: string | null; slaveId?: number | null }> {
    const out: Record<number, { rawValue: number; quality: string; timestamp: string; timestampMs?: number; batchId?: string | null; slaveId?: number | null }> = {}
    const prefix = slaveId === undefined ? `${objectId}:${area}:` : `${objectId}:slave:${slaveId}:${area}:`
    for (const [k, v] of this.latest) {
      if (k.startsWith(prefix)) out[Number(k.slice(prefix.length))] = { ...v, timestamp: localTs(v.timestamp), timestampMs: Date.parse(v.timestamp) }
    }
    return out
  }

  /** 单设备四数据区快照，主键为 slave:slaveId:area:address；单一来源保留旧别名。timestamp 输出为服务器本地时间。 */
  getLatestByObjectAll(objectId: number): Record<string, { rawValue: number; quality: string; timestamp: string; timestampMs?: number; batchId?: string | null; slaveId?: number | null }> {
    const out: Record<string, { rawValue: number; quality: string; timestamp: string; timestampMs?: number; batchId?: string | null; slaveId?: number | null }> = {}
    const prefix = objectId + ':'
    for (const [k, v] of this.latest) {
      if (!k.startsWith(prefix)) continue
      const key = k.slice(prefix.length)
      out[key] = { ...v, timestamp: localTs(v.timestamp), timestampMs: Date.parse(v.timestamp) }
    }
    return out
  }

  /**
   * 按「时间戳」分页查询单设备历史原始点（冷层）。原始点每地址一行，同一时间戳下会有多条；
   * 这里先按时间戳去重分页，再取该页时间戳对应的全部原始点，避免固定 limit 卡在窗口最开头的几行。
   * 返回 { points, total, page, pageSize, hasMore }。points 的 ts 已转服务器本地时间。
   */
  async queryObjectPage(
    objectId: number, start: string, end: string, page = 0, pageSize = 200,
  ): Promise<{ points: Array<{ ts: string; area: ModbusArea; address: number; rawValue: number; quality: string; slaveId: number | null; batchId: string | null; timestampMs: number }>; total: number; page: number; pageSize: number; hasMore: boolean }> {
    return this.read(() => this.pageSnapshot(async conn => {
      const startUtc = this.normalizeToUtc(start)
      const endUtc = this.normalizeToUtc(end)
      const size = Math.max(1, Math.min(10000, Math.trunc(pageSize) || 200))
      const p = Math.max(0, Math.trunc(page) || 0)

      // 1) 时间戳去重偏移分页（升序，最早的在前）
      const tsReader = await conn.runAndReadAll(
        `SELECT DISTINCT ts FROM poll_data
         WHERE object_id = $objectId AND ts >= $start AND ts <= $end
         ORDER BY ts ASC
         LIMIT $size OFFSET $offset`,
        { objectId, start: startUtc, end: endUtc, size, offset: p * size },
      )
      const tsRows = tsReader.getRowObjects() as Array<{ ts: unknown }>
      const pageTs = tsRows.map(r => String(r.ts))

      // 2) 总数（去重时间戳数）
      const cntReader = await conn.runAndReadAll(
        `SELECT COUNT(DISTINCT ts) AS c FROM poll_data
         WHERE object_id = $objectId AND ts >= $start AND ts <= $end`,
        { objectId, start: startUtc, end: endUtc },
      )
      const total = Number(cntReader.getRowObjects()[0]?.c ?? 0)

      if (pageTs.length === 0) return { points: [], total, page: p, pageSize: size, hasMore: false }

      // 3) 取该页时间戳对应的全部原始点
      const ptsReader = await conn.runAndReadAll(
        `SELECT ts, area, address, raw_value, quality, batch_id, slave_id FROM poll_data
         WHERE object_id = $objectId AND ts >= $lo AND ts <= $hi
         ORDER BY ts ASC, address ASC`,
        { objectId, lo: pageTs[0], hi: pageTs[pageTs.length - 1] },
      )
      const rows = ptsReader.getRowObjects() as Array<{ ts: unknown; area: unknown; address: unknown; raw_value: unknown; quality: unknown; batch_id: unknown; slave_id: unknown }>
      const points = rows.map(r => ({
        ts: localTs(String(r.ts)), timestampMs: rawTimestampMs(r.ts),
        area: String(r.area ?? 'holding-register') as ModbusArea,
        address: Number(r.address),
        rawValue: Number(r.raw_value),
        quality: String(r.quality ?? ''), slaveId: r.slave_id == null ? null : Number(r.slave_id), batchId: r.batch_id == null ? null : String(r.batch_id),
      }))
      return { points, total, page: p, pageSize: size, hasMore: p * size + pageTs.length < total }
    }))
  }

  /** Query the cold tier for a single address over a time range. */
  async query(
    objectId: number, address: number, start: string, end: string, area: ModbusArea, limit?: number, slaveId?: number,
  ): Promise<Array<{ ts: string; rawValue: number; quality: string; slaveId: number | null; batchId: string | null; timestampMs: number }>> {
    return this.read(async () => {
      await this.mutations
      const conn = await this.ready
      const startUtc = this.normalizeToUtc(start)
      const endUtc = this.normalizeToUtc(end)
      const limitClamped = limit != null ? Math.max(1, Math.min(200000, Math.trunc(limit))) : 200000
      const reader = await conn.runAndReadAll(
        `SELECT ts, raw_value, quality, batch_id, slave_id FROM poll_data
         WHERE object_id = $objectId AND area = $area AND address = $address AND ts >= $start AND ts <= $end
         AND (CAST($sourceSlave AS INTEGER) IS NULL OR slave_id = $sourceSlave OR slave_id IS NULL)
         ORDER BY ts
         LIMIT $limit`,
        { objectId, area, address, start: startUtc, end: endUtc, limit: limitClamped, sourceSlave: slaveId ?? null },
      )
      const rows = reader.getRowObjects() as Array<{ ts: unknown; raw_value: unknown; quality: unknown; batch_id: unknown; slave_id: unknown }>
      return rows.map(r => ({ ts: localTs(String(r.ts)), timestampMs: rawTimestampMs(r.ts), rawValue: Number(r.raw_value), quality: String(r.quality ?? ''), slaveId: r.slave_id == null ? null : Number(r.slave_id), batchId: r.batch_id == null ? null : String(r.batch_id) }))
    })
  }

  /** 单地址查询 + offset 分页（升序，最早的在前），供 MCP 等需要翻完整大时间范围的场景。 */
  async queryWithOffset(
    objectId: number, address: number, start: string, end: string, area: ModbusArea, limit: number, offset = 0, slaveId?: number,
  ): Promise<Array<{ ts: string; rawValue: number; quality: string; timestampMs: number; batchId: string | null; slaveId: number | null }>> {
    return this.read(async () => {
      await this.mutations
      const conn = await this.ready
      const startUtc = this.normalizeToUtc(start)
      const endUtc = this.normalizeToUtc(end)
      const limitClamped = Math.max(1, Math.min(200000, Math.trunc(limit)))
      const off = Math.max(0, Math.trunc(offset) || 0)
      const reader = await conn.runAndReadAll(
        `SELECT ts, raw_value, quality, batch_id, slave_id FROM poll_data
         WHERE object_id = $objectId AND area = $area AND address = $address AND ts >= $start AND ts <= $end
         AND (CAST($sourceSlave AS INTEGER) IS NULL OR slave_id = $sourceSlave OR slave_id IS NULL)
         ORDER BY ts
         LIMIT $limit OFFSET $off`,
        { objectId, area, address, start: startUtc, end: endUtc, limit: limitClamped, off, sourceSlave: slaveId ?? null },
      )
      const rows = reader.getRowObjects() as Array<{ ts: unknown; raw_value: unknown; quality: unknown; batch_id: unknown; slave_id: unknown }>
      return rows.map(r => {
        const timestamp = String(r.ts)
        const utc = /[zZ]$|[+-]\d{2}:?\d{2}$/.test(timestamp) ? timestamp : timestamp + 'Z'
        return { ts: localTs(timestamp), timestampMs: Date.parse(utc), rawValue: Number(r.raw_value), quality: String(r.quality ?? ''), slaveId: r.slave_id == null ? null : Number(r.slave_id), batchId: r.batch_id == null ? null : String(r.batch_id) }
      })
    })
  }

  /** Disabled: independent address aggregation loses source and response identity. */
  async queryObjectCurve(_objectId: number, _start: string, _end: string, _maxPoints = 1000): Promise<never> {
    throw new Error('Legacy curve aggregation is disabled; use queryRegisterCurve with source-bound registers')
  }

  /** Timestamp-grouped samples with explicit response verification; bounded display memory. */
  async queryRegisterCurve(objectId: number, start: string, end: string, registers: Array<{ id: number; functionCode: number; startAddress: number; dataType: string; slaveId?: number; sourceAmbiguous?: boolean; validFromMs?: number | null; validToMs?: number | null; legacyBeforeMs?: number | null }>, maxPoints = 1200, signal?: AbortSignal, endExclusive = false) {
    return this.read(async () => {
      const startMs = Date.parse(start), endMs = Date.parse(end)
      if (!Number.isFinite(startMs) || !Number.isFinite(endMs) || startMs >= endMs) throw Object.assign(new Error('时间范围无效'), { statusCode: 400 })
      const buckets = Math.max(1, Math.min(5000, Math.floor(maxPoints / 6) || 1))
      // Imported experiment history can contain several distinct instants in one millisecond.
      const bucketMs = endExclusive ? Math.max(.001, (endMs - startMs) / buckets) : Math.max(1, Math.ceil((endMs - startMs) / buckets))
      if (!registers.length) return { series: [], sourceSamples: 0, displayedSamples: 0, downsampled: false, complete: true, start, end }
      await this.ready
      const conn = await this.instance!.connect()
      const interrupted = () => conn.interrupt()
      signal?.addEventListener('abort', interrupted, { once: true })
      try {
        signal?.throwIfAborted()
        const params: Record<string, any> = { objectId, start: new Date(startMs).toISOString(), end: new Date(endMs).toISOString() }
        const defs = registers.map((r, i) => {
          Object.assign(params, { ['id' + i]: r.id, ['area' + i]: areaForFunction(r.functionCode as ModbusFunctionCode), ['addr' + i]: r.startAddress, ['width' + i]: registerWidth(r.dataType), ['slave' + i]: r.slaveId ?? null })
          params['since' + i] = r.validFromMs ?? null
          params['until' + i] = r.validToMs ?? null
          return `($id${i}, $area${i}, $addr${i}, $width${i}, CAST($slave${i} AS INTEGER), CAST($since${i} AS BIGINT), CAST($until${i} AS BIGINT))`
        }).join(',')
        const samplers = new Map(registers.map(r => [r.id, new CurveSampler(startMs, bucketMs)]))
        const byId = new Map(registers.map(r => [r.id, r]))
        const continuity = new Map<number, { previous: number; segment: number; sourceGapMs: number | null }>()
        const timeExpr = endExclusive ? 'epoch_us(p.ts) / 1000.0' : "date_diff('millisecond', DATE '1970-01-01', p.ts)"
        const result = await conn.stream(`WITH grouped AS (SELECT r.id, ${timeExpr} AS time,
          list(p.raw_value ORDER BY p.address) AS words, list(p.quality ORDER BY p.address) AS qualities,
          list(p.address ORDER BY p.address) AS addresses, list(p.batch_id ORDER BY p.address) AS batch_ids, list(p.slave_id ORDER BY p.address) AS slave_ids,
          count(DISTINCT p.address) AS word_count
          FROM poll_data p JOIN (VALUES ${defs}) AS r(id, area, addr, width, slave_id, since_ms, until_ms)
          ON p.area = r.area AND p.address >= r.addr AND p.address < r.addr + r.width AND (r.slave_id IS NULL OR p.slave_id = r.slave_id OR p.slave_id IS NULL)
          AND (r.since_ms IS NULL OR epoch_ms(p.ts) >= r.since_ms)
          AND (r.until_ms IS NULL OR epoch_ms(p.ts) < r.until_ms)
          WHERE p.object_id = $objectId AND p.ts >= $start AND p.ts ${endExclusive ? '<' : '<='} $end
          GROUP BY r.id, p.ts), timed AS (
            SELECT *, time - lag(time) OVER (PARTITION BY id ORDER BY time) AS interval_ms FROM grouped
          ) SELECT *, median(CASE WHEN interval_ms > 0 THEN interval_ms END) OVER (PARTITION BY id) AS cadence_ms
          FROM timed ORDER BY time, id`, params)
        for await (const rows of result.yieldRowObjects()) {
          signal?.throwIfAborted()
          for (const row of rows) {
            const id = Number(row.id), reg = byId.get(id)!
            const words = (row.words as any).items.map(Number) as number[]
            const qualities = (row.qualities as any).items.map(String) as string[]
            const addresses = (row.addresses as any).items.map(Number) as number[]
            const ids = (row.batch_ids as any).items as Array<string | null>
            const slaves = (row.slave_ids as any).items as Array<number | null>
            const decoded = decodeHistoricalSample(reg, words.map((rawValue, i) => ({ address: addresses[i], rawValue, quality: qualities[i], batchId: ids[i], slaveId: slaves[i] == null ? null : Number(slaves[i]) })))
            const raw = decoded.value ?? NaN
            const number = typeof raw === 'bigint' && (raw > BigInt(Number.MAX_SAFE_INTEGER) || raw < BigInt(Number.MIN_SAFE_INTEGER)) ? NaN : Number(raw)
            const time = Number(row.time), cadence = Number(row.cadence_ms)
            const state = continuity.get(id) ?? { previous: time, segment: 0, sourceGapMs: cadence > 0 ? cadence * 3 : null }
            if (state.sourceGapMs !== null && time - state.previous > state.sourceGapMs) state.segment++
            if (!Number.isFinite(number)) state.segment++
            const verification = reg.legacyBeforeMs != null && time < reg.legacyBeforeMs ? 'unverified' : decoded.verification
            samplers.get(id)!.add({ time, value: Number.isFinite(number) ? number : null, words, qualities, verification: Number.isFinite(number) ? verification : 'unknown', segment: state.segment })
            state.previous = time
            continuity.set(id, state)
          }
        }
        let sourceSamples = 0, displayedSamples = 0
        const series = registers.map(r => {
          const sampler = samplers.get(r.id)!, displayed = sampler.samples(), samples = displayed.map(s => [s.time, s.value] as [number, number | null])
          sourceSamples += sampler.count; displayedSamples += samples.length
          const intervals = samples.slice(1).map((p, i) => p[0] - samples[i][0]).filter(v => v > 0).sort((a, b) => a - b)
          return { id: r.id, samples, segments: displayed.map(s => [s.time, s.segment!] as const), sourceGapMs: continuity.get(r.id)?.sourceGapMs ?? null, verification: displayed.map(s => [s.time, s.verification] as const), integrity: sampler.integrity(), summary: sampler.summary(), gapMs: intervals.length ? intervals[Math.floor(intervals.length / 2)] * 3 : null }
        })
        return { series, sourceSamples, displayedSamples, downsampled: displayedSamples < sourceSamples, complete: true, start, end }
      } finally { signal?.removeEventListener('abort', interrupted); conn.disconnectSync() }
    })
  }

  /** 单设备数据统计：总行数 / 时间跨度 / 按数据区分布 / 待落盘缓冲（供数据 tab 只显示当前设备）。 */
  async statsByObject(objectId: number): Promise<{
    totalRows: number
    oldestTs: string | null
    newestTs: string | null
    byArea: Array<{ area: string; rows: number }>
    bufferPending: number
    retention: { retention_seconds: number; policy: DeviceRetentionPolicy }
  }> {
    return this.read(async () => {
      const conn = await this.ready
      const num = (v: unknown): number => Number(v ?? 0)
      const str = (v: unknown): string | null => (v == null ? null : String(v))
      const countRows = (await conn.runAndReadAll('SELECT COUNT(*) AS c FROM poll_data WHERE object_id = $objectId', { objectId })).getRowObjects()
      const totalRows = num(countRows[0]?.c)
      const spanRows = (await conn.runAndReadAll('SELECT MIN(ts) AS mn, MAX(ts) AS mx FROM poll_data WHERE object_id = $objectId', { objectId })).getRowObjects()
      const span = spanRows[0]
      const byAreaRows = (await conn.runAndReadAll('SELECT area, COUNT(*) AS c FROM poll_data WHERE object_id = $objectId GROUP BY area ORDER BY c DESC', { objectId })).getRowObjects()
      return {
        totalRows,
        oldestTs: span?.mn == null ? null : localTs(String(span.mn)),
        newestTs: span?.mx == null ? null : localTs(String(span.mx)),
        byArea: byAreaRows.map((r: any) => ({ area: String(r.area ?? 'holding-register'), rows: num(r.c) })),
        bufferPending: this.pendingRows(objectId),
        retention: { retention_seconds: this.getRetentionSeconds(), policy: deviceRetentionPolicy(this.getRetentionSeconds(), objectId, this.cfg ? this.cfg.listObjects() : []) },
      }
    })
  }

  /** 数据量统计：总行数 / 时间跨度 / 按设备与数据区分布 / 待落盘缓冲。 */
  async stats(): Promise<{
    totalRows: number
    oldestTs: string | null
    newestTs: string | null
    byDevice: Array<{ objectId: number; rows: number; oldestTs: string | null; newestTs: string | null }>
    byArea: Array<{ area: string; rows: number }>
    bufferPending: number
  }> {
    return this.read(async () => {
      const conn = await this.ready
      const num = (v: unknown): number => Number(v ?? 0)
      const str = (v: unknown): string | null => (v == null ? null : String(v))
      const countRows = (await conn.runAndReadAll('SELECT COUNT(*) AS c FROM poll_data')).getRowObjects()
      const totalRows = num(countRows[0]?.c)
      const spanRows = (await conn.runAndReadAll('SELECT MIN(ts) AS mn, MAX(ts) AS mx FROM poll_data')).getRowObjects()
      const span = spanRows[0]
      const byDeviceRows = (await conn.runAndReadAll('SELECT object_id, COUNT(*) AS c, MIN(ts) AS mn, MAX(ts) AS mx FROM poll_data GROUP BY object_id ORDER BY c DESC')).getRowObjects()
      const byAreaRows = (await conn.runAndReadAll('SELECT area, COUNT(*) AS c FROM poll_data GROUP BY area ORDER BY c DESC')).getRowObjects()
      return {
        totalRows,
        oldestTs: span?.mn == null ? null : localTs(String(span.mn)),
        newestTs: span?.mx == null ? null : localTs(String(span.mx)),
        byDevice: byDeviceRows.map((r: any) => ({ objectId: num(r.object_id), rows: num(r.c), oldestTs: r.mn == null ? null : localTs(String(r.mn)), newestTs: r.mx == null ? null : localTs(String(r.mx)) })),
        byArea: byAreaRows.map((r: any) => ({ area: String(r.area ?? 'holding-register'), rows: num(r.c) })),
        bufferPending: this.buffer.length,
      }
    })
  }
}

/** Provide `ctx.store` to consumers (poller, api). */
export function apply(ctx: Context, config: Config): void {
  const cfg = (ctx as any).config, store = new DuckDBStore(config, cfg)
  registerResourceCleanup(ctx, [cfg], () => store.close())
  ctx.provide('store', store)
}
