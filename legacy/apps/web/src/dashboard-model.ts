import { baseType, decodeRegister, encodeRegister, isBinType, isHexType } from '../../../packages/core/src/codec'
import { parseRegisterWriteValue } from '../../../packages/core/src/register-write-value'
import { physicalValue } from './physical-value'

export type WidgetKind = 'metric' | 'gauge' | 'level' | 'status' | 'sparkline' | 'control'

export interface DashboardStatusRule {
  operator: '==' | '!=' | '>' | '>=' | '<' | '<='
  value: number
  label: string
  color: 'success' | 'warn' | 'danger' | 'accent' | 'neutral'
}

export interface DashboardControlPreset {
  label: string
  value: string
  tone?: 'default' | 'primary' | 'danger'
}

export interface DashboardWidget {
  id: string
  kind: WidgetKind
  locked?: boolean
  controlBound?: boolean
  title: string
  registerId: number | null
  valueMode: 'physical' | 'raw'
  colSpan: number // 1..12
  rowSpan: number // 1..4
  min: number
  max: number
  warnHigh?: number | null
  dangerHigh?: number | null
  accent?: 'blue' | 'emerald' | 'amber' | 'rose' | 'violet'
  orientation?: 'horizontal' | 'vertical'
  statusRules?: DashboardStatusRule[]
  controlPresets?: DashboardControlPreset[]
}

export interface DashboardLayout {
  version: 1
  updatedAt: string
  widgets: DashboardWidget[]
}

export interface DashboardRegister {
  id: number
  groupId: number
  objectId: number
  alias: string | null
  functionCode: number
  startAddress: number
  dataType: string
  unit: string | null
  factor: number
  offset: number
  enumJson: string | null
  decimalPlaces?: number | null
  slaveId?: number
}

export interface DashboardGroup {
  intervalMs?: number | null
  id: number
  name: string
  slaveId: number
  functionCode: number
  startAddress: number
  quantity: number
  isActive: number
  registers: DashboardRegister[]
}

export const WIDGET_DEFAULTS: Record<WidgetKind, { colSpan: number; rowSpan: number; min: number; max: number }> = {
  metric: { colSpan: 3, rowSpan: 1, min: 0, max: 100 },
  gauge: { colSpan: 4, rowSpan: 2, min: 0, max: 100 },
  level: { colSpan: 3, rowSpan: 2, min: 0, max: 100 },
  status: { colSpan: 3, rowSpan: 1, min: 0, max: 1 },
  sparkline: { colSpan: 6, rowSpan: 2, min: 0, max: 100 },
  control: { colSpan: 4, rowSpan: 1, min: 0, max: 1 },
}

export function createWidgetId(): string {
  return 'w_' + Date.now().toString(36) + '_' + Math.random().toString(36).slice(2, 7)
}

export function clampSpan(value: number, min: number, max: number): number {
  if (!Number.isFinite(value)) return min
  return Math.max(min, Math.min(max, Math.round(value)))
}

export function createDefaultWidget(kind: WidgetKind, reg: DashboardRegister | null, english = false): DashboardWidget {
  if (kind === 'control') reg = null
  const def = WIDGET_DEFAULTS[kind]
  const name = reg?.alias?.trim() || (reg ? `#${reg.id} (${reg.startAddress})` : english ? 'Unbound widget' : '未绑定组件')
  const base: DashboardWidget = {
    id: createWidgetId(),
    kind,
    title: name,
    registerId: reg?.id ?? null,
    valueMode: 'physical',
    colSpan: def.colSpan,
    rowSpan: def.rowSpan,
    min: def.min,
    max: def.max,
    warnHigh: null,
    dangerHigh: null,
    accent: 'blue',
  }
  if (kind === 'level') base.orientation = 'vertical'
  if (kind === 'status') {
    base.statusRules = reg?.enumJson ? [] : [
      { operator: '==', value: 0, label: english ? 'Off / Idle' : '停止 / 关闭', color: 'neutral' },
      { operator: '==', value: 1, label: english ? 'Running / On' : '运行 / 开启', color: 'success' },
      { operator: '>', value: 1, label: english ? 'Alert' : '异常状态', color: 'danger' },
    ]
  }
  if (kind === 'control') {
    base.registerId = null
    base.controlPresets = []
    base.controlBound = false
    base.rowSpan = 2
  }
  return base
}

