import { sourceSample } from '../../../packages/core/src/sample-source.ts'
import { decodeRegister, registerWidth } from '../../../packages/core/src/codec.ts'
import { sampleTime, type Sample } from './observation'
import { sameResponseBatch } from '../../../packages/core/src/sample-batch.ts'

export interface CurveRegister { id: number; startAddress: number; dataType: string; functionCode: number; slaveId?: number }
export type CurvePoint = [number, number | null]
export interface CurveTrack { signature: string; times: number[]; points: CurvePoint[]; batchId?: string | null }
export type CurveBuffer = Record<number, CurveTrack>
interface FreshnessOptions { staleByRegisterMs?: ReadonlyMap<number, number> }
export const CURVE_LIMIT = 2400
export const LIVE_SCOPE_LIMIT = 36_000
export const LIVE_SCOPE_RETENTION_MS = 3_600_000
const publishedPoints = new WeakSet<object>()

/** Display order only; keep arrival records and same-time observations unchanged. */
export function curveDisplayPoints(points: ReadonlyArray<readonly [number, number | null]>): { points: Array<[number, number | null]>; reordered: boolean } {
  const reordered = points.some((point, i) => i > 0 && point[0] < points[i - 1][0])
  if (!reordered && publishedPoints.has(points)) return { points: points as CurvePoint[], reordered }
  if (!reordered) return { points: points.map(([time, value]): [number, number | null] => [time, value]), reordered }
  let segment = 0
  const records = points.map(([time, value], index) => { const record = { time, value, index, segment }; if (value === null) segment++; return record }).sort((a, b) => a.time - b.time || a.index - b.index)
  const ordered: Array<[number, number | null]> = []
  let previousValid = false, previousSegment = -1
  for (const record of records) {
    // Sorting must not remove a break that separated these observations on arrival.
    if (record.value !== null && previousValid && record.segment !== previousSegment) ordered.push([record.time, null])
    ordered.push([record.time, record.value]); previousValid = record.value !== null; previousSegment = record.segment
  }
  return { points: ordered, reordered }
}

/** Last accepted observation at or before the cursor, including explicit gaps. */
export function curvePointAt(points: readonly CurvePoint[], at: number): CurvePoint | undefined {
  let lo = 0, hi = points.length
  while (lo < hi) {
    const mid = Math.floor((lo + hi) / 2)
    if (points[mid][0] <= at) lo = mid + 1
    else hi = mid
  }
  return points[lo - 1]
}

/** Connected runs collapsed to one coordinate need a marker, including repeated identical points. */
export function isolatedCurvePoints(points: ReadonlyArray<readonly [number, number | null]>, gapMs: number): Array<[number, number]> {
  const isolated: Array<[number, number]> = []
  let first: [number, number] | null = null, lastTime = 0, hasExtent = false
  const finish = () => { if (first && !hasExtent) isolated.push(first); first = null; hasExtent = false }
  for (const [time, value] of points) {
    if (value === null) { finish(); continue }
    if (first === null || time - lastTime > gapMs) { finish(); first = [time, value] }
    else if (time !== first[0] || value !== first[1]) hasExtent = true
    lastTime = time
  }
  finish()
  return isolated
}

function curveSignature(r: CurveRegister, objectId: number): string {
  return JSON.stringify([objectId, r.functionCode, r.startAddress, r.dataType, r.slaveId ?? null])
}

/** Frozen/published frames must still match the current logical point source and decoder. */
export function curveTrackFor(buffer: CurveBuffer, r: CurveRegister, objectId: number): CurveTrack | undefined {
  const track = buffer[r.id]
  return track?.signature === curveSignature(r, objectId) ? track : undefined
}

function samplePoint(
  track: Pick<CurveTrack, 'times' | 'batchId'>, last: CurvePoint | undefined,
  r: CurveRegister, latest: Record<string, Sample>, objectId: number, now: number, staleMs: number, blocked: boolean,
): CurvePoint | undefined {
  const area = r.functionCode === 1 ? 'coil' : r.functionCode === 2 ? 'discrete-input' : r.functionCode === 4 ? 'input-register' : 'holding-register'
  const words = Array.from({ length: registerWidth(r.dataType) }, (_, i) => sourceSample(latest, objectId, area, r.startAddress + i, r.slaveId))
  const times = words.map(sampleTime)
  const valid = !blocked && sameResponseBatch(words) && words.every((s, i) =>
    s && Number.isInteger(s.rawValue) && s.rawValue >= 0 && s.rawValue <= 65535 &&
    s.quality === 'good' && times[i] !== null && now - times[i]! <= staleMs && times[i]! <= now + 1000)
  if (!valid) return last && last[1] !== null ? [now, null] : undefined
  const batchId = words[0]?.batchId
  const fresh = batchId
    ? batchId !== track.batchId && times.every((time, i) => time! >= (track.times[i] ?? -Infinity))
    : times.every((time, i) => time! > (track.times[i] ?? -Infinity))
  if (!fresh) return
  const decoded = decodeRegister(r.dataType, words.map(s => s!.rawValue))
  const value = typeof decoded === 'bigint' && (decoded > BigInt(Number.MAX_SAFE_INTEGER) || decoded < BigInt(Number.MIN_SAFE_INTEGER)) ? NaN : Number(decoded)
  track.times = times as number[]
  track.batchId = batchId
  return [Math.max(...track.times), Number.isFinite(value) ? value : null]
}

