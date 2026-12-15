import assert from 'node:assert/strict'
import { ConfigStore } from '../packages/config/src/index.ts'
import { sourceKey } from '../packages/core/src/sample-source.ts'
import { overviewPlans, overviewReadings, overviewSelection, type DevicePlan } from '../apps/web/src/device-overview.ts'
import { sampleAgeSeconds, type Sample } from '../apps/web/src/observation.ts'
import { hookDriver } from './fixtures/component-hook-driver.ts'

const cfg = new ConfigStore({ dbPath: ':memory:' })
const now = Date.now()
const latest: Record<string, Sample> = {}
function sample(deviceId: number, source: number, address: number, value: number, age = 0, batch = 'a') {
  latest[sourceKey(deviceId, 'holding-register', address, source)] = {
    slaveId: source, rawValue: value, timestamp: new Date(now - age).toISOString(), quality: 'good', batchId: batch,
  }
}

try {
  const a = cfg.createObject('Master', 'mock.invalid', 502)
  const b = cfg.createObject('Slave', '127.0.0.1', 15003, 'slave', { slaveId: 8 })
  const ga = cfg.createGroup(a.id, 'Slow', 3, 0, 3, 'read', 1, { intervalMs: 60_000 })
  const gb = cfg.createGroup(b.id, 'Memory', 3, 0, 1, 'read', 1)
  const wide = cfg.createRegister(ga.id, a.id, 'Temperature', 3, 0, 'uint32', { unit: '℃', factor: 0.1, offset: -1, decimalPlaces: 1 })
  cfg.createRegister(ga.id, a.id, 'Covered', 3, 1, 'uint16')
  const state = cfg.createRegister(ga.id, a.id, 'Enabled', 3, 2, 'uint16', { enumJson: '{"1":"On"}' })
  cfg.createRegister(gb.id, b.id, 'Mask', 3, 0, 'hex16')
  cfg.createRule(wide.id, '>=', 200, 'Too hot')
  cfg.createRule(state.id, '==', 1, null)
  const [master, slave] = overviewPlans([a, b], cfg.getOverviewMetadata())
  assert.equal(master.points.length, 2, 'continuation words cannot be selected')
  assert.equal(slave.points.length, 1)
  sample(a.id, 1, 0, 0, 31_000)
  sample(a.id, 1, 1, 251, 31_000)
  sample(a.id, 1, 2, 1, 31_000)
  sample(b.id, 8, 0, 17)
  sample(b.id, 1, 0, 93)
  const selected = overviewSelection(master, null)
  const normal = overviewReadings(master, selected, latest, {}, now)
  assert.equal(normal.readings[0].value, '24.1')
  assert.equal(normal.readings[0].unit, '℃')
  assert.equal(normal.readings[1].label, 'On')
  assert.equal(normal.alarms.length, 2)
  assert.equal(normal.unknownRules, 0)
  assert.equal(normal.invalidPoints, 0)
  assert.equal(sampleAgeSeconds(normal.newest, now), 31)
  assert.equal(overviewReadings(master, new Set(), latest, {}, now).alarms.length, 2, 'unselected alarm remains active')
  const error = overviewReadings(master, selected, latest, { [ga.id]: 'timeout' }, now)
  assert.equal(error.faults.length, 1)
  assert.equal(error.alarms.length, 0)
  assert.equal(error.unknownRules, 2)
  assert.equal(overviewReadings(master, selected, latest, {}, now + 180_000).unknownRules, 2)
  sample(a.id, 1, 1, 251, 31_000, 'different')
  assert.equal(overviewReadings(master, selected, latest, {}, now).readings[0].value, null, 'mixed batches never form a value')
  const local = overviewReadings(slave, overviewSelection(slave, null), latest, {}, now)
  assert.match(local.readings[0].value!, /0011/i)
  assert.equal(overviewSelection(slave, [...selected]).size, 0, 'selection cannot move to a different source')

  const preferences = new Map<string, string>()
  const localStorage = { getItem: (key: string) => preferences.get(key), setItem: (key: string, value: string) => preferences.set(key, value) }
  const KeyPointPicker = () => null
  let opened = 0
  const card = (plan: DevicePlan) => hookDriver('DeviceOverview.tsx', 'DeviceCard', {
    overviewSelection, overviewReadings, sampleAgeSeconds, localStorage, KeyPointPicker,
    pointDescription: () => '', useMemo: (fn: () => unknown) => fn(),
  }, { plan, connected: true, latest, now, groupErrors: {}, english: false, onOpen: (id: number) => { opened = id } })
  const first = card(master)
  first.one('button', p => p.className === 'overview-open').props.onClick()
  assert.equal(opened, a.id)
  first.one('button', p => p['aria-expanded'] === false).props.onClick()
  first.render()
  first.one(KeyPointPicker).props.onChange(new Set([master.points[1].key]))
  first.dispose()
  const reopened = card(master)
  assert.equal(reopened.one('button', p => p['aria-expanded'] === false).props.children.at(-1), 1)
  reopened.dispose()
  console.log('DEVICE OVERVIEW OK: grouped metadata, slave source, wide words, physical/enum, slow sampling, alarm coverage, preferences and navigation')
} finally {
  await cfg.close()
}