export function buildAutoDashboard(groups: DashboardGroup[], deviceMode: string, english = false): DashboardWidget[] {
  const regs = groups.flatMap(g => g.registers)
  if (!regs.length) return []
  const widgets: DashboardWidget[] = []
  const numeric = regs.filter(r => !r.dataType.startsWith('hex') && !r.dataType.startsWith('bin'))

  // Row 1: KPI metric cards filling a clean 12-column row
  const kpiList = numeric.slice(0, 4)
  const kpiSpan = kpiList.length > 0 ? Math.floor(12 / kpiList.length) : 3
  for (const r of kpiList) {
    widgets.push({ ...createDefaultWidget('metric', r, english), colSpan: kpiSpan, rowSpan: 1 })
  }
  // Row 2: Gauge (4) + Sparkline (5) + Level (3) = 12 columns
  if (numeric[0]) {
    widgets.push({ ...createDefaultWidget('gauge', numeric[0], english), colSpan: 4, rowSpan: 2, min: 0, max: 1000 })
  }
  const trendReg = numeric[1] ?? numeric[0]
  if (trendReg) {
    widgets.push({ ...createDefaultWidget('sparkline', trendReg, english), colSpan: 5, rowSpan: 2 })
  }
  const levelReg = numeric[2] ?? numeric[0]
  if (levelReg) {
    widgets.push({ ...createDefaultWidget('level', levelReg, english), colSpan: 3, rowSpan: 2, min: 0, max: 1000 })
  }
  // Only a deliberate user binding should create a write control.
  const statusReg = regs.find(r => r.enumJson || r.functionCode === 1 || r.functionCode === 2)
  if (statusReg) {
    widgets.push({ ...createDefaultWidget('status', statusReg, english), colSpan: 12, rowSpan: 1 })
  }
  return widgets
}

const STORAGE_PREFIX = 'ps-dashboard-v1-'

export function loadDashboardLayout(deviceId: number): DashboardLayout | null {
  try {
    const raw = localStorage.getItem(STORAGE_PREFIX + deviceId)
    if (!raw) return null
    const parsed = JSON.parse(raw)
    if (!parsed || parsed.version !== 1 || !Array.isArray(parsed.widgets)) return null
    return parsed as DashboardLayout
  } catch {
    return null
  }
}

export function saveDashboardLayout(deviceId: number, widgets: DashboardWidget[]): boolean {
  try {
    const payload: DashboardLayout = { version: 1, updatedAt: new Date().toISOString(), widgets }
    localStorage.setItem(STORAGE_PREFIX + deviceId, JSON.stringify(payload))
    return true
  } catch {
    return false
  }
}

export function remapDashboardWidgets(
  widgets: readonly DashboardWidget[],
  registerIdMap: Readonly<Record<number, number>>,
): DashboardWidget[] {
  return widgets.map(widget => {
    const mappedId = widget.registerId != null && Object.hasOwn(registerIdMap, widget.registerId)
      ? registerIdMap[widget.registerId]
      : null
    return {
      ...widget,
      id: createWidgetId(),
      registerId: mappedId,
      statusRules: widget.statusRules ? widget.statusRules.map(rule => ({ ...rule })) : undefined,
      controlPresets: widget.controlPresets ? widget.controlPresets.map(preset => ({ ...preset })) : undefined,
    }
  })
}

export function cloneDashboardLayout(
  sourceDeviceId: number,
  targetDeviceId: number,
  registerIdMap: Readonly<Record<number, number>>,
): number {
  const source = loadDashboardLayout(sourceDeviceId)
  if (!source || !source.widgets.length) return 0
  const remapped = remapDashboardWidgets(source.widgets, registerIdMap)
  return saveDashboardLayout(targetDeviceId, remapped) ? remapped.length : 0
}

