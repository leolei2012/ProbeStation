import assert from 'node:assert/strict'
import {
  curveDisplayPoints, curvePointAt, downsampleCurve, isolatedCurvePoints, sampleCurve,
  CURVE_LIMIT, LIVE_SCOPE_LIMIT, LIVE_SCOPE_RETENTION_MS, LiveCurveBuffer,
  type CurveBuffer, type CurvePoint,
} from '../apps/web/src/live-curve.ts'

const now = Date.parse('2026-09-23T04:00:00Z')
const reg = { id: 1, startAddress: 0, dataType: 'uint16', functionCode: 3 }
const point = (rawValue: number, ms = now) => ({ rawValue, timestamp: new Date(ms).toISOString(), quality: 'good' })
const key = '1:holding-register:0'
for (const clock of [{ timestamp: 'not-a-time' }, { timestampMs: NaN }, { timestampMs: Infinity }, { timestampMs: -Infinity }]) assert.deepEqual(sampleCurve({}, [reg], { [key]: { ...point(7), ...clock } }, 1, now, 5000, new Set())[1].points, [], 'invalid incoming times do not become a zero or drawable point')
const arrival: Array<[number, number | null]> = [[20, 2], [10, 1], [10, 3]], arrivalCopy = structuredClone(arrival), ordered = curveDisplayPoints(arrival)
assert.deepEqual(ordered.points, [[10, 1], [10, 3], [20, 2]]); assert.equal(ordered.reordered, true); assert.deepEqual(arrival, arrivalCopy)
ordered.points[0][1] = 99; assert.deepEqual(arrival, arrivalCopy, 'display tuples are independent, duplicate observations remain in arrival order')
assert.equal(curveDisplayPoints([[10, 1], [10, 3], [20, 2]]).reordered, false)
for (const raw of [NaN, Infinity, -Infinity, -1, 65536, .5, null, '0']) {
  const invalid = { ...point(0), rawValue: raw as number }
  assert(sampleCurve({}, [reg], { [key]: invalid }, 1, now, 5000, new Set())[1].points.every(([, value]) => value === null), 'invalid raw words must remain unknown, never valid numbers: ' + String(raw))
}
const beforeInvalid = sampleCurve({}, [reg], { [key]: point(5) }, 1, now, 5000, new Set())
assert.deepEqual(sampleCurve(beforeInvalid, [reg], { [key]: { ...point(7), timestamp: 'not-a-time' } }, 1, now + 250, 5000, new Set())[1].points, [[now, 5], [now + 250, null]], 'invalid times stop an existing line without fabricating a zero or event timestamp')
const invalidMiddle = sampleCurve(beforeInvalid, [reg], { [key]: { ...point(0, now + 250), rawValue: null as unknown as number } }, 1, now + 250, 5000, new Set())
assert.deepEqual(invalidMiddle[1].points, [[now, 5], [now + 250, null]], 'illegal words break the line instead of creating zero')
assert.equal(sampleCurve(invalidMiddle, [reg], { [key]: point(0, now + 500) }, 1, now + 500, 5000, new Set())[1].points.at(-1)![1], 0, 'a genuine zero recovers normally')
const floatWords = (words: number[]) => Object.fromEntries(words.map((word, i) => ['1:holding-register:' + i, point(word)]))
assert.equal(sampleCurve({}, [{ ...reg, dataType: 'float64' }], floatWords([0x7fef, 65535, 65535, 65535]), 1, now, 5000, new Set())[1].points[0][1], Number.MAX_VALUE, 'valid extreme values are retained, not rejected as illegal words')
for (const words of [[0x7ff0, 0, 0, 0], [0x7ff8, 0, 0, 0]]) assert.equal(sampleCurve({}, [{ ...reg, dataType: 'float64' }], floatWords(words), 1, now, 5000, new Set())[1].points[0][1], null, 'legal words decoding to nonfinite values remain unknown')
let buffer = sampleCurve({}, [reg], { [key]: point(10) }, 1, now, 5000, new Set())
assert.deepEqual(buffer[1].points, [[now, 10]])
buffer = sampleCurve(buffer, [reg], { [key]: point(10) }, 1, now + 250, 5000, new Set())
assert.equal(buffer[1].points.length, 1, 'unchanged snapshots are not duplicated')
const frozen = buffer
buffer = sampleCurve(buffer, [reg], { [key]: point(20, now + 500) }, 1, now + 500, 5000, new Set())
assert.equal(frozen[1].points.length, 1, 'frozen frames remain immutable')
buffer = sampleCurve(buffer, [reg], { [key]: point(20, now + 500) }, 1, now + 1000, 5000, new Set([1]))
assert.equal(buffer[1].points.at(-1)![1], null, 'faults break the line')
assert.equal(sampleCurve({}, [reg], { [key]: point(10) }, 1, now + 6000, 5000, new Set())[1].points.length, 0)
assert.equal(sampleCurve({}, [{ ...reg, functionCode: 4 }], { [key]: point(10) }, 1, now, 5000, new Set())[1].points.length, 0, 'data areas are isolated')
const wide = { ...reg, dataType: 'uint32' }
const words = { [key]: point(1), '1:holding-register:1': point(2) }
let multi = sampleCurve({}, [wide], words, 1, now, 5000, new Set())
assert.equal(multi[1].points[0][1], 65538)
multi = sampleCurve(multi, [wide], { ...words, [key]: point(2, now + 500) }, 1, now + 500, 5000, new Set())
assert.equal(multi[1].points.length, 1, 'partial multiword updates are not decoded')
multi = sampleCurve(multi, [wide], { [key]: point(2, now + 500), '1:holding-register:1': point(3, now + 501) }, 1, now + 501, 5000, new Set())
assert.equal(multi[1].points.at(-1)![1], 131075)
let bounded: CurveBuffer = {}
for (let i = 0; i < CURVE_LIMIT + 5; i++) bounded = sampleCurve(bounded, [reg], { [key]: point(i, now + i) }, 1, now + i, 5000, new Set())
assert.equal(bounded[1].points.length, CURVE_LIMIT)
const cleared = { 1: { ...bounded[1], points: [] } }
assert.equal(sampleCurve(cleared, [reg], { [key]: point(2404, now + 2404) }, 1, now + 2405, 5000, new Set())[1].points.length, 0, 'clear does not replay old samples')
assert.equal(sampleCurve(buffer, [], {}, 1, now, 5000, new Set())[1], undefined)
const response = (rawValue: number, batchId: string, ms = now) => ({ ...point(rawValue, ms), batchId })
const complete = { [key]: response(0, 'A'), '1:holding-register:1': response(65535, 'A') }
const mixed = { ...complete, [key]: response(1, 'B', now + 100) }
assert.equal(sampleCurve({}, [wide], mixed, 1, now + 100, 5000, new Set())[1].points.length, 0, 'first frame rejects overlapping groups from different responses')
assert.equal(sampleCurve(sampleCurve({}, [wide], complete, 1, now, 5000, new Set()), [wide], { [key]: response(1, 'B', now + 100), '1:holding-register:1': response(65535, 'C', now + 200) }, 1, now + 200, 5000, new Set())[1].points.at(-1)?.[1] ?? null, null, 'both words advancing is insufficient when their response identities differ')
let tracked = sampleCurve({}, [wide], complete, 1, now, 5000, new Set())
tracked = sampleCurve(tracked, [wide], mixed, 1, now + 100, 5000, new Set())
assert.equal(tracked[1].points.at(-1)![1], null, 'a partial response breaks the line instead of inventing 131071')
const restored = { [key]: response(1, 'C', now + 100), '1:holding-register:1': response(0, 'C', now + 100) }
tracked = sampleCurve(tracked, [wide], restored, 1, now + 100, 5000, new Set())
assert.equal(tracked[1].points.at(-1)![1], 65536, 'a complete response recovers')
const sameMillisecond = { [key]: response(1, 'D', now + 100), '1:holding-register:1': response(1, 'D', now + 100) }
tracked = sampleCurve(tracked, [wide], sameMillisecond, 1, now + 100, 5000, new Set())
assert.equal(tracked[1].points.at(-1)![1], 65537, 'distinct responses in the same millisecond are sampled')
assert.equal(sampleCurve(tracked, [wide], JSON.parse(JSON.stringify(sameMillisecond)), 1, now + 100, 5000, new Set())[1].points.length, tracked[1].points.length, 'serialized unchanged response is not replayed')
for (const [points, expected] of [
  [[], []], [[[0, null]], []], [[[0, 0]], [[0, 0]]],
  [[[0, 0], [1, null], [2, -1]], [[0, 0], [2, -1]]],
  [[[0, 0], [5000, 1]], []], [[[0, 0], [5001, 1]], [[0, 0], [5001, 1]]],
  [[[0, null], [1, 0], [2, 1], [3, null], [4, 2]], [[4, 2]]],
  [[[0, 0], [0, 0]], [[0, 0]]], [[[0, 0], [0, 0], [1, 1]], []],
  [[[0, 0], [0, 0], [1, null], [2, 0], [2, 0]], [[0, 0], [2, 0]]],
  [[[0, 0], [0, 1]], []], [[[0, 0], [0, 0], [5001, 0], [5001, 0]], [[0, 0], [5001, 0]]]
] as Array<[Array<[number, number | null]>, Array<[number, number]>]>) {
  const before = JSON.stringify(points); assert.deepEqual(isolatedCurvePoints(points, 5000), expected); assert.equal(JSON.stringify(points), before)
}
const ring = new LiveCurveBuffer()
const blocked = new Set<number>()
const firstFrame = { [key]: point(0) }
ring.sample([reg], firstFrame, 1, now, 5000, blocked)
const published = ring.snapshot()
assert.deepEqual(published[1].points, [[now, 0]])
assert(Object.isFrozen(published) && Object.isFrozen(published[1].points) && Object.isFrozen(published[1].points[0]))
ring.sample([reg], firstFrame, 1, now + 1, 5000, blocked)
assert.equal(ring.snapshot()[1], published[1], 'unchanged tracks reuse their published frame')
for (let i = 1; i <= LIVE_SCOPE_LIMIT + 9; i++) {
  ring.sample([reg], { [key]: point(i, now + i) }, 1, now + i, 5000, blocked)
}
const wrapped = ring.snapshot()[1].points
assert.equal(wrapped.length, 36000)
assert.deepEqual(wrapped[0], [now + 10, 10])
assert.deepEqual(wrapped.at(-1), [now + 36009, 36009])
assert.deepEqual(published[1].points, [[now, 0]], 'overwriting ring slots never changes a frozen frame')
const final = { [key]: point(36009, now + 36009) }
ring.sample([reg], final, 1, now + LIVE_SCOPE_RETENTION_MS + 36009, LIVE_SCOPE_RETENTION_MS, blocked)
assert.deepEqual(ring.snapshot()[1].points, [[now + 36009, 36009]])
ring.clear()
ring.sample([reg], final, 1, now + 36010, 5000, blocked)
assert.deepEqual(ring.snapshot()[1].points, [], 'clear still suppresses the last response')
ring.sample([wide], complete, 1, now, 5000, blocked)
ring.sample([wide], mixed, 1, now + 100, 5000, blocked)
ring.sample([wide], restored, 1, now + 100, 5000, blocked)
ring.sample([wide], sameMillisecond, 1, now + 100, 5000, blocked)
assert.deepEqual(ring.snapshot(), tracked, 'batch and source rules match the immutable sampler')
assert.deepEqual(curvePointAt(ring.snapshot()[1].points, now + 100), [now + 100, 65537])
assert.equal(curvePointAt(ring.snapshot()[1].points, now - 1), undefined)
ring.sample([], {}, 1, now, 5000, blocked)
assert.deepEqual(ring.snapshot(), {})

