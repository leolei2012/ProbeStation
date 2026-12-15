import assert from 'node:assert/strict'
import {
  channelStats,
  decimateForPlot,
  formatDeltaTime,
  formatDivTime,
  formatFrequency,
  panTimeRange,
  panYRange,
  wheelZoomRange,
  wheelZoomY,
} from '../apps/web/src/oscilloscope.ts'
import { LIVE_SCOPE_LIMIT, LIVE_SCOPE_RETENTION_MS, sampleCurve, type CurveBuffer } from '../apps/web/src/live-curve.ts'

// 1. Wheel zoom anchored at cursor X ratio
const bounds = { start: 0, end: 100_000 }
const zoomedIn = wheelZoomRange(0, 100_000, 0.25, -400, bounds, 50)
assert(zoomedIn.end - zoomedIn.start < 100_000, 'negative deltaY zooms in')
const anchorBefore = 0 + 100_000 * 0.25
const anchorAfter = zoomedIn.start + (zoomedIn.end - zoomedIn.start) * 0.25
assert(Math.abs(anchorAfter - anchorBefore) <= 2, 'zoom stays anchored at cursor X')

// Zoom down to 50ms minimum span
let tight = { start: 10_000, end: 10_200 }
for (let i = 0; i < 15; i++) tight = wheelZoomRange(tight.start, tight.end, 0.5, -500, bounds, 50)
assert.equal(tight.end - tight.start, 50, 'zoom clamps cleanly to minSpanMs = 50ms')

// Zoom out clamps cleanly to full bounds across repeated ticks
let zoomedOut = { start: 20_000, end: 30_000 }
for (let i = 0; i < 6; i++) zoomedOut = wheelZoomRange(zoomedOut.start, zoomedOut.end, 0.5, 600, bounds, 50)
assert.deepEqual(zoomedOut, bounds)

// 2. Y-axis zoom and pan
const yZoomed = wheelZoomY(0, 100, 0.25, -300)!
assert(yZoomed.max - yZoomed.min < 100)
const yAnchorBefore = 100 - 100 * 0.25
const yAnchorAfter = yZoomed.max - (yZoomed.max - yZoomed.min) * 0.25
assert(Math.abs(yAnchorAfter - yAnchorBefore) < 1e-6, 'Y zoom stays anchored at cursor Y')

const yPanned = panYRange(0, 100, 0.2)!
assert.deepEqual(yPanned, { min: 20, max: 120 })

// 3. Horizontal pan clamping
const pannedLeft = panTimeRange(20_000, 30_000, 0.5, bounds)
assert.deepEqual(pannedLeft, { start: 15_000, end: 25_000 })
const clampedLeft = panTimeRange(2_000, 12_000, 1, bounds)
assert.deepEqual(clampedLeft, { start: 0, end: 10_000 })
const clampedRight = panTimeRange(88_000, 98_000, -1, bounds)
assert.deepEqual(clampedRight, { start: 90_000, end: 100_000 })

// 4. Formatting & statistics
assert.equal(formatDivTime(1000, 10), '100 ms/div')
assert.equal(formatDivTime(60_000, 10), '6 s/div')
assert.equal(formatDivTime(600_000, 10), '1 min/div')
assert.equal(formatDeltaTime(125), '+125 ms')
assert.equal(formatDeltaTime(-2500), '−2.500 s')
assert.equal(formatFrequency(100), '10.00 Hz')
assert.equal(formatFrequency(2000), '500.0 mHz')
assert.equal(formatFrequency(0), '—')

const stats = channelStats([[0, 10], [1, null], [2, 25], [3, 15]])
assert.equal(stats.min, 10)
assert.equal(stats.max, 25)
assert.equal(stats.pp, 15)
assert.equal(stats.count, 3)
assert(Math.abs(stats.avg - 50 / 3) < 1e-9)

// 5. Peak-preserving render decimation keeps spikes & null breaks intact
const dense: Array<[number, number | null]> = []
for (let i = 0; i < 2000; i++) {
  if (i === 500) dense.push([i * 10, 9999]) // sharp spike
  else if (i === 1000) dense.push([i * 10, null]) // quality break
  else if (i === 1500) dense.push([i * 10, -8888]) // sharp valley
  else dense.push([i * 10, 10])
}
const decimated = decimateForPlot(dense, 0, 20_000, 100, 500)
assert(decimated.length < dense.length, 'decimates dense viewport')
assert(decimated.some(([, v]) => v === 9999), 'preserves positive spike')
assert(decimated.some(([, v]) => v === -8888), 'preserves negative spike')
assert(decimated.some(([, v]) => v === null), 'preserves quality break')

// 6. Extended live buffer retention (1h / 36k points)
const reg = { id: 1, startAddress: 0, dataType: 'uint16', functionCode: 3 }
const base = Date.parse('2026-12-10T00:00:00Z')
let buf: CurveBuffer = {}
for (let i = 0; i < 2600; i++) {
  const ts = base + i * 1000 // > 43 minutes
  buf = sampleCurve(
    buf,
    [reg],
    { '1:holding-register:0': { rawValue: i % 1000, timestamp: new Date(ts).toISOString(), quality: 'good' } },
    1,
    ts,
    5000,
    new Set(),
    { maxPoints: LIVE_SCOPE_LIMIT, retentionMs: LIVE_SCOPE_RETENTION_MS },
  )
}
assert.equal(buf[1].points.length, 2600, 'extended live oscilloscope buffer keeps >2400 samples & >10min history')

console.log('OSCILLOSCOPE OK: anchored X/Y wheel zoom, 50ms zoom floor, pan clamping, formatting, channel P-P stats, peak/break-preserving decimation, 1h/36k live buffer')