export function parseDashboardImport(text: string): DashboardWidget[] {
  const parsed = JSON.parse(text)
  const list = Array.isArray(parsed) ? parsed : Array.isArray(parsed?.widgets) ? parsed.widgets : null
  if (!list) throw new Error('Invalid dashboard JSON')
  const validKinds = new Set<WidgetKind>(['metric', 'gauge', 'level', 'status', 'sparkline', 'control'])
  return list
    .filter((item: any) => item && typeof item === 'object' && validKinds.has(item.kind))
    .map((item: any): DashboardWidget => ({
      id: typeof item.id === 'string' && item.id ? item.id : createWidgetId(),
      kind: item.kind,
      locked: item.locked === true,
      controlBound: item.kind === 'control' && item.controlBound === true,
      title: typeof item.title === 'string' ? item.title.slice(0, 80) : '',
      registerId: item.kind === 'control' && item.controlBound !== true ? null : Number.isSafeInteger(item.registerId) && item.registerId > 0 ? item.registerId : null,
      valueMode: item.valueMode === 'raw' ? 'raw' : 'physical',
      colSpan: clampSpan(Number(item.colSpan), 2, 12),
      rowSpan: clampSpan(Number(item.rowSpan), 1, 4),
      min: Number.isFinite(Number(item.min)) ? Number(item.min) : 0,
      max: Number.isFinite(Number(item.max)) && Number(item.max) > Number(item.min ?? 0) ? Number(item.max) : 100,
      warnHigh: item.warnHigh != null && Number.isFinite(Number(item.warnHigh)) ? Number(item.warnHigh) : null,
      dangerHigh: item.dangerHigh != null && Number.isFinite(Number(item.dangerHigh)) ? Number(item.dangerHigh) : null,
      accent: ['blue', 'emerald', 'amber', 'rose', 'violet'].includes(item.accent) ? item.accent : 'blue',
      orientation: item.orientation === 'horizontal' ? 'horizontal' : 'vertical',
      statusRules: Array.isArray(item.statusRules) ? item.statusRules : undefined,
      controlPresets: Array.isArray(item.controlPresets) ? item.controlPresets.filter((p: DashboardControlPreset) => p && typeof p.value === 'string' && typeof p.label === 'string') : undefined,
    }))
}

export function evaluateStatusRule(value: number | null, rules: DashboardStatusRule[] | undefined): DashboardStatusRule | null {
  if (value === null || !Number.isFinite(value) || !rules?.length) return null
  for (const rule of rules) {
    if (rule.operator === '==' && value === rule.value) return rule
    if (rule.operator === '!=' && value !== rule.value) return rule
    if (rule.operator === '>' && value > rule.value) return rule
    if (rule.operator === '>=' && value >= rule.value) return rule
    if (rule.operator === '<' && value < rule.value) return rule
    if (rule.operator === '<=' && value <= rule.value) return rule
  }
  return null
}

export function reorderWidgets(widgets: DashboardWidget[], fromId: string, toId: string): DashboardWidget[] {
  if (fromId === toId) return widgets
  if (widgets.some(w => w.locked)) {
    const free = widgets.filter(w => !w.locked)
    const ordered = reorderWidgets(free, fromId, toId)
    if (free === ordered) return widgets
    let pos = 0
    return widgets.map(w => w.locked ? w : ordered[pos++])
  }
  const fromIdx = widgets.findIndex(w => w.id === fromId)
  const toIdx = widgets.findIndex(w => w.id === toId)
  if (fromIdx < 0 || toIdx < 0) return widgets
  const next = [...widgets]
  const [moved] = next.splice(fromIdx, 1)
  next.splice(toIdx, 0, moved)
  return next
}

/** Do not round a fractional setpoint to an integer register, or let the codec wrap an overflow. */
export function dashboardWritePreview(reg: DashboardRegister, input: string, mode: 'raw' | 'physical') {
  const type = baseType(reg.dataType)
  const radix = isHexType(type) || isBinType(type)
  let raw = input.trim()
  if (!raw) return null
  try {
    if (mode === 'physical') {
      const { factor, offset } = reg
      if (radix || !factor || !Number.isFinite(factor) || !Number.isFinite(offset)) return null
      if (/^u?int64$/.test(type) && Number.isSafeInteger(factor) && Number.isSafeInteger(offset) && /^[-+]?\d+(?:\.0+)?$/.test(raw)) {
        const delta = BigInt(raw.split('.')[0]) - BigInt(offset)
        if (delta % BigInt(factor) !== 0n) return null
        raw = String(delta / BigInt(factor))
      } else {
        let n = (Number(raw) - offset) / factor
        if (/^u?int/.test(type)) {
          const rounded = Math.round(n)
          if (!Number.isSafeInteger(rounded) || Math.abs(n - rounded) > Math.min(1e-7, 4 * Number.EPSILON * Math.max(1, Math.abs(n)))) return null
          n = rounded
        }
        raw = String(n)
      }
    }
    const parsed = parseRegisterWriteValue(reg.dataType, raw)
    if (type.startsWith('q') && (parsed < -1 || parsed >= 1)) return null
    const decoded = decodeRegister(reg.dataType, encodeRegister(reg.dataType, parsed))
    if (/^u?int/.test(type) && decoded !== parsed || typeof decoded === 'number' && !Number.isFinite(decoded)) return null
    return { raw, physical: physicalValue(decoded, reg).value }
  } catch { return null }
}
