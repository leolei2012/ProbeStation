import assert from 'node:assert/strict'
import {
  buildAutoDashboard,
  clampSpan,
  createDefaultWidget,
  evaluateStatusRule,
  dashboardWritePreview,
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
assert.equal(auto.some(w => w.kind === 'control'), false, 'auto-generated dashboards must be display only')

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

assert.deepEqual(auto.find(w => w.kind === 'status')?.statusRules, [], 'configured enums must not be overridden by guessed states')
const statusWidget = createDefaultWidget('status', null, false)
assert.equal(evaluateStatusRule(0, statusWidget.statusRules)?.color, 'neutral')
assert.equal(evaluateStatusRule(1, statusWidget.statusRules)?.color, 'success')
assert.equal(evaluateStatusRule(5, statusWidget.statusRules)?.color, 'danger')
assert.equal(evaluateStatusRule(null, statusWidget.statusRules), null)

const locked = auto.map((w, i) => ({ ...w, locked: i === 1 }))
assert.equal(reorderWidgets(locked, locked[0].id, locked[2].id)[1], locked[1])
assert.equal(reorderWidgets(locked, locked[1].id, locked[2].id), locked)
const temp = groups[0].registers[0]
assert.equal(createDefaultWidget('control', temp).registerId, null)
assert.equal(dashboardWritePreview(temp, '58.3', 'physical')?.raw, '583')
assert.equal(dashboardWritePreview(temp, '58.35', 'physical'), null)
assert.equal(dashboardWritePreview(temp, '-1', 'raw'), null)
assert.equal(dashboardWritePreview({ ...temp, factor: 0 }, '10', 'physical'), null)
assert.equal(dashboardWritePreview({ ...temp, factor: 1, dataType: 'uint64' }, '18446744073709551615', 'physical')?.raw, '18446744073709551615')
assert.equal(dashboardWritePreview({ ...temp, dataType: 'hex16' }, '0x1234', 'raw')?.raw, '0x1234')
console.log('DASHBOARD MODEL OK: auto-build, reorder, JSON import, span clamp, status rules')
