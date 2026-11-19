import assert from 'node:assert/strict'
import { DatabaseSync } from 'node:sqlite'
import { RegisterWrites, installRegisterWriteSchema } from '../packages/config/src/register-writes.ts'
import { registerWriteChannel, registerWriteSource, type GuardedWritePlan } from '../packages/core/src/guarded-register-write.ts'

// State-machine fixture only. No driver, frame encoder, endpoint, process or file is used.
// The deliberately non-routable metadata is not a valid prepare/send destination.
const db = new DatabaseSync(':memory:')
db.exec('CREATE TABLE monitor_objects(id INTEGER); CREATE TABLE register_groups(id INTEGER); CREATE TABLE registers(id INTEGER);')
installRegisterWriteSchema(db)
const device = { id: 1, name: 'memory-only', mode: 'master', transport: 'tcp', ip: 'MEMORY_ONLY', port: 0,
  serialPath: null, baudRate: 9600, parity: 'none', dataBits: 8, stopBits: 1, flowControl: 'none' }
const group = { id: 1, objectId: 1, slaveId: 1, functionCode: 3, startAddress: 0, quantity: 1 }
const register = { id: 1, groupId: 1, objectId: 1, functionCode: 3, startAddress: 0, dataType: 'uint16' }
const graph = () => ({ device, group, register, registers: [register] })
let scope = 'owner-A', next = 0, memoryAccepts = 0
const a = new RegisterWrites(() => db, () => scope, graph, error => { throw error })
const b = new RegisterWrites(() => db, () => 'observer-B', graph, error => { throw error })
const clone = new RegisterWrites(() => db, () => 'owner-A', graph, error => { throw error })
function seed(state: 'prepared' | 'sending' | 'unknown' | 'reviewed-unknown' = 'prepared', owner = scope) {
  const id = `00000000-0000-4000-8000-${String(++next).padStart(12, '0')}`
  const revision = String(db.prepare('SELECT revision FROM register_write_revision').get()!.revision)
  const plan: GuardedWritePlan = { version: 1, id, scope: owner, revision, channel: registerWriteChannel(device),
    source: registerWriteSource(device, group, register), value: '0', words: [], functionCode: 6, timeoutMs: 100, expiresAt: Date.now() + 60000 }
  db.prepare('INSERT INTO register_write_operations(id,channel,state,plan) VALUES(?,?,?,?)').run(id, plan.channel, state, JSON.stringify(plan))
  return plan
}
function stored(id: string) { return db.prepare('SELECT state,plan,message FROM register_write_operations WHERE id=?').get(id) }
function refused(action: () => unknown) {
  assert.throws(action, (error: any) => error.statusCode === 409 && error.code === 'REGISTER_WRITE_OWNER_UNVERIFIED')
}
try {
  const running = seed(); assert.equal(a.claim(running.id).claimed, true)
  const beforeRead = stored(running.id)
  assert.equal(b.get(running.id).state, 'sending', 'a different scope is not evidence the original sender stopped')
  assert.deepEqual(stored(running.id), beforeRead, 'foreign reads must not change another sender state')
  refused(() => b.finish(running.id, 'not-sent', 'untrusted completion'))
  refused(() => b.send(running, () => assert.fail('foreign observer cannot accept')))
  refused(() => clone.finish(running.id, 'acknowledged', 'copied scope is not ownership'))
  refused(() => clone.send(running, () => assert.fail('scope equality alone cannot accept')))
  assert.deepEqual(stored(running.id), beforeRead)
  a.send(running, () => memoryAccepts++)
  refused(() => a.send(running, () => assert.fail('one local acceptance attempt only')))
  assert.equal(memoryAccepts, 1)
  assert.equal(a.finish(running.id, 'acknowledged', 'synthetic settled result').state, 'acknowledged', 'foreign reads cannot steal owner completion')
  assert.deepEqual(a.pending(device).operations, [])

  const local = seed(); a.claim(local.id)
  assert.equal(a.finish(local.id, 'unknown', 'synthetic uncertainty').state, 'unknown')
  for (const connection of [a, b, clone]) {
    const before = stored(local.id)
    refused(() => connection.reviewUnknown(local.id))
    assert.deepEqual(stored(local.id), before, 'human confirmation is not sender quiescence proof')
  }
  const waiting = seed()
  assert.equal(a.claim(waiting.id).claimed, false, 'unknown remains a channel blocker')
  assert.equal(a.get(waiting.id).state, 'not-sent')

  // Isolate another synthetic channel without creating a real device or emitting bytes.
  db.prepare("UPDATE register_write_operations SET channel='memory-completed' WHERE id=?").run(local.id)
  const unfinished = seed(); a.claim(unfinished.id)
  scope = 'owner-A-reopened'
  assert.equal(a.get(unfinished.id).state, 'sending')
  refused(() => a.finish(unfinished.id, 'not-sent', 'reopen is not a stop proof'))
  refused(() => a.send(unfinished, () => assert.fail('reopened lifetime cannot accept')))
  assert.throws(() => a.reviewUnknown(unfinished.id), /发送中记录保持阻止/)
  assert.equal(stored(unfinished.id)!.state, 'sending')
  const blocked = seed(); assert.equal(a.claim(blocked.id).claimed, false)

  db.prepare("UPDATE register_write_operations SET channel='memory-unfinished' WHERE id=?").run(unfinished.id)
  const legacy = seed('reviewed-unknown', 'older-owner')
  assert.equal(a.get(legacy.id).state, 'unknown', 'legacy human review is not termination proof')
  assert.equal(a.pending(device).operations.find(row => row.id === legacy.id)?.state, 'unknown', 'legacy blockers must be discoverable')
  assert.equal(stored(legacy.id)!.state, 'reviewed-unknown', 'read projection preserves the original record')
  refused(() => a.reviewUnknown(legacy.id))
  const behindLegacy = seed(); assert.equal(a.claim(behindLegacy.id).claimed, false)
  db.prepare("UPDATE register_write_operations SET channel='memory-legacy' WHERE id=?").run(legacy.id)
  const failed = seed(); a.claim(failed.id)
  a.send(failed, () => memoryAccepts++)
  db.exec("CREATE TRIGGER reject_completion BEFORE UPDATE ON register_write_operations BEGIN SELECT RAISE(ABORT,'synthetic journal failure'); END")
  assert.throws(() => a.finish(failed.id, 'unknown', 'synthetic'), /synthetic journal failure/)
  assert.equal(stored(failed.id)!.state, 'sending', 'failed journaling retains the durable blocker')
  refused(() => a.send(failed, () => assert.fail('journal failure cannot repeat acceptance')))
  assert.equal(memoryAccepts, 2)
  console.log('REGISTER WRITE OWNERSHIP OK: pure in-memory states, foreign reads/completion, copied scope, one-use acceptance, local/foreign/reopened uncertainty refusal, persistent blockers and journal failure; no wire, endpoint, process or file')
} finally { db.close() }
