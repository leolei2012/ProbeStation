import assert from 'node:assert/strict'
import { cpSync, existsSync, mkdirSync, mkdtempSync, readFileSync, renameSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { DatabaseSync } from 'node:sqlite'
import Fastify from 'fastify'
import { ConfigStore } from '../packages/config/src/index.ts'
import { DuckDBStore } from '../packages/store/src/index.ts'
import { nextBackupAfter, registerDatabaseBackups } from '../packages/api/src/database-backups.ts'
import { applyPendingDatabaseRestore, restoreStatus } from '../packages/api/src/database-restore.ts'

const root = mkdtempSync(join(tmpdir(), 'probestation-test-backups-'))
const src = join(root, 'source'), dst = join(root, 'destination')
const base = '/api/database/backups'
const headers = { host: 'localhost:9090', origin: 'http://localhost:9090', 'x-probestation-backup': '1' }
function open(dataDir: string) {
  const cfg = new ConfigStore({ dbPath: join(dataDir, 'config.db') })
  const store = new DuckDBStore({ dbPath: join(dataDir, 'poll.duckdb'), flushIntervalMs: 0, flushBatchSize: 1000, retentionCheckMs: 0, retentionSeconds: 0 }, cfg)
  const app = Fastify()
  const api = registerDatabaseBackups(app, { cfg, store, dataDir })
  async function send(route = '', payload?: Record<string, unknown>, code = 200) {
    const reply = await app.inject({ method: payload ? 'POST' : 'GET', url: base + route, headers, payload })
    assert.equal(reply.statusCode, code, reply.body)
    return reply.json()
  }
  async function stage(id: string) {
    const { token, locks } = await send('/verify', { id })
    if (locks.count) await send('/restore', { token, id, confirmed: true }, 409)
    await send('/restore', { token, id, confirmed: true, acceptLocked: !!locks.count })
    assert.equal((await send()).pending.id, id)
  }
  async function close() { await app.close(); await store.close(); await cfg.close() }
  return { cfg, store, app, api, send, stage, close }
}
function sqlite(path: string, action: (db: DatabaseSync) => void) {
  const db = new DatabaseSync(join(path, 'config.db'))
  try { action(db) } finally { db.close() }
}
function receipt(dir: string, id: string) {
  sqlite(dir, db => {
    db.prepare("INSERT INTO register_write_operations VALUES(?, 'synthetic', 'unknown','{}','')").run(id)
    db.prepare("INSERT INTO ota_write_operations VALUES(?, 'synthetic', 1, 'unknown','{}','')").run(id)
  })
}
try {
  let project: string, history: string, originalVersions = ''
  const source = open(src)
  try {
    const { app, send, store, cfg, api } = source
    await app.ready()
    assert.equal(existsSync(join(src, 'backups')), false)
    for (const opts of [
      { remoteAddress: '192.0.2.1', headers },
      { headers: { ...headers, origin: 'https://example.invalid' } },
      { headers: { ...headers, origin: 'http://example.invalid', host: 'example.invalid' } },
      { headers: {} },
    ]) assert.equal((await app.inject({ method: 'GET', url: base, ...opts })).statusCode, 403)
    assert.equal(existsSync(join(src, 'backups')), false)
    await send('/verify', { id: '../config.db' }, 400)
    await send('/restore', { id: 'none', confirmed: true }, 409)
    const device = cfg.createObject('测试', 'mock.invalid', 502)
    const group = cfg.createGroup(device.id, 'group', 3, 4096, 1)
    const reg = cfg.createRegister(group.id, device.id, 'old', 3, 4096, 'uint16')
    cfg.updateRegister(reg.id, { alias: '温度', unit: '°C', factor: 0.1 })
    cfg.createRule(reg.id, '>', 3, 'test')
    sqlite(src, db => { originalVersions = JSON.stringify(db.prepare('SELECT * FROM point_versions ORDER BY version_id').all()) })
    receipt(src, 'source')
    await store.withHistoryWrite(async conn => {
      await conn.run("INSERT INTO ps_experiments VALUES ('abc',1,100,200,true,'温度','备注','测试','mock',1,'r',1)")
      await conn.run('INSERT INTO ps_retention VALUES (TRUE, 0)')
    })
    store.write([{ objectId: device.id, slaveId: 1, area: 'holding-register', address: 4096, rawValue: 58, timestamp: new Date().toISOString(), quality: 'good', batchId: 'batch' }])
    history = (await send('/create', { kind: 'history' })).id
    project = (await send('/create', { kind: 'project' })).id
    const state = await send()
    assert.equal(state.entries.length, 2)
    assert.equal(state.entries[1].samples, 1)
    assert.equal(state.entries[1].experiments, 1)
    await source.stage(history)
    await send('/cancel', { id: history })
    assert.equal((await send()).pending, null)
    await send('/schedule', { frequency: 'weekly', time: '25:00', day: 1 }, 400)
    writeFileSync(join(src, 'backup-schedule.json'), 'corrupt')
    assert.equal((await send()).schedule.frequency, 'off')
    assert.match((await send()).schedule.error, /暂停/)
    const weekly = { frequency: 'weekly', time: '06:15', day: 1 } as const
    const next = nextBackupAfter(weekly, Date.parse('2026-01-05T06:15:00+08:00'))
    assert.equal(next, Date.parse('2026-01-12T06:15:00+08:00'))
    assert.equal(nextBackupAfter({ ...weekly, frequency: 'daily' }, Date.parse('2026-03-08T06:15:00+08:00')),
      Date.parse('2026-03-09T06:15:00+08:00'))
    const { next: due } = await send('/schedule', { ...weekly, frequency: 'daily' })
    await api.runScheduled(due)
    await api.runScheduled(due + 1000)
    assert.equal((await send()).entries.filter((item: any) => item.origin === 'automatic').length, 1)
    await store.withHistoryWrite(async conn => { await conn.run('DELETE FROM poll_data') })
    await source.stage(history)
  } finally { await source.close() }
  await applyPendingDatabaseRestore(src)
  assert.equal(restoreStatus(src).last?.error, undefined)
  const restored = open(src)
  try {
    const rows = await restored.store.withHistoryRead(async conn => (await conn.runAndReadAll('SELECT raw_value FROM poll_data')).getRows())
    assert.deepEqual(rows, [[58]])
    assert.equal(restored.cfg.listObjects()[0].isActive, 1)
    const { last, entries } = await restored.send()
    assert.equal(entries.find((e: any) => e.id === last.rollback)?.samples, 0)
    restored.cfg.updateRegister(1, { alias: 'changed' })
    await restored.send('/verify', { id: history }, 409)
  } finally { await restored.close() }
  const destination = open(dst)
  try {
    receipt(dst, 'local')
    await destination.send()
    for (const id of [history, project]) cpSync(join(src, 'backups', id), join(dst, 'backups', id), { recursive: true })
    assert.equal((await destination.send()).entries.length, 2)
    await destination.send('/verify', { id: history }, 409)
    await destination.store.withHistoryWrite(async conn => {
      await conn.run("INSERT INTO ps_experiments VALUES ('local',1,100,200,true,'保留','原库','原机','mock',2,'r',1)")
    })
    const { token } = await destination.send('/verify', { id: project })
    await destination.store.withHistoryWrite(async conn => { await conn.run("UPDATE ps_experiments SET revision='changed'") })
    await destination.send('/restore', { token, id: project, confirmed: true, acceptLocked: true }, 409)
    await destination.stage(project)
    receipt(dst, 'after-staging')
    const path = join(dst, 'backups', project, 'poll_data.parquet')
    const altered = readFileSync(path)
    altered[0] ^= 1
    writeFileSync(path, altered)
    await destination.send('/verify', { id: project }, 400)
  } finally { await destination.close() }
  await applyPendingDatabaseRestore(dst)
  assert.match(restoreStatus(dst).last?.error, /校验失败/)
  const target = open(dst)
  try {
    assert.equal(target.cfg.listObjects().length, 0)
    cpSync(join(src, 'backups', project), join(dst, 'backups', project), { recursive: true })
    await target.stage(project)
    await target.store.withHistoryWrite(async conn => { await conn.run("UPDATE ps_experiments SET revision='after-confirmation'") })
  } finally { await target.close() }
  await applyPendingDatabaseRestore(dst)
  assert.match(restoreStatus(dst).last?.error, /已锁定/)
  const confirmed = open(dst)
  try {
    assert.equal(confirmed.cfg.listObjects().length, 0)
    await confirmed.stage(project)
  } finally { await confirmed.close() }
  await applyPendingDatabaseRestore(dst)
  assert.equal(restoreStatus(dst).last?.error, undefined)
  const migrated = open(dst)
  try {
    assert.equal(migrated.cfg.listObjects()[0].isActive, 0)
    assert.equal(migrated.cfg.listRules().length, 1)
    assert.equal(migrated.cfg.listRegistersByObject(1)[0].alias, '温度')
    sqlite(dst, db => {
      for (const table of ['register_write_operations', 'ota_write_operations']) {
        assert.deepEqual(db.prepare('SELECT id FROM ' + table + ' ORDER BY id').all().map(r => r.id), ['after-staging', 'local'])
      }
      assert.equal(JSON.stringify(db.prepare('SELECT * FROM point_versions ORDER BY version_id').all()), originalVersions)
    })
    await migrated.store.withHistoryRead(async conn => {
      assert.deepEqual((await conn.runAndReadAll('SELECT raw_value,slave_id,batch_id FROM poll_data')).getRows(), [[58, 1, 'batch']])
      assert.deepEqual((await conn.runAndReadAll('SELECT locked,notes FROM ps_experiments')).getRows(), [[true, '备注']])
      assert.deepEqual((await conn.runAndReadAll('SELECT seconds FROM ps_retention')).getRows(), [[0]])
    })
    await migrated.stage(restoreStatus(dst).last.rollback)
  } finally { await migrated.close() }
  await applyPendingDatabaseRestore(dst)
  assert.equal(restoreStatus(dst).last?.error, undefined)
  const reverted = open(dst)
  try {
    assert.equal(reverted.cfg.listObjects().length, 0)
    await reverted.store.withHistoryRead(async conn => {
      assert.deepEqual((await conn.runAndReadAll('SELECT locked,notes FROM ps_experiments')).getRows(), [[true, '原库']])
    })
  } finally { await reverted.close() }
  // Interrupted offline switch. The next launch reverts, never opening the incomplete copy.
  const work = join(dst, '.database-switch')
  mkdirSync(work)
  writeFileSync(join(work, 'switch.json'), '{"format":"probestation-switch-v1"}')
  renameSync(join(dst, 'config.db'), join(work, 'old-config.db'))
  writeFileSync(join(dst, 'config.db'), 'incomplete')
  await applyPendingDatabaseRestore(dst)
  sqlite(dst, db => assert.equal(db.prepare('SELECT count(*) AS n FROM monitor_objects').get()?.n, 0))
  assert.equal(existsSync(work), false)
  console.log('Database archives: local guards, snapshots, schedules, integrity, recovery, migration and ledger isolation passed.')
} finally { rmSync(root, { recursive: true, force: true }) }
