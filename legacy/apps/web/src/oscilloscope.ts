/** Pure oscilloscope math, formatting, and peak-preserving screen decimation helpers. */

export interface TimeRange {
  start: number
  end: number
}

export interface YRange {
  min: number
  max: number
}

export interface ChannelStats {
  min: number
  max: number
  avg: number
  pp: number
  count: number
}

const clamp = (value: number, low: number, high: number) => Math.max(low, Math.min(high, value))

/** Logarithmic wheel zoom anchored at cursor X ratio [0..1], clamped to bounds and minSpanMs. */
export function wheelZoomRange(
  start: number,
  end: number,
  anchorRatio: number,
  deltaY: number,
  bounds: TimeRange,
  minSpanMs = 50,
): TimeRange {
  const boundSpan = Math.max(1, bounds.end - bounds.start)
  const effectiveMin = Math.min(boundSpan, Math.max(1, minSpanMs))
  const span = Math.max(1, end - start)
  const ratio = clamp(anchorRatio, 0, 1)
  const factor = Math.exp(clamp(deltaY, -600, 600) * 0.0016)
  const nextSpan = clamp(span * factor, effectiveMin, boundSpan)
  const anchorTime = start + span * ratio
  let nextStart = anchorTime - nextSpan * ratio
  let nextEnd = nextStart + nextSpan
  if (nextStart < bounds.start) {
    nextStart = bounds.start
    nextEnd = bounds.start + nextSpan
  }
  if (nextEnd > bounds.end) {
    nextEnd = bounds.end
    nextStart = bounds.end - nextSpan
  }
  return {
    start: Math.max(bounds.start, Math.round(nextStart)),
    end: Math.min(bounds.end, Math.round(nextEnd)),
  }
}

/** Logarithmic Y-axis zoom anchored at cursor Y ratio [0..1] (0 = top/yMax, 1 = bottom/yMin). */
export function wheelZoomY(yMin: number, yMax: number, anchorRatioFromTop: number, deltaY: number): YRange | null {
  const span = yMax - yMin
  if (!Number.isFinite(span) || span <= 0) return null
  const ratio = clamp(anchorRatioFromTop, 0, 1)
  const factor = Math.exp(clamp(deltaY, -600, 600) * 0.0018)
  const anchorValue = yMax - span * ratio
  const nextSpan = span * factor
  const minSpan = Math.max(1, Math.abs(anchorValue)) * Number.EPSILON * 64
  if (!Number.isFinite(nextSpan) || nextSpan <= minSpan) return null
  const nextMax = anchorValue + nextSpan * ratio
  const nextMin = nextMax - nextSpan
  if (!Number.isFinite(nextMin) || !Number.isFinite(nextMax) || nextMax <= nextMin) return null
  return { min: nextMin, max: nextMax }
}

/** Horizontal drag pan: dragging right (positive deltaRatio) reveals earlier time. */
export function panTimeRange(start: number, end: number, deltaRatio: number, bounds: TimeRange): TimeRange {
  const span = Math.max(1, end - start)
  const shift = -deltaRatio * span
  let nextStart = start + shift
  let nextEnd = end + shift
  if (nextStart < bounds.start) {
    nextStart = bounds.start
    nextEnd = Math.min(bounds.end, bounds.start + span)
  }
  if (nextEnd > bounds.end) {
    nextEnd = bounds.end
    nextStart = Math.max(bounds.start, bounds.end - span)
  }
  return { start: Math.round(nextStart), end: Math.round(nextEnd) }
}

/** Vertical drag pan: dragging down (positive deltaRatio) shifts waveform down (higher yMin/yMax). */
export function panYRange(yMin: number, yMax: number, deltaRatio: number): YRange | null {
  const span = yMax - yMin
  if (!Number.isFinite(span) || span <= 0) return null
  const shift = deltaRatio * span
  const nextMin = yMin + shift
  const nextMax = yMax + shift
  if (!Number.isFinite(nextMin) || !Number.isFinite(nextMax)) return null
  return { min: nextMin, max: nextMax }
}

