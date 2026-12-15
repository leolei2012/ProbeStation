/**
 * Modbus timing, RTU T3.5 inter-frame silence, retry/backoff, and per-group
 * scheduling/priority rules shared by config, poller, API, and web UI.
 */

export type PollMode = 'cycle' | 'step'
export type GroupPriority = 1 | 2 | 3 // 1=High, 2=Normal, 3=Low

export interface ModbusTimingSettings {
  pollIntervalMs: number
  timeoutMs: number
  pollMode: PollMode
  /** Minimum gap (ms) between consecutive frames on the device. Null = auto (RTU: max(20, T3.5), TCP: 0). */
  frameGapMs: number | null
  /** Transient read retry attempts (0-5) before marking a group error. Protocol exceptions are never retried. */
  readRetries: number
  /** Delay (ms) before a transient read retry (RTU still enforces >= T3.5). */
  retryDelayMs: number
  /** Cooldown (ms) after a connect/open failure before retrying. Null = use poller default (5000). */
  connectRetryMs: number | null
  /** Consecutive read failures before auto-resetting the driver (0 = disabled). Null = use poller default (3). */
  autoResetFailThreshold: number | null
  /** Cooldown (ms) between driver auto-resets. Null = use poller default (5000). */
  autoResetCooldownMs: number | null
  /** Immediately prioritize reading back the written group after an acknowledged write. */
  readbackAfterWrite: boolean
}

export interface GroupScheduleItem {
  id: number
  sortOrder: number
  /** Optional independent polling interval (ms) for this group. Null = inherit device pollIntervalMs. */
  intervalMs: number | null
  priority: GroupPriority
}

export interface GroupPollStats {
  polls: number
  successes: number
  meanPeriodMs: number | null
  meanResponseMs: number | null
  retries: number
}

export interface DevicePollStats {
  groups: Record<number, GroupPollStats>
  readLoadPercent: number | null
}

export function readChunkCount(group: { functionCode: number; quantity: number }): number {
  return Math.max(1, Math.ceil(group.quantity / (group.functionCode <= 2 ? 2000 : 125)))
}

interface SamplingSettings {
  mode?: string
  transport?: string
  baudRate?: number
  pollMode?: string | null
  pollIntervalMs?: number
  frameGapMs?: number | null
  readRetries?: number | null
  retryDelayMs?: number | null
}

/** Allow two estimated cycles. Cycle mode waits once per group period, step
 * mode waits after every frame. Include wire gaps and configured retries. */
export function staleAfterMs(interval: number, timeout: number, groups: Array<{ isActive: number; quantity: number; functionCode: number }>, device: SamplingSettings = {}): number {
  const cycleMode = device.mode !== 'slave' && device.pollMode === 'cycle'
  const gap = effectiveFrameGapMs(device.transport, device.baudRate, device.frameGapMs)
  const request = Math.max(0, timeout) + (device.readRetries ?? 0) * (timeout + Math.max(gap, device.retryDelayMs ?? 50))
  const cycle = groups.filter(g => g.isActive).reduce((sum, g) => {
    return sum + readChunkCount(g) * (request + (cycleMode ? gap : Math.max(gap, interval)))
  }, cycleMode ? interval : 0)
  return Math.max(5000, cycle * 2)
}

/** A slow group should not make faster groups appear fresh for longer. */
export function groupStaleAfterMs(baseMs: number, group: { intervalMs?: number | null }, device: SamplingSettings): number {
  if (device.mode === 'slave' || device.pollMode === 'step' || group.intervalMs == null) return baseMs
  return Math.max(5000, baseMs + 2 * (group.intervalMs - (device.pollIntervalMs ?? 0)))
}

/** Lower bound for one continuous pass, including the gap before the next pass.
 * Actual device processing, TCP latency and competing stations can only add delay. */
export function minimumScanMs(
  groups: readonly { isActive: number; quantity: number; functionCode: number }[],
  frameGapMs: number,
  bitsPerCharacter: number,
  baudRate?: number,
): number | null {
  let frames = 0
  let bytes = 0
  for (const group of groups) {
    if (!group.isActive) continue
    const chunks = readChunkCount(group)
    frames += chunks
    // Each RTU request is 8 bytes and its reply has 5 bytes of overhead.
    bytes += 13 * chunks + (group.functionCode <= 2 ? Math.ceil(group.quantity / 8) : 2 * group.quantity)
  }
  const transmissionMs = baudRate && baudRate > 0 ? bytes * bitsPerCharacter * 1000 / baudRate : 0
  return frames && (transmissionMs || frameGapMs) ? Math.ceil(transmissionMs + frames * frameGapMs) : null
}

