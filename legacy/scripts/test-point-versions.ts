import assert from 'node:assert/strict'
import { installPointVersions } from '../packages/config/src/point-versions.ts'
import type { DatabaseSync } from 'node:sqlite'
import { setTimeout as delay } from 'node:timers/promises'
import { ConfigStore } from '../packages/config/src/index.ts'
import { DuckDBStore } from '../packages/store/src/index.ts'

const dbPath = ':memory:'
const store = new DuckDBStore({ dbPath: ':memory:', flushIntervalMs: 0, flushBatchSize: 1000, retentionSeconds: 0, retentionCheckMs: 0 })
const cfg = new ConfigStore({ dbPath })
const iso = (ms: number) => new Date(ms).toISOString()
try {
  const d = cfg.createObject('lab', '192.0.2.1', 502)
  assert.equal(d.pollMode, 'cycle')
  const g = cfg.createGroup(d.id, 'group', 3, 100, 2)
  const speed = cfg.createRegister(g.id, d.id, 'speed', 3, 100, 'uint16')
  const temp = cfg.createRegister(g.id, d.id, 'temp', 3, 101, 'uint16')
  await delay(8)
  const before = Date.now()
  await delay(8)
  const { revision } = cfg.groupEditSnapshot(g.id)
  cfg.insertGroupPoint(g.id, { expectedRevision: revision, point: { mode: 'shift', startAddress: 100, dataType: 'uint16', alias: 'pressure' } })
  await delay(8)
  const moved = Date.now()
  await delay(8)
  cfg.updateRegister(speed.id, { factor: 0.1, unit: 'rpm' })
  const end = Date.now() + 1000
  const list = (from: number, to: number, ids?: number[]) => cfg.listHistoricalRegisters(d.id, iso(from), iso(to), ids)
  assert.deepEqual(list(before, before).map(r => [r.alias, r.startAddress]), [['speed', 100], ['temp', 101]])
  assert.equal(list(moved, moved, [speed.id])[0].startAddress, 101)
  const revisions = list(before, end, [speed.id])
  assert.equal(revisions.length, 3)
  assert.equal(revisions[0].id, speed.id)
  assert.equal(new Set(revisions.map(v => v.id)).size, 3)
  const changed = revisions[0].validFromMs!
  assert.equal(list(changed - 1, changed - 1, [speed.id])[0].factor, 1)
  assert.equal(list(changed, changed, [speed.id])[0].factor, .1)
  const conn = await store.ready
  await conn.run("INSERT INTO poll_data (object_id, area, address, ts, raw_value, quality, batch_id, slave_id) VALUES " +
    [[before,100,1500],[before,101,26],[moved,100,9],[moved,101,1650],[changed,101,2000]]
      .map(([t,addr,value]) => "(" + d.id + ",'holding-register'," + addr + ",epoch_ms(" + t + ")," + value + ",'good','b" + t + "',1)").join(','))
  const curve = await store.queryRegisterCurve(d.id, iso(before), iso(end), revisions)
  assert.deepEqual(curve.series.map(s => s.samples), [[[changed, 2000]], [[moved, 1650]], [[before, 1500]]])
  const widgets = [{ kind: 'metric', id: 'speed', registerId: speed.id, locked: true }]
  const layout = cfg.saveDashboardLayout(d.id, { widgets, expectedUpdatedAt: null })
  const second = cfg.saveDashboardLayout(d.id, { widgets, expectedUpdatedAt: layout.updatedAt })
  assert.notEqual(layout.updatedAt, second.updatedAt)
  assert.throws(() => cfg.saveDashboardLayout(d.id, { widgets: [], expectedUpdatedAt: layout.updatedAt }), { statusCode: 409 })
  assert.deepEqual(cfg.getDashboardLayout(d.id)?.widgets, widgets)
  cfg.updateObject(d.id, { pollMode: 'cycle', readRetries: 2, frameGapMs: 11 })
  cfg.updateGroup(g.id, { intervalMs: 8900 })
  const restored = cfg.restoreBackup(cfg.exportBackup()).deviceIds[0]
  assert.equal(cfg.getObject(restored)?.isActive, 0)
  assert.equal(cfg.getObject(restored)?.readRetries, 2)
  assert.equal(cfg.getObject(restored)?.frameGapMs, 11)
  assert.equal(cfg.listGroups(restored)[0].intervalMs, 8900)
  const restoredSpeed = cfg.listRegistersByObject(restored).find(r => r.alias === 'speed')!
  assert.notEqual(restoredSpeed.id, speed.id)
  assert.deepEqual(cfg.getDashboardLayout(restored)?.widgets, [{ ...widgets[0], registerId: restoredSpeed.id }])
  cfg.deleteRegister(temp.id)
  assert.equal(list(before, before, [temp.id])[0].startAddress, 101)
  assert.equal(list(end, end, [temp.id]).length, 0)
  const db = (cfg as unknown as { db: DatabaseSync }).db
  db.exec('BEGIN')
  cfg.updateRegister(speed.id, { factor: 999 })
  db.exec('ROLLBACK')
  installPointVersions(db)
  assert.deepEqual(list(before, end, [speed.id]).map(r => r.versionId), revisions.map(r => r.versionId))
  // Emulate the first migration of an existing database without any version rows.
  db.exec('DELETE FROM point_versions')
  installPointVersions(db)
  const legacy = list(before, before, [speed.id])[0]
  assert.ok(legacy.legacyBeforeMs! > before)
  const prior = await store.queryRegisterCurve(d.id, iso(before), iso(end), [legacy])
  assert.equal(prior.series[0].verification[0][1], 'unverified')
  console.log('POINT VERSIONS OK: moves, conversions, exact boundaries, deletion, upgrade, backup and dashboard conflicts')
} finally {
  await store.close()
  cfg.close()
}