const registers = [reg, { ...reg, id: 2 }]
const staleOptions = { staleByRegisterMs: new Map([[1, 100]]) }
ring.sample(registers, firstFrame, 1, now + 200, 5000, blocked, staleOptions)
const byRegister = sampleCurve({}, registers, firstFrame, 1, now + 200, 5000, blocked, staleOptions)
assert.deepEqual(ring.snapshot(), byRegister)
assert.deepEqual(byRegister[1].points, [])
assert.deepEqual(byRegister[2].points, [[now, 0]])

const dense: CurvePoint[] = Array.from({ length: 36000 }, (_, i) => [i, 5])
dense[101][1] = 100
dense[104][1] = -100
dense[107][1] = null
dense[109][1] = 90
const reduced = downsampleCurve(dense, 0, 35999, 800, 1)
assert(reduced.length <= 4 * 800 + 5)
assert.deepEqual(reduced.filter(([t]) => t >= 100 && t <= 110), [[101, 100], [104, -100], [106, 5], [107, null], [108, 5], [109, 90]])
assert.deepEqual(reduced.filter(([, v]) => v === null), [[107, null]], 'skipped dense points never create false gaps')
assert.deepEqual(downsampleCurve([[0, 0], [1, 2], [20, 3]], 0, 20, 1, 5), [[0, 0], [1, 2], [20, null], [20, 3]])
assert.deepEqual(downsampleCurve([[0, 1], [1, 0], [2, 9], [3, 4], [4, 6]], 0, 4, 1, 5), [[0, 1], [1, 0], [2, 9], [4, 6]])
console.log('LIVE CURVE TEST OK: deduplication, freeze, gaps, per-point freshness, multiword decoding, ring rollover and pixel extrema')