export const DEFAULT_MODBUS_TIMING: Readonly<ModbusTimingSettings> = Object.freeze({
  pollIntervalMs: 1000,
  timeoutMs: 3000,
  pollMode: 'cycle',
  frameGapMs: null,
  readRetries: 0,
  retryDelayMs: 50,
  connectRetryMs: null,
  autoResetFailThreshold: null,
  autoResetCooldownMs: null,
  readbackAfterWrite: true,
})

/** Standard Modbus RTU 3.5-character silence floor in milliseconds (11 bits/char * 3.5 = 38.5 bits, min 4ms). */
export function rtuT35Ms(baudRate: number | null | undefined): number {
  const rate = typeof baudRate === 'number' && Number.isFinite(baudRate) && baudRate >= 300 ? baudRate : 9600
  return Math.max(4, Math.ceil(38500 / rate))
}

/**
 * Effective minimum gap (ms) between consecutive Modbus frames on a channel.
 * RTU always enforces at least T3.5 silence regardless of configured frameGapMs.
 */
export function effectiveFrameGapMs(
  transport: string | null | undefined,
  baudRate: number | null | undefined,
  configuredFrameGapMs: number | null | undefined,
): number {
  const configured = typeof configuredFrameGapMs === 'number' && Number.isFinite(configuredFrameGapMs) && configuredFrameGapMs >= 0
    ? Math.trunc(configuredFrameGapMs)
    : null
  if (transport === 'rtu') {
    const t35 = rtuT35Ms(baudRate)
    return Math.max(t35, configured ?? 20)
  }
  return configured ?? 0
}

/** Sort groups by polling priority (1=High -> 3=Low), then user sortOrder, then ID. */
export function sortGroupsForPolling<T extends { id: number; priority?: number | null; sortOrder?: number | null }>(groups: readonly T[]): T[] {
  return [...groups].sort((a, b) => {
    const pa = normalizePriority(a.priority)
    const pb = normalizePriority(b.priority)
    if (pa !== pb) return pa - pb
    const sa = typeof a.sortOrder === 'number' && Number.isFinite(a.sortOrder) ? a.sortOrder : 0
    const sb = typeof b.sortOrder === 'number' && Number.isFinite(b.sortOrder) ? b.sortOrder : 0
    if (sa !== sb) return sa - sb
    return a.id - b.id
  })
}

export function normalizePriority(value: unknown): GroupPriority {
  if (value === 1 || value === 2 || value === 3) return value
  return 2
}

export function normalizePollMode(value: unknown): PollMode {
  return value === 'step' ? 'step' : 'cycle'
}

export function isRetryableModbusReadError(error: unknown): boolean {
  if (!error || typeof error !== 'object') return true
  const err = error as { exceptionCode?: unknown; message?: unknown }
  // Deterministic Modbus protocol exceptions (Illegal Function/Address/Value etc.) should not be retried.
  if (typeof err.exceptionCode === 'number') return false
  const msg = typeof err.message === 'string' ? err.message : ''
  if (/Illegal Function|Illegal Data Address|Illegal Data Value|Modbus exception/i.test(msg)) return false
  return true
}

function fail(message: string): never {
  throw Object.assign(new Error(message), { statusCode: 400 })
}

function parseIntRange(value: unknown, min: number, max: number, label: string): number {
  const n = typeof value === 'string' && value.trim() !== '' ? Number(value) : value
  if (typeof n !== 'number' || !Number.isInteger(n) || n < min || n > max) {
    fail(`${label}必须为 ${min}–${max} 的整数。`)
  }
  return n
}

function parseNullableIntRange(value: unknown, min: number, max: number, label: string): number | null {
  if (value === null || value === '') return null
  return parseIntRange(value, min, max, label)
}

