import assert from 'node:assert/strict'
import { mkdtempSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import Fastify from 'fastify'
import { registerDatabaseCleanup } from '../packages/api/src/database-cleanup.ts'
import { ConfigStore } from '../packages/config/src/index.ts'
import { DuckDBStore } from '../packages/store/src/index.ts'
import { cleanupPreview, CleanupFailure, retentionChoice, retentionPresets, retentionState, type RemovalRange } from '../apps/web/src/database-cleanup.ts'
import { formatRetentionSeconds } from '../packages/core/src/retention-policy.ts'
import { retentionDraftValue } from '../apps/web/src/global-retention-state.ts'
import { chinaInput, chinaTime, deviceLabel, parseChina } from '../apps/web/src/database-utils.ts'
import { hookDriver } from './fixtures/component-hook-driver.ts'

// Disposable SQLite / DuckDB fixtures only. Fastify.inject never opens a listener.
const dir = mkdtempSync(join(tmpdir(), 'ps-cleanup-'))
const file = join(dir, 'fixture.duckdb')
const cfg = new ConfigStore({ dbPath: ':memory:' })
const original = cfg.createObject('Fixture A', 'mock.invalid', 502).id
const other = cfg.createObject('Fixture B', 'mock.invalid', 502).id
const start = Date.UTC(2020, 0, 1)
const range = { deviceIds: [original], startMs: start, endMs: start + 4000 }
const point = (offset: number, objectId = original) => ({
  objectId, area: 'holding-register' as const, address: 1, timestamp: new Date(start + offset).toISOString(),
  rawValue: offset, quality: 'good', slaveId: 7, batchId: 'fixture',
})
const options = { dbPath: file, retentionSeconds: 0, flushBatchSize: 100, flushIntervalMs: 0, retentionCheckMs: 0 }
const store = new DuckDBStore(options, cfg)
const app = Fastify()
registerDatabaseCleanup(app, cfg, store)
const iso = (offset: number) => new Date(start + offset).toISOString()
const headers = { 'x-probestation-config': '1' }
const request = (route: string, payload: Record<string, unknown>) => app.inject({
  method: route === 'retention' ? 'PUT' : 'POST', url: '/api/database/' + route, payload, headers,
})
async function state() {
  const response = await app.inject({ method: 'GET', url: '/api/database/retention' })
  assert.equal(response.statusCode, 200, response.body)
  return retentionState(response.json())
}
const values = async (objectId = original) => store.withHistoryRead(async conn =>
  (await conn.runAndReadAll('SELECT raw_value FROM poll_data WHERE object_id=? ORDER BY ts', [objectId])).getRowObjects().map(row => Number(row.raw_value)))
const lock = (id: string, from: number, to: number, locked = true) => store.withHistoryWrite(async conn => {
  await conn.run(`INSERT INTO ps_experiments (id, object_id, start_ms, end_ms, locked, title, notes, device_name, connection_label, created_ms, revision, original_count)
    VALUES (?, ?, ?, ?, ?, 'fixture', '', 'fixture', 'mock.invalid', 0, 'v1', 1)`, [id, original, start + from, start + to, locked])
})
// Exercise the actual panel's callbacks, including export navigation, without a browser or network.
async function verifyPanel() {
  let exported: RemovalRange | undefined, writes = 0
  const devices = [...cfg.listObjects(), { id: 999, name: 'Archived', archived: true }]
  const initial = await state()
  const panel = hookDriver('DatabaseCleanup.tsx', 'CleanupPanel', {
    cleanupPreview, CleanupFailure, retentionChoice, retentionPresets, retentionState, formatRetentionSeconds, retentionDraftValue,
    chinaInput, chinaTime, deviceLabel, parseChina,
    async databaseRequest(path: string, body?: Record<string, unknown>) {
      if (!body) return initial
      if (path !== 'cleanup/preview') writes++
      const response = await request(path, body)
      assert.equal(response.statusCode, 200, response.body)
      return response.json()
    },
  }, { devices, onChanged() {}, onExport(next: RemovalRange) { exported = next } })
  try {
    await new Promise<void>(r => setImmediate(r)); panel.render()
    const choose = (value: string) => ({ target: { value } })
    panel.one('select', p => p.children[0]?.props?.disabled).props.onChange(choose('999'))
    panel.render()
    const from = panel.one('input', p => p.type === 'datetime-local')
    const until = panel.one('input', p => p.type === 'datetime-local' && p.value !== from.props.value)
    from.props.onChange(choose(chinaInput(start)))
    panel.render()
    panel.one('input', p => p.value === until.props.value).props.onChange(choose(chinaInput(start + 4000)))
    panel.render()
    const preview = () => panel.one('button', p => p.children === '预览清理范围').props.onClick()
    await preview(); panel.render()
    const submit = () => panel.one('button', p => p.className === 'btn danger')
    assert.equal(submit().props.disabled, true)
    panel.one('input', p => p.type === 'checkbox').props.onChange({ target: { checked: true } })
    panel.render(); assert.equal(submit().props.disabled, false)
    panel.one('button', p => p.children === '先导出').props.onClick()
    panel.render()
    assert.deepEqual(exported, { ...range, deviceIds: [999] })
    assert.throws(submit, /control missing/, 'export invalidates the old confirmation')
    await preview(); panel.render()
    assert.equal(submit().props.disabled, true, 'returning to cleanup keeps the range and requires a new confirmation')
    assert.equal(writes, 0)
  } finally { panel.dispose() }
}
try {
  const { revision, globalSeconds } = await state()
  assert.equal(globalSeconds, 0)
  assert.throws(() => retentionState({ revision, globalSeconds, devices: [{}], checkMs: 0 }))
  const inspect = async () => {
    const res = await request('cleanup/preview', { ...range, revision })
    assert.equal(res.statusCode, 200, res.body)
    return cleanupPreview(res.json(), range)
  }
  const remove = ({ token, affectedRows }: { token: string; affectedRows: number }, extra = {}) =>
    request('cleanup/execute', { token, confirmedRows: affectedRows, confirmed: true, revision, ...extra })

  await assert.rejects(store.withHistoryRead(conn => conn.run('DELETE FROM poll_data')), /read.only/i)
  await assert.rejects(store.withHistoryWrite(async conn => {
    await conn.run('INSERT INTO poll_data (object_id) VALUES (1)')
    throw new Error('rollback')
  }), /rollback/)
  assert.deepEqual(await values(), [])
  await lock('first', 1000, 2000)
  await lock('overlap', 1500, 2000)
  await lock('unlocked', 0, 4000, false)
  store.write([point(-1), point(0), point(1000), point(1500), point(2000), point(4000), point(1500, other)])
  const initial = await inspect()
  assert.equal(initial.affectedRows, 2)
  assert.equal(initial.protectedRows, 2)
  assert.throws(() => cleanupPreview(initial, { ...range, deviceIds: [other] }))
  assert.equal((await app.inject({ method: 'POST', url: '/api/database/cleanup/preview', payload: { ...range, revision } })).statusCode, 403)
  assert.equal((await request('cleanup/preview', { ...range, startMs: range.endMs, revision })).statusCode, 400)
  assert.equal((await request('cleanup/preview', { ...range, deviceIds: [], revision })).statusCode, 400)
  assert.equal((await remove(initial, { deviceIds: [other] })).statusCode, 400)
  assert.equal((await remove(initial, { confirmed: false })).statusCode, 400)
  assert.equal((await remove(initial, { confirmedRows: 1 })).statusCode, 409)
  assert.equal((await remove(initial)).statusCode, 409, 'single-use even on count mismatch')
  const delayed = await inspect()
  store.write([point(2500)])
  assert.equal((await remove(delayed)).statusCode, 409, 'late history cannot widen approved deletion')
  const changed = await inspect()
  await lock('new-lock', 2000, 2001)
  assert.equal((await remove(changed)).statusCode, 409, 'newly locked rows must survive')
  const final = await inspect()
  assert.deepEqual([final.affectedRows, final.protectedRows], [2, 3])
  const executed = await remove(final)
  assert.equal(executed.statusCode, 200, executed.body)
  assert.deepEqual(executed.json(), { affectedRows: 2, protectedRows: 3 })
  assert.equal((await remove(final)).statusCode, 409)
  assert.deepEqual(await values(), [-1, 1000, 1500, 2000, 4000])
  assert.deepEqual(await values(other), [1500])
  assert.equal(store.getLatestByObjectAll(original)['holding-register:1'].rawValue, 2500)
  // Device configurations need not exist to clean up their orphaned samples.
  const archived = { ...range, deviceIds: [999] }
  store.write([point(1000, 999)])
  await verifyPanel()
  const inspectArchived = async () => cleanupPreview((await request('cleanup/preview', { ...archived, revision })).json(), archived)
  const previous = await inspectArchived()
  await store.deleteHistory(999, iso(1000), iso(1000), false)
  store.write([point(2000, 999)])
  assert.equal((await remove(previous)).statusCode, 409, 'same count, different samples cannot be substituted')
  const expiring = await inspectArchived(), clock = Date.now
  try {
    Date.now = () => expiring.expiresAt + 1
    assert.equal((await remove(expiring)).statusCode, 409)
  } finally { Date.now = clock }
  assert.deepEqual(await values(999), [2000])
  assert.equal((await remove(await inspectArchived())).statusCode, 200)
  assert.deepEqual(await values(999), [])

  // MCP's existing entry point remains end-inclusive, including an exact instant.
  const dry = await store.deleteHistory(original, iso(-1), iso(4000))
  assert.deepEqual([dry.affectedRows, dry.protectedRows], [2, 3])
  assert.equal((await store.deleteHistory(original, iso(-1), iso(-1), false)).affectedRows, 1)
  await store.deleteHistory(original, iso(0), iso(4000), false)
  assert.deepEqual(await values(), [1000, 1500, 2000])

  await store.withHistorySnapshot(async () => {
    await assert.rejects(store.deleteHistory(original, iso(0), iso(4000), false), /备份/)
    await assert.rejects(store.checkpointHistory(), /备份/)
    await assert.rejects(store.setRetentionSeconds(1), /备份/)
    await assert.rejects(store.withHistorySnapshot(async () => {}), /备份/)
    store.write([point(5000)]); await store.flush()
  })
  const checkpoint = await request('checkpoint', { revision })
  assert.equal(checkpoint.statusCode, 200, checkpoint.body)
  assert(Number.isFinite(checkpoint.json().after.reusableBytes))

  const save = (revision: string, deviceId: number | null, seconds: number | null) =>
    request('retention', { revision, deviceId, seconds, confirmed: true })
  assert.equal((await save(revision, null, -1)).statusCode, 400)
  assert.equal((await save(revision, other, 0)).statusCode, 200)
  assert.equal((await save(revision, null, 1)).statusCode, 409, 'stale settings cannot overwrite the current policy')
  assert.equal((await save((await state()).revision, null, 1)).statusCode, 200)
  assert.deepEqual(await values(other), [1500], 'permanent device overrides finite global')
  assert.deepEqual(await values(), [1000, 1500, 2000])
  await store.reopen(file)
  assert.equal((await state()).globalSeconds, 1, 'startup honors the saved value')
  await store.reopen(':memory:')
  assert.equal((await state()).globalSeconds, 0, 'another database uses its own fallback')
  await store.reopen(file)
  assert.equal((await state()).globalSeconds, 1)
  assert.equal((await save((await state()).revision, other, null)).statusCode, 200)
  await store.cleanup()
  assert.deepEqual(await values(other), [], 'device can resume inheritance')
  assert.deepEqual(await values(), [1000, 1500, 2000])
  assert.equal((await save((await state()).revision, original, 1)).statusCode, 200)
  assert.equal((await save((await state()).revision, null, 0)).statusCode, 200)
  store.write([point(5000)]); await store.flush(); await store.cleanup()
  assert.deepEqual(await values(), [1000, 1500, 2000], 'explicit device expiration still excludes locked data')
  await store.reopen(':memory:')
  assert.equal((await state()).globalSeconds, 0)
  await store.reopen(file)
  assert.deepEqual(await values(), [1000, 1500, 2000])
  console.log('DATABASE CLEANUP OK: disposable history, preview binding, experiment locks, persistence, MCP store entry, backup exclusion and checkpoint')
} finally {
  await app.close()
  await store.close()
  await cfg.close()
  rmSync(dir, { recursive: true, force: true })
}
