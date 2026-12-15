export { groupStaleAfterMs, staleAfterMs } from '../../../packages/core/src/modbus-schedule'

export interface Sample { rawValue: number; quality: string; timestamp: string; timestampMs?: number; batchId?: string | null; slaveId?: number | null }
const FUTURE_TOLERANCE_MS = 1000 // Same existing tolerance as live curve and alarm readers.

export function sampleTime(sample?: Sample): number | null {
  if (!sample) return null
  const ms = sample.timestampMs ?? Date.parse(sample.timestamp)
  return Number.isFinite(ms) ? ms : null
}

/** Preserve timestamps for inspection, but do not turn an ahead-of-clock sample into age zero. */
export function sampleAgeSeconds(timestamp: number | null, now: number): number | null {
  if (timestamp === null || !Number.isFinite(timestamp) || !Number.isFinite(now) || timestamp > now + FUTURE_TOLERANCE_MS) return null
  return Math.max(0, Math.floor((now - timestamp) / 1000))
}

export function pointHealth(samples: Array<Sample | undefined>, now: number, threshold: number, paused: boolean, fault: boolean) {
  const times = samples.map(sampleTime)
  const known = times.filter((v): v is number => v !== null)
  const oldest = known.length ? Math.min(...known) : null
  const future = known.some(t => t > now + FUTURE_TOLERANCE_MS)
  const missing = samples.some(s => !s)
  const stale = paused || fault || future || samples.some(s => s && s.quality !== 'good') || times.some(t => t === null || now - t > threshold)
  return { missing, stale, timestamp: oldest, ageSeconds: future ? null : sampleAgeSeconds(oldest, now) }
}
