import assert from 'node:assert/strict'
import { ConfigStore } from '../packages/config/src/index.ts'
import { remapDashboardWidgets, type DashboardWidget } from '../apps/web/src/dashboard-model.ts'

const cfg = new ConfigStore({ dbPath: ':memory:' })
try {
  // 1. Create source device with 2 groups (different slaveIds), 3 registers (full semantics), 2 alarm rules
  const src = cfg.createObject('1# 温控表', '192.168.1.11', 502, 'master', { slaveId: 1, pollIntervalMs: 500, timeoutMs: 2000 })
  const g1 = cfg.createGroup(src.id, '温度区', 3, 0, 4, 'read', 1)
  const g2 = cfg.createGroup(src.id, '状态区', 4, 10, 2, 'read', 5)
  const r1 = cfg.createRegister(g1.id, src.id, '入口温度', 3, 0, 'float32', { unit: '℃', factor: 0.1, offset: -5, decimalPlaces: 1 })
  const r2 = cfg.createRegister(g1.id, src.id, '运行状态', 3, 2, 'uint16', { enumJson: '{"0":"停机","1":"运行"}' })
  const r3 = cfg.createRegister(g2.id, src.id, '故障码', 4, 10, 'uint16')
  cfg.createRule(r1.id, '>', 800, '超温告警')
  cfg.createRule(r3.id, '!=', 0, '设备故障')

  // 2. Clone preview reports exact counts
  const preview = cfg.getObjectClonePreview(src.id)
  assert.deepEqual(preview, { sourceId: src.id, groups: 2, registers: 3, rules: 2 })

  // 3. Full clone with syncGroupSlaveId = true, default isActive = 0
  const cloned = cfg.cloneObject(src.id, {
    name: '2# 温控表',
    ip: '192.168.1.12',
    port: 502,
    slaveId: 2,
    copyGroups: true,
    syncGroupSlaveId: true,
    copyRules: true,
  })
  assert.equal(cloned.device.name, '2# 温控表')
  assert.equal(cloned.device.ip, '192.168.1.12')
  assert.equal(cloned.device.slaveId, 2)
  assert.equal(cloned.device.isActive, 0, 'cloned device defaults to paused for safety')
  assert.equal(cloned.device.pollIntervalMs, 500, 'inherits sampling interval when omitted')
  assert.deepEqual(cloned.summary, { groups: 2, registers: 3, rules: 2 })

  const newGroups = cfg.listGroups(cloned.device.id)
  assert.equal(newGroups.length, 2)
  assert.deepEqual(newGroups.map(g => g.slaveId), [2, 2], 'syncGroupSlaveId updates every group slaveId to new device slaveId')

  const newRegs = cfg.listRegistersByObject(cloned.device.id)
  assert.equal(newRegs.length, 3)
  const newTemp = newRegs.find(r => r.alias === '入口温度')!
  assert.equal(newTemp.id, cloned.registerIdMap[r1.id])
  assert.equal(newTemp.dataType, 'float32')
  assert.equal(newTemp.unit, '℃')
  assert.equal(newTemp.factor, 0.1)
  assert.equal(newTemp.offset, -5)
  assert.equal(newTemp.decimalPlaces, 1)
  const newState = newRegs.find(r => r.alias === '运行状态')!
  assert.equal(newState.enumJson, '{"0":"停机","1":"运行"}')

  // Alarm rules remapped strictly to new register IDs, source rules untouched
  const allRules = cfg.listRules()
  assert.equal(allRules.length, 4)
  const clonedRules = allRules.filter(rule => Object.values(cloned.registerIdMap).includes(rule.registerId))
  assert.equal(clonedRules.length, 2)
  assert.ok(clonedRules.some(rule => rule.registerId === cloned.registerIdMap[r1.id] && rule.threshold === 800 && rule.message === '超温告警'))
  assert.ok(clonedRules.some(rule => rule.registerId === cloned.registerIdMap[r3.id] && rule.operator === '!='))

  // 4. Clone with syncGroupSlaveId = false preserves original per-group slave IDs (multi-slave gateway)
  const gwClone = cfg.cloneObject(src.id, {
    name: '2# 网关',
    ip: '192.168.1.20',
    slaveId: 9,
    isActive: 1,
    copyGroups: true,
    syncGroupSlaveId: false,
    copyRules: false,
  })
  assert.equal(gwClone.device.isActive, 1)
  assert.deepEqual(cfg.listGroups(gwClone.device.id).map(g => g.slaveId), [1, 5])
  assert.deepEqual(gwClone.summary, { groups: 2, registers: 3, rules: 0 })

  // 5. Clone with copyGroups = false creates empty device with inherited connection settings
  const emptyClone = cfg.cloneObject(src.id, { name: '仅复制参数', ip: '192.168.1.30', copyGroups: false })
  assert.deepEqual(emptyClone.summary, { groups: 0, registers: 0, rules: 0 })
  assert.equal(cfg.listGroups(emptyClone.device.id).length, 0)

  // 6. Missing source throws 404
  assert.throws(() => cfg.cloneObject(999999, { name: 'Missing' }), /不存在/)

  // 7. Dashboard widget remapping maps old registerIds to new registerIds and creates fresh widget IDs
  const srcWidgets: DashboardWidget[] = [
    { id: 'w1', kind: 'metric', title: '温度', registerId: r1.id, valueMode: 'physical', colSpan: 4, rowSpan: 1, min: 0, max: 100, warnHigh: 70, dangerHigh: 90, accent: 'blue' },
    { id: 'w2', kind: 'status', title: '状态', registerId: r2.id, valueMode: 'raw', colSpan: 4, rowSpan: 1, min: 0, max: 1, warnHigh: null, dangerHigh: null, accent: 'emerald' },
    { id: 'w3', kind: 'metric', title: '未绑定', registerId: 99999, valueMode: 'physical', colSpan: 4, rowSpan: 1, min: 0, max: 100, warnHigh: null, dangerHigh: null, accent: 'amber' },
  ]
  const remapped = remapDashboardWidgets(srcWidgets, cloned.registerIdMap)
  assert.equal(remapped.length, 3)
  assert.notEqual(remapped[0].id, 'w1')
  assert.equal(remapped[0].registerId, cloned.registerIdMap[r1.id])
  assert.equal(remapped[1].registerId, cloned.registerIdMap[r2.id])
  assert.equal(remapped[2].registerId, null, 'unmapped registerId clears safely instead of pointing to old device')

  console.log('DEVICE CLONE OK: atomic clone preview, full groups/points/semantics/rules copy, slaveId sync toggle, empty-groups mode, 404 guard, dashboard widget remapping')
} finally {
  await cfg.close()
}
