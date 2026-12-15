import assert from 'node:assert/strict'
import { LatestReadings } from '../apps/web/src/latest-readings.ts'
import { sourceKey } from '../packages/core/src/sample-source.ts'

const store = new LatestReadings()
const now = new Date().toISOString()
const point = { rawValue: 1, quality: 'good', timestamp: now, slaveId: 1 }
const first = sourceKey(1, 'holding-register', 10, 1)
const second = sourceKey(2, 'holding-register', 10, 1)
const key = sourceKey(2, 'holding-register', 10, 3)
store.replace({ [first]: point, [second]: point })
const prev = store.snapshot(1)
const combined = store.snapshot(null)
store.append([{ ...point, objectId: 2, slaveId: 3, area: 'holding-register', address: 10, rawValue: 2 }])
assert.equal(store.snapshot(1), prev, 'another device does not invalidate the selected snapshot')
assert.equal(combined[key], undefined)
assert.equal(store.snapshot(null)[key].rawValue, 2)
assert.equal(store.snapshot(2)[second].rawValue, 1)
store.replaceDevice(1, { 'holding-register:0': point })
assert.equal(store.snapshot(1)[first], undefined)
assert.equal(store.snapshot(1)['1:holding-register:0'], point)
assert.equal(store.snapshot(2)[key].rawValue, 2)
store.replace({})
assert.deepEqual(store.snapshot(null), {})
console.log('LATEST READINGS OK: independent device snapshots, multi-slave, fallback and reconnect')