export function formatDivTime(spanMs: number, divs = 10): string {
  const perDiv = Math.abs(spanMs) / Math.max(1, divs)
  if (!Number.isFinite(perDiv) || perDiv <= 0) return '—'
  if (perDiv < 1000) return `${perDiv >= 100 ? Math.round(perDiv) : Number(perDiv.toFixed(1))} ms/div`
  if (perDiv < 60_000) return `${Number((perDiv / 1000).toFixed(perDiv < 10_000 ? 2 : 1))} s/div`
  if (perDiv < 3_600_000) return `${Number((perDiv / 60_000).toFixed(1))} min/div`
  return `${Number((perDiv / 3_600_000).toFixed(1))} h/div`
}

export function formatDeltaTime(deltaMs: number): string {
  if (!Number.isFinite(deltaMs)) return '—'
  const sign = deltaMs < 0 ? '−' : deltaMs > 0 ? '+' : ''
  const abs = Math.abs(deltaMs)
  if (abs < 1000) return `${sign}${Math.round(abs)} ms`
  if (abs < 60_000) return `${sign}${(abs / 1000).toFixed(3)} s`
  const mins = Math.floor(abs / 60_000)
  const secs = (abs % 60_000) / 1000
  return `${sign}${mins}m ${secs.toFixed(1)}s`
}

export function formatFrequency(deltaMs: number): string {
  const abs = Math.abs(deltaMs)
  if (!Number.isFinite(abs) || abs <= 0) return '—'
  const hz = 1000 / abs
  if (hz >= 1000) return `${(hz / 1000).toFixed(2)} kHz`
  if (hz >= 1) return `${hz.toFixed(hz >= 100 ? 1 : 2)} Hz`
  return `${(hz * 1000).toFixed(1)} mHz`
}

export function channelStats(points: ReadonlyArray<readonly [number, number | null]>): ChannelStats {
  let min = Infinity
  let max = -Infinity
  let sum = 0
  let count = 0
  for (const [, v] of points) {
    if (v === null || !Number.isFinite(v)) continue
    if (v < min) min = v
    if (v > max) max = v
    sum += v
    count++
  }
  if (!count) return { min: NaN, max: NaN, avg: NaN, pp: NaN, count: 0 }
  return { min, max, avg: sum / count, pp: max - min, count }
}

/**
 * Render-only peak-preserving decimation for very dense live buffers (> maxBuckets * 4 points).
 * Preserves first, min, max, last per pixel bucket AND never removes null breaks or merges gaps.
 */
export function decimateForPlot(
  points: ReadonlyArray<readonly [number, number | null]>,
  startTime: number,
  endTime: number,
  maxBuckets: number,
  gapMs: number,
): Array<[number, number | null]> {
  const limit = Math.max(60, Math.floor(maxBuckets))
  if (points.length <= limit * 4 || endTime <= startTime) {
    return points.map(([t, v]): [number, number | null] => [t, v])
  }
  const bucketMs = (endTime - startTime) / limit
  const out: Array<[number, number | null]> = []
  let bucketKey = -Infinity
  let first: [number, number] | null = null
  let last: [number, number] | null = null
  let minPt: [number, number] | null = null
  let maxPt: [number, number] | null = null
  let prevTime: number | null = null

  const flush = () => {
    if (!first || !last || !minPt || !maxPt) return
    const candidates: Array<[number, number]> = [first]
    if (minPt[0] <= maxPt[0]) {
      if (minPt !== first && minPt !== last) candidates.push(minPt)
      if (maxPt !== first && maxPt !== last && maxPt !== minPt) candidates.push(maxPt)
    } else {
      if (maxPt !== first && maxPt !== last) candidates.push(maxPt)
      if (minPt !== first && minPt !== last && minPt !== maxPt) candidates.push(minPt)
    }
    if (last !== first) candidates.push(last)
    for (const pt of candidates) out.push(pt)
    first = last = minPt = maxPt = null
  }

  for (const [t, v] of points) {
    if (v === null || !Number.isFinite(v)) {
      flush()
      out.push([t, null])
      prevTime = null
      bucketKey = -Infinity
      continue
    }
    if (prevTime !== null && t - prevTime > gapMs) {
      flush()
      bucketKey = -Infinity
    }
    const key = Math.floor((t - startTime) / bucketMs)
    const pt: [number, number] = [t, v]
    if (key !== bucketKey) {
      flush()
      bucketKey = key
      first = last = minPt = maxPt = pt
    } else {
      last = pt
      if (!minPt || v < minPt[1]) minPt = pt
      if (!maxPt || v > maxPt[1]) maxPt = pt
    }
    prevTime = t
  }
  flush()
  return out
}
