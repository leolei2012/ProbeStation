import assert from 'node:assert/strict'
import Fastify from 'fastify'
import { ConfigStore } from '../packages/config/src/index.ts'
import { registerGroupSettings } from '../packages/api/src/group-settings.ts'
import { formatAddressSpan, nextFreeAddress, planPointDelete, planPointInsert } from '../packages/core/src/point-table-mutation.ts'

// 1. Pure formatting & address suggestion checks
assert.equal(formatAddressSpan(0, 'int16'), '0')
assert.equal(formatAddressSpan(2, 'float32'), '2~3')
assert.equal(formatAddressSpan(4, 'float64-LE'), '4~7')
assert.equal(nextFreeAddress({ startAddress: 10 }, []), 10)
assert.equal(nextFreeAddress({ startAddress: 0 }, [
  { startAddress: 0, dataType: 'int16' },
  { startAddress: 2, dataType: 'float32' },
]), 4)

// 2. Full in-memory ConfigStore + Fastify route integration
const cfg = new ConfigStore({ dbPath: ':memory:' })
const app = Fastify()
registerGroupSettings(app, cfg)

try {
  const device = cfg.createObject('Mock PLC', 'mock.invalid', 502)
  const group = cfg.createGroup(device.id, 'Main', 3, 0, 4)
  const r0 = cfg.createRegister(group.id, device.id, 'Voltage', 3, 0, 'uint16')
  const r1 = cfg.createRegister(group.id, device.id, 'Current', 3, 1, 'uint16')
  const r2 = cfg.createRegister(group.id, device.id, 'Power', 3, 2, 'float32')
  const powerRule = cfg.createRule(r2.id, '>', 100, 'High Power')

  const readSnap = async () => {
    const res = await app.inject({ method: 'GET', url: `/api/groups/${group.id}/settings` })
    assert.equal(res.statusCode, 200)
    return res.json()
  }

  // 2a. Reject inserting strictly inside a multi-word register (addr 3 is inside Power 2~3)
  let snap = await readSnap()
  assert.throws(() => planPointInsert(snap, { mode: 'shift', startAddress: 3, dataType: 'uint16', alias: 'Bad' }), /多字点位/)

  // 2b. Reject fixed insert overlapping existing register
  assert.throws(() => planPointInsert(snap, { mode: 'fixed', startAddress: 2, dataType: 'uint16', alias: 'Overlap' }), /重叠/)

  // 2c. Insert in the middle with SHIFT (float32 at addr 1 -> r1 moves 1->3, r2 moves 2->4, group expands 4->6)
  const shiftPlan = planPointInsert(snap, { mode: 'shift', startAddress: 1, dataType: 'float32', alias: 'Frequency', unit: 'Hz', factor: 0.1 })
  assert.equal(shiftPlan.shifts.length, 2)
  assert.deepEqual(shiftPlan.shifts.map(s => [s.id, s.fromAddress, s.toAddress]), [[r1.id, 1, 3], [r2.id, 2, 4]])
  assert.deepEqual(shiftPlan.groupAfter, { startAddress: 0, quantity: 6 })

  const shiftRes = await app.inject({
    method: 'POST',
    url: `/api/groups/${group.id}/points/insert`,
    payload: {
      expectedRevision: snap.revision,
      point: { mode: 'shift', startAddress: 1, dataType: 'float32', alias: 'Frequency', unit: 'Hz', factor: 0.1 },
    },
  })
  assert.equal(shiftRes.statusCode, 200)
  const shiftBody = shiftRes.json()
  assert.equal(shiftBody.shifted.length, 2)
  assert.deepEqual(
    shiftBody.snapshot.registers.map((r: any) => [r.alias, r.startAddress, r.dataType]),
    [
      ['Voltage', 0, 'uint16'],
      ['Frequency', 1, 'float32'],
      ['Current', 3, 'uint16'],
      ['Power', 4, 'float32'],
    ],
  )
  assert.equal(shiftBody.snapshot.group.quantity, 6)
  // Surviving shifted point retains its alarm rule
  assert.equal(shiftBody.snapshot.rules.length, 1)
  assert.equal(shiftBody.snapshot.rules[0].id, powerRule.id)

  // 2d. Stale revision is rejected with 409
  const staleRes = await app.inject({
    method: 'POST',
    url: `/api/groups/${group.id}/points/insert`,
    payload: {
      expectedRevision: snap.revision,
      point: { mode: 'fixed', startAddress: 6, dataType: 'int16', alias: 'Stale' },
    },
  })
  assert.equal(staleRes.statusCode, 409)

  // 2e. Append at sparse address (addr 10) with fixed mode -> auto-expands group quantity to 11 without moving existing points
  snap = await readSnap()
  const appendRes = await app.inject({
    method: 'POST',
    url: `/api/groups/${group.id}/points/insert`,
    payload: {
      expectedRevision: snap.revision,
      point: { mode: 'fixed', startAddress: 10, dataType: 'uint16', alias: 'Temp' },
    },
  })
  assert.equal(appendRes.statusCode, 200)
  assert.equal(appendRes.json().snapshot.group.quantity, 11)
  assert.equal(appendRes.json().shifted.length, 0)

  // 2f. Insert into the sparse gap (addr 7) with fixed mode -> other points untouched
  snap = await readSnap()
  const gapRes = await app.inject({
    method: 'POST',
    url: `/api/groups/${group.id}/points/insert`,
    payload: {
      expectedRevision: snap.revision,
      point: { mode: 'fixed', startAddress: 7, dataType: 'int16', alias: 'GapPoint' },
    },
  })
  assert.equal(gapRes.statusCode, 200)
  assert.equal(gapRes.json().shifted.length, 0)
  assert.equal(gapRes.json().snapshot.registers.find((r: any) => r.alias === 'Temp').startAddress, 10)

  // 2g. Delete point with alarm rule requires explicit confirmedRuleIds
  snap = await readSnap()
  const badDelRes = await app.inject({
    method: 'POST',
    url: `/api/groups/${group.id}/points/delete`,
    payload: { expectedRevision: snap.revision, registerId: r2.id, mode: 'keep' },
  })
  assert.equal(badDelRes.statusCode, 400)

  // 2h. Delete point in SHIFT mode (delete Frequency width 2 -> Current 3->1, Power 4->2, GapPoint 7->5, Temp 10->8, quantity 11->9)
  const freqId = shiftBody.createdRegisterId
  const delPlan = planPointDelete(snap, { registerId: freqId, mode: 'shift' })
  assert.equal(delPlan.shifts.length, 4)
  assert.equal(delPlan.groupAfter.quantity, 9)

  const delShiftRes = await app.inject({
    method: 'POST',
    url: `/api/groups/${group.id}/points/delete`,
    payload: { expectedRevision: snap.revision, registerId: freqId, mode: 'shift' },
  })
  assert.equal(delShiftRes.statusCode, 200)
  assert.deepEqual(
    delShiftRes.json().snapshot.registers.map((r: any) => [r.alias, r.startAddress]),
    [
      ['Voltage', 0],
      ['Current', 1],
      ['Power', 2],
      ['GapPoint', 5],
      ['Temp', 8],
    ],
  )
  assert.equal(delShiftRes.json().snapshot.group.quantity, 9)

  // 2i. Delete point with alarm rule (keep mode, confirmedRuleIds provided)
  snap = await readSnap()
  const delRuleRes = await app.inject({
    method: 'POST',
    url: `/api/groups/${group.id}/points/delete`,
    payload: { expectedRevision: snap.revision, registerId: r2.id, mode: 'keep', confirmedRuleIds: [powerRule.id] },
  })
  assert.equal(delRuleRes.statusCode, 200)
  assert.deepEqual(delRuleRes.json().deletedRuleIds, [powerRule.id])
  assert.equal(delRuleRes.json().snapshot.rules.length, 0)
  // Keep mode preserves subsequent addresses
  assert.equal(delRuleRes.json().snapshot.registers.find((r: any) => r.alias === 'GapPoint').startAddress, 5)
  assert.equal(delRuleRes.json().snapshot.registers.find((r: any) => r.alias === 'Temp').startAddress, 8)

  console.log('POINT TABLE MUTATION OK: append, middle-insert (shift & fixed), multi-word overlap checks, stale-revision 409, delete (keep & shift), alarm-rule confirmation, group auto-sync')
} finally {
  await app.close()
  await cfg.close()
}