export function extractModbusTiming(device: Record<string, any>): ModbusTimingSettings {
  return {
    pollIntervalMs: typeof device.pollIntervalMs === 'number' && Number.isFinite(device.pollIntervalMs) ? device.pollIntervalMs : 1000,
    timeoutMs: typeof device.timeoutMs === 'number' && Number.isFinite(device.timeoutMs) ? device.timeoutMs : 3000,
    pollMode: normalizePollMode(device.pollMode),
    frameGapMs: typeof device.frameGapMs === 'number' && Number.isFinite(device.frameGapMs) ? device.frameGapMs : null,
    readRetries: typeof device.readRetries === 'number' && Number.isInteger(device.readRetries) ? Math.max(0, Math.min(5, device.readRetries)) : 0,
    retryDelayMs: typeof device.retryDelayMs === 'number' && Number.isInteger(device.retryDelayMs) ? Math.max(0, Math.min(5000, device.retryDelayMs)) : 50,
    connectRetryMs: typeof device.connectRetryMs === 'number' && Number.isFinite(device.connectRetryMs) ? device.connectRetryMs : null,
    autoResetFailThreshold: typeof device.autoResetFailThreshold === 'number' && Number.isFinite(device.autoResetFailThreshold) ? device.autoResetFailThreshold : null,
    autoResetCooldownMs: typeof device.autoResetCooldownMs === 'number' && Number.isFinite(device.autoResetCooldownMs) ? device.autoResetCooldownMs : null,
    readbackAfterWrite: device.readbackAfterWrite !== 0 && device.readbackAfterWrite !== false,
  }
}

export function parseModbusTimingPatch(raw: unknown): Record<string, unknown> {
  if (!raw || typeof raw !== 'object' || Array.isArray(raw)) fail('Modbus 时序配置格式无效。')
  const obj = raw as Record<string, unknown>
  const out: Record<string, unknown> = {}
  if (obj.pollIntervalMs !== undefined) out.pollIntervalMs = parseIntRange(obj.pollIntervalMs, 1, 3_600_000, '轮询周期 (ms)')
  if (obj.timeoutMs !== undefined) out.timeoutMs = parseIntRange(obj.timeoutMs, 50, 60_000, '单次请求超时 (ms)')
  if (obj.pollMode !== undefined) {
    if (obj.pollMode !== 'cycle' && obj.pollMode !== 'step') fail('轮询模式必须为 cycle（整轮扫描）或 step（逐组步进）。')
    out.pollMode = obj.pollMode
  }
  if (obj.frameGapMs !== undefined) out.frameGapMs = parseNullableIntRange(obj.frameGapMs, 0, 5000, '帧间最小间隔 (ms)')
  if (obj.readRetries !== undefined) out.readRetries = parseIntRange(obj.readRetries, 0, 5, '读失败重试次数')
  if (obj.retryDelayMs !== undefined) out.retryDelayMs = parseIntRange(obj.retryDelayMs, 0, 5000, '重试等待间隔 (ms)')
  if (obj.connectRetryMs !== undefined) out.connectRetryMs = parseNullableIntRange(obj.connectRetryMs, 500, 60_000, '连接失败冷却 (ms)')
  if (obj.autoResetFailThreshold !== undefined) out.autoResetFailThreshold = parseNullableIntRange(obj.autoResetFailThreshold, 0, 50, '连续失败自动重建阈值')
  if (obj.autoResetCooldownMs !== undefined) out.autoResetCooldownMs = parseNullableIntRange(obj.autoResetCooldownMs, 500, 60_000, '自动重建冷却 (ms)')
  if (obj.readbackAfterWrite !== undefined) out.readbackAfterWrite = obj.readbackAfterWrite ? 1 : 0
  if (Object.keys(out).length === 0) fail('未提供可保存的 Modbus 时序配置项。')
  return out
}

export function parseGroupScheduleUpdate(raw: unknown): GroupScheduleItem[] {
  if (!Array.isArray(raw)) fail('分组轮询规划必须为数组。')
  const seen = new Set<number>()
  const out: GroupScheduleItem[] = []
  for (let i = 0; i < raw.length; i++) {
    const item = raw[i]
    if (!item || typeof item !== 'object' || Array.isArray(item)) fail('分组规划项格式无效。')
    const rec = item as Record<string, unknown>
    const id = parseIntRange(rec.id, 1, Number.MAX_SAFE_INTEGER, '分组 ID')
    if (seen.has(id)) fail(`分组 ID ${id} 重复。`)
    seen.add(id)
    const sortOrder = rec.sortOrder === undefined ? i : parseIntRange(rec.sortOrder, 0, 100_000, '分组顺序')
    const intervalMs = rec.intervalMs === undefined ? null : parseNullableIntRange(rec.intervalMs, 10, 3_600_000, '分组独立周期 (ms)')
    const priority = rec.priority === undefined ? 2 : (parseIntRange(rec.priority, 1, 3, '分组优先级') as GroupPriority)
    out.push({ id, sortOrder, intervalMs, priority })
  }
  return out
}
