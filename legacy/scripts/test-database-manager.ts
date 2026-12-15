import assert from 'node:assert/strict'
import { mkdtemp, rm } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { setTimeout as wait } from 'node:timers/promises'
import Fastify from 'fastify'
import { registerDatabase } from '../packages/api/src/database.ts'
import { ConfigStore } from '../packages/config/src/index.ts'
import { DuckDBStore } from '../packages/store/src/index.ts'
import { sampleStorage } from '../packages/store/src/database-metrics.ts'

const dir = await mkdtemp(join(tmpdir(), 'ps-experiment-'))
const cfg = new ConfigStore({ dbPath: ':memory:' })
const store = new DuckDBStore({ dbPath: join(dir, 'test.duckdb'), flushIntervalMs: 0, flushBatchSize: 1000, retentionSeconds: 0, retentionCheckMs: 0 })
const app = Fastify()
registerDatabase(app, cfg, store)
const base = '/api/database/experiments'
async function call(url: string, method: 'GET'|'POST'|'PUT'|'DELETE' = 'GET', payload?: object, expected = 200) {
  const res = await app.inject({ url, method, payload, headers: { 'x-probestation-config': '1' } })
  assert.equal(res.statusCode, expected, res.body)
  return res.json()
}
try {
  const d = cfg.createObject('test', '192.0.2.1', 502)
  const empty = cfg.createObject('other', '192.0.2.2', 502)
  const g = cfg.createGroup(d.id, 'group', 3, 100, 1)
  const speed = cfg.createRegister(g.id, d.id, 'speed', 3, 100, 'uint16')
  cfg.updateRegister(speed.id, { factor: 0.1, unit: 'rpm' })
  await app.ready()
  const startMs = Date.now(), endMs = startMs + 120
  const draft = { objectId: d.id, startMs, endMs, title: '启动测试', notes: '验证转速' }
  await store.withHistoryWrite(conn => conn.run("INSERT INTO poll_data (object_id,area,address,ts,raw_value,quality,batch_id,slave_id) VALUES " +
    [0,5,110,120].map((dt,i) => "(" + d.id + ",'holding-register',100,epoch_ms(" + (startMs+dt) + ")," + (80+i) + ",'good','b" + i + "',1)").join(',')))
  await wait(140)
  await sampleStorage(store, Date.now() - 86_400_000)
  const overview = await call('/api/database/overview')
  assert.ok(overview.freeBytes > 0 && overview.bytes > 0 && overview.deltaBytes !== null)
  assert.deepEqual(overview.devices.map((x:any) => x.count), [4, 0])
  const coverageUrl = '/api/database/coverage?objectId=' + d.id + '&startMs=' + startMs + '&endMs=' + endMs + '&gapMs=15'
  const coverage = await call(coverageUrl)
  assert.equal(coverage.count, 3)
  assert.equal(coverage.bars.length, 24)
  assert.deepEqual(coverage.gaps, [{startMs: startMs + 5, endMs: startMs + 110}])
  assert.equal((await call(coverageUrl + '&page=1')).gaps.length, 0)
  await call(base, 'POST', { ...draft, objectId: empty.id }, 422)
  await call(base, 'POST', { ...draft, startMs: endMs }, 400)
  await call(base, 'POST', { ...draft, endMs: Date.now() + 60000 }, 400)
  assert.equal((await app.inject({url:base, method:'POST', payload:draft})).statusCode, 403)
  const single = await call(base, 'POST', { ...draft, endMs: startMs + 1, locked: false }, 201)
  assert.equal(single.originalCount, 1)
  await call(base + '/' + single.id, 'DELETE', {revision:single.revision})
  const item = await call(base, 'POST', draft, 201)
  assert.ok(item.locked)
  assert.equal(item.originalCount, 3)
  const url = base + '/' + item.id
  assert.deepEqual((await call(base))[0], item)
  const { points } = await call(url + '/series')
  assert.equal(points[0].factor, 0.1)
  const curve = await call(url + '/series?version=' + points[0].versionId)
  assert.deepEqual(curve.series[0].samples.map((s:number[]) => s[1]), [80,81,82])
  await call(url + '/series?version=9999', 'GET', undefined, 404)
  await call(url, 'DELETE', {revision:item.revision}, 409)
  await store.deleteHistory(d.id, new Date(startMs).toISOString(), new Date(endMs + 1).toISOString(), false)
  assert.equal((await call('/api/database/overview')).devices[0].count, 3)
  await store.setRetentionSeconds(1)
  await wait(1100)
  await store.cleanup()
  assert.equal((await call(coverageUrl)).count, 3)
  const unlocked = await call(url, 'PUT', { ...item, title:'复查', locked: false })
  await call(url, 'PUT', item, 409)
  await call(url, 'DELETE', {revision:unlocked.revision})
  assert.equal((await call(base)).length, 0)
  assert.equal((await call(coverageUrl)).count, 3)
  await store.cleanup()
  assert.equal((await call(coverageUrl)).count, 0)
  console.log('DATABASE MANAGER OK: file metrics, coverage, history versions, locks, conflicts and expiry')
} finally {
  await app.close()
  await store.close()
  cfg.close()
  await rm(dir, { recursive: true, force: true })
}