/** Bounded display sampling; never repeat an unchanged snapshot or join partial multiword updates. */
export function sampleCurve(previous: CurveBuffer, registers: CurveRegister[], latest: Record<string, Sample>, objectId: number, now: number, staleMs: number, blocked: Set<number>, options?: FreshnessOptions & { maxPoints?: number; retentionMs?: number }): CurveBuffer {
  const maxPoints = options?.maxPoints ?? CURVE_LIMIT
  const retentionMs = options?.retentionMs ?? 600_000
  const next: CurveBuffer = {}
  for (const r of registers) {
    const signature = curveSignature(r, objectId)
    const old = curveTrackFor(previous, r, objectId)
    const track: CurveTrack = { signature, times: old?.times ?? [], batchId: old?.batchId, points: (old?.points ?? []).filter(p => p[0] >= now - retentionMs) }
    const maxAge = options?.staleByRegisterMs?.get(r.id) ?? staleMs
    const point = samplePoint(track, track.points.at(-1), r, latest, objectId, now, maxAge, blocked.has(r.id))
    if (point) track.points.push(point)
    if (track.points.length > maxPoints) track.points = track.points.slice(-maxPoints)
    next[r.id] = track
  }
  return next
}

/** Only the write head moves on arrival. Published frames own their ordered list of frozen tuples. */
class TrackRing {
  times: number[] = []
  batchId?: string | null
  private slots: Array<CurvePoint | undefined> = []
  private head = 0
  private length = 0
  private cutoff = -Infinity
  private published?: CurveTrack
  private earliest = Infinity

  constructor(readonly signature: string) {}

  expire(now: number) {
    this.cutoff = now - LIVE_SCOPE_RETENTION_MS
    while (this.length && this.slots[this.head]![0] < this.cutoff) {
      this.slots[this.head] = undefined
      this.head = (this.head + 1) % LIVE_SCOPE_LIMIT
      this.length--
    }
    if (this.earliest < this.cutoff) this.published = undefined
  }

  last() {
    return this.length ? this.slots[(this.head + this.length - 1) % LIVE_SCOPE_LIMIT] : undefined
  }

  append(point: CurvePoint) {
    Object.freeze(point)
    this.slots[(this.head + this.length) % LIVE_SCOPE_LIMIT] = point
    if (this.length === LIVE_SCOPE_LIMIT) this.head = (this.head + 1) % LIVE_SCOPE_LIMIT
    else this.length++
    this.published = undefined
  }

  clear() {
    this.slots = []
    this.head = 0
    this.length = 0
    this.published = undefined
    // Keep the last response identity so clearing cannot replay an old reading.
  }

  snapshot(): CurveTrack {
    if (this.published) return this.published
    const points: CurvePoint[] = []
    this.earliest = Infinity
    for (let i = 0; i < this.length; i++) {
      const point = this.slots[(this.head + i) % LIVE_SCOPE_LIMIT]!
      // A delayed recovery timestamp can precede the gap marker ahead of it.
      if (point[0] < this.cutoff) continue
      this.earliest = Math.min(this.earliest, point[0])
      points.push(point)
    }
    Object.freeze(points)
    publishedPoints.add(points)
    Object.freeze(this.times)
    this.published = Object.freeze({ signature: this.signature, times: this.times, batchId: this.batchId, points })
    return this.published
  }
}

export class LiveCurveBuffer {
  private tracks = new Map<number, TrackRing>()

  sample(registers: readonly CurveRegister[], latest: Record<string, Sample>, objectId: number, now: number,
    staleMs: number, blocked: ReadonlySet<number>, options?: FreshnessOptions) {
    const selected = new Set(registers.map(r => r.id))
    for (const id of this.tracks.keys()) if (!selected.has(id)) this.tracks.delete(id)
    for (const r of registers) {
      const signature = curveSignature(r, objectId)
      let track = this.tracks.get(r.id)
      if (track?.signature !== signature) {
        track = new TrackRing(signature)
        this.tracks.set(r.id, track)
      }
      track.expire(now)
      const maxAge = options?.staleByRegisterMs?.get(r.id) ?? staleMs
      const point = samplePoint(track, track.last(), r, latest, objectId, now, maxAge, blocked.has(r.id))
      if (point) track.append(point)
    }
  }

  snapshot(): CurveBuffer {
    const buffer: CurveBuffer = {}
    for (const [id, track] of this.tracks) buffer[id] = track.snapshot()
    return Object.freeze(buffer)
  }

  clear() {
    for (const track of this.tracks.values()) track.clear()
  }
}

/** Bucket only within continuous runs. Insert time gaps before decimation so skipped points never create false breaks. */
export function downsampleCurve(points: readonly CurvePoint[], start: number, end: number, width: number, gapMs: number): CurvePoint[] {
  if (end <= start || width <= 0) return []
  const output: CurvePoint[] = []
  const pixels = Math.ceil(width)
  const dense = points.length > 4 * pixels
  let first = -1, min = -1, max = -1, last = -1, column = -1
  let previous: number | undefined
  const flush = () => {
    if (first < 0) return
    output.push(points[first])
    const earlier = Math.min(min, max), later = Math.max(min, max)
    if (earlier > first && earlier < last) output.push(points[earlier])
    if (later !== earlier && later > first && later < last) output.push(points[later])
    if (last > first) output.push(points[last])
    first = -1
  }
  for (let i = 0; i < points.length; i++) {
    const [time, value] = points[i]
    if (time < start) continue
    if (time > end) break
    if (previous !== undefined && (value === null || time - previous > gapMs)) {
      flush()
      output.push([time, null])
      previous = undefined
    }
    if (value === null) continue
    previous = time
    if (!dense) {
      output.push(points[i])
      continue
    }
    const pixel = Math.min(pixels - 1, Math.floor((time - start) * pixels / (end - start)))
    if (pixel !== column || first < 0) {
      flush()
      column = pixel
      first = min = max = i
    } else {
      if (value < points[min][1]!) min = i
      if (value > points[max][1]!) max = i
    }
    last = i
  }
  flush()
  return output
}
