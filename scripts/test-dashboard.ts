import assert from 'node:assert/strict'
import {
  buildAutoDashboard,
  clampSpan,
  createDefaultWidget,
  evaluateStatusRule,
  parseDashboardImport,
  reorderWidgets,
} from '../apps/web/src/dashboard-model.ts'

const groups = [
  {
    id: 1,
    name: 'Holding',
    slaveId: 1,
    functionCode: 3,
    startAddress: 0,
    quantity: 4,
    isActive: 1,
    registers: [
      { id: 10, groupId: 1, objectId: 1, alias: '温度', functionCode: 3, startAddress: 0, dataType: 'uint16', unit: '℃', factor: 0.1, offset: 0, enumJson: null },
      { id: 11, groupId: 1, objectId: 1, alias: '压力', functionCode: 3, startAddress: 1, dataType: 'uint16', unit: 'kPa', factor: 1, offset: 0, enumJson: null },
      { id: 12, groupId: 1, objectId: 1, alias: '液位', functionCode: 3, startAddress: 2, dataType: 'uint16', unit: '%', factor: 1, offset: 0, enumJson: null },
      { id: 13, groupId: 1, objectId: 1, alias: '状态', functionCode: 3, startAddress: 3, dataType: 'uint16', unit: null, factor: 1, offset: 0, enumJson: '{"0":"停机","1":"运行"}' },
    ],
  },
]

const auto = buildAutoDashboard(groups, 'master', false)
assert.ok(auto.length >= 7)
assert.ok(auto.some(w => w.kind === 'metric'))
assert.ok(auto.some(w => w.kind === 'gauge'))
assert.ok(auto.some(w => w.kind === 'sparkline'))
assert.ok(auto.some(w => w.kind === 'level'))
assert.ok(auto.some(w => w.kind === 'status'))
assert.ok(auto.some(w => w.kind === 'control'))

const slaveAuto = buildAutoDashboard(groups, 'slave', false)
assert.equal(slaveAuto.some(w => w.kind === 'control'), false, 'slave devices should not auto-create master write controls')

const reordered = reorderWidgets(auto, auto[0].id, auto[2].id)
assert.equal(reordered[2].id, auto[0].id)
assert.equal(reordered.length, auto.length)

const roundtrip = parseDashboardImport(JSON.stringify({ version: 1, widgets: auto }))
assert.equal(roundtrip.length, auto.length)
assert.equal(roundtrip[0].kind, auto[0].kind)
assert.equal(clampSpan(99, 2, 12), 12)
assert.equal(clampSpan(-5, 2, 12), 2)

const statusWidget = createDefaultWidget('status', groups[0].registers[3], false)
assert.equal(evaluateStatusRule(0, statusWidget.statusRules)?.color, 'neutral')
assert.equal(evaluateStatusRule(1, statusWidget.statusRules)?.color, 'success')
assert.equal(evaluateStatusRule(5, statusWidget.statusRules)?.color, 'danger')
assert.equal(evaluateStatusRule(null, statusWidget.statusRules), null)

console.log('DASHBOARD MODEL OK: auto-build, reorder, JSON import, span clamp, status rules')
