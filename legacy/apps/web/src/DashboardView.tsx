import { useEffect, useMemo, useRef, useState } from 'react'
import { decodeRegister, formatRegisterValue, isBinType, isHexType, parseEnum, registerWidth } from '../../../packages/core/src/codec'
import { configuredSourceSample as sourceSample } from '../../../packages/core/src/sample-source'
import { sameResponseBatch } from '../../../packages/core/src/sample-batch'
import { registerWriteSource } from '../../../packages/core/src/guarded-register-write'
import { curveValue, displayNumber, physicalValue } from './physical-value'
import { useDashboardLayout } from './use-dashboard-layout'
import { groupStaleAfterMs, pointHealth, type Sample } from './observation'
import { writeRequest } from './register-write-client'
import {
  buildAutoDashboard,
  clampSpan,
  createDefaultWidget,
  createWidgetId,
  evaluateStatusRule,
  dashboardWritePreview,
  parseDashboardImport,
  reorderWidgets,
  type DashboardGroup,
  type DashboardRegister,
  type DashboardWidget,
  type WidgetKind,
} from './dashboard-model'
import './dashboard.css'

export interface DashboardDevice {
  id: number
  name: string
  ip: string
  port: number
  mode: string
  isActive: number
  transport: string
  serialPath: string | null
  baudRate: number
  parity: string
  stopBits: number
  dataBits: number
  flowControl: string
  slaveId: number
  pollMode?: string
  pollIntervalMs: number
  timeoutMs: number
}

interface Reading {
  reg: DashboardRegister
  group: DashboardGroup
  numeric: number | null
  display: string
  sampleKey?: string
  rawDisplay: string
  unit: string
  enumLabel: string | null
  stale: boolean
  invalid: boolean
  writable: boolean
  ageSeconds: number | null
}

function areaForFc(fc: number): string {
  if (fc === 1 || fc === 5 || fc === 15) return 'coil'
  if (fc === 2) return 'discrete-input'
  if (fc === 4) return 'input-register'
  return 'holding-register'
}

function resolveReading(
  reg: DashboardRegister,
  group: DashboardGroup,
  device: DashboardDevice,
  latest: Record<string, Sample>,
  groupErrors: Record<number, string>,
  now: number,
  threshold: number,
  mode: 'physical' | 'raw',
): Reading {
  const area = areaForFc(group.functionCode)
  const slaveId = device.mode === 'slave' ? device.slaveId : group.slaveId
  const width = registerWidth(reg.dataType)
  const samples = Array.from({ length: width }, (_, i) => sourceSample(latest, device.id, area, reg.startAddress + i, slaveId))
  const health = pointHealth(samples, now, groupStaleAfterMs(threshold, group, device), !device.isActive || !group.isActive, !!groupErrors[group.id])
  const words = samples.map(s => s?.rawValue).filter((v): v is number => typeof v === 'number')
  const enough = words.length === width && reg.startAddress + width <= group.startAddress + group.quantity && sameResponseBatch(samples)
  const writable = device.mode === 'master' && group.functionCode === 3 && reg.startAddress >= group.startAddress && reg.startAddress + width <= group.startAddress + group.quantity
  if (!enough) {
    return { reg, group, numeric: null, display: '—', rawDisplay: '—', unit: reg.unit ?? '', enumLabel: null, stale: health.stale, invalid: true, writable, ageSeconds: health.ageSeconds }
  }
  const isRawType = isHexType(reg.dataType) || isBinType(reg.dataType)
  const decoded = decodeRegister(reg.dataType, words)
  const rawDisplay = isRawType ? formatRegisterValue(reg.dataType, words) : displayNumber(decoded)
  const enumMap = isRawType ? null : parseEnum(reg.enumJson)
  const enumLabel = enumMap && (typeof decoded === 'bigint' || Number.isInteger(decoded)) ? (enumMap[String(decoded)] ?? null) : null
  const phys = physicalValue(decoded, reg)
  const rawNum = typeof decoded === 'bigint' ? (Number.isFinite(Number(decoded)) ? Number(decoded) : null) : decoded
  const numeric = isRawType ? null : curveValue(rawNum, reg, mode)
  const display = mode === 'physical' && !isRawType ? (phys.value ?? '—') : rawDisplay
  return { reg, group, sampleKey: String(samples[0]?.batchId ?? health.timestamp), numeric, display, rawDisplay, unit: mode === 'physical' && !isRawType ? (reg.unit ?? '') : '', enumLabel, stale: health.stale, invalid: false, writable, ageSeconds: health.ageSeconds }
}

const ACCENT_HEX: Record<NonNullable<DashboardWidget['accent']>, string> = {
  blue: '#2563eb',
  emerald: '#10b981',
  amber: '#f59e0b',
  rose: '#ef4444',
  violet: '#7c3aed',
}

const WIDGET_PALETTE: Array<{ kind: WidgetKind; zh: string; en: string; descZh: string; descEn: string; icon: string }> = [
  { kind: 'metric', zh: '数值指标卡', en: 'Metric KPI', descZh: '大字号读数、单位与超限变色', descEn: 'Large readout, unit & thresholds', icon: '123' },
  { kind: 'gauge', zh: '圆弧仪表盘', en: 'Radial Gauge', descZh: '量程刻度仪表与警戒区间', descEn: 'Arc dial with range & alerts', icon: '◔' },
  { kind: 'level', zh: '液位 / 进度棒', en: 'Level / Tank', descZh: '液位柱或进度条可视化', descEn: 'Vertical tank or linear bar', icon: '▮' },
  { kind: 'status', zh: '状态指示灯', en: 'Status Lamp', descZh: '发光灯珠与多态文字映射', descEn: 'LED indicator & state rules', icon: '●' },
  { kind: 'sparkline', zh: '迷你实时趋势', en: 'Live Trend', descZh: '卡片内高频实时折线图', descEn: 'Scrolling live sparkline chart', icon: '∿' },
  { kind: 'control', zh: '控制开关 / 写值', en: 'Write Control', descZh: '快捷下发保持寄存器写入', descEn: 'Safe bound register write buttons', icon: '⏻' },
]

function toneForValue(widget: DashboardWidget, numeric: number | null): 'normal' | 'warn' | 'danger' {
  if (numeric === null || !Number.isFinite(numeric)) return 'normal'
  if (widget.dangerHigh != null && numeric >= widget.dangerHigh) return 'danger'
  if (widget.warnHigh != null && numeric >= widget.warnHigh) return 'warn'
  return 'normal'
}

function RadialGaugeBody({ widget, reading, english }: { widget: DashboardWidget; reading: Reading | null; english: boolean }) {
  const min = widget.min, max = widget.max > min ? widget.max : min + 100
  const val = reading?.numeric
  const ratio = val === null || val === undefined ? 0 : Math.max(0, Math.min(1, (val - min) / (max - min)))
  const tone = toneForValue(widget, val ?? null)
  const stroke = tone === 'danger' ? 'var(--error)' : tone === 'warn' ? 'var(--warn)' : ACCENT_HEX[widget.accent ?? 'blue']
  const radius = 58, cx = 80, cy = 76
  const startAngle = -210, sweep = 240
  const polar = (deg: number, r = radius) => {
    const rad = (deg * Math.PI) / 180
    return [cx + r * Math.cos(rad), cy + r * Math.sin(rad)] as const
  }
  const arcPath = (fromDeg: number, toDeg: number) => {
    const [x1, y1] = polar(fromDeg), [x2, y2] = polar(toDeg)
    const large = Math.abs(toDeg - fromDeg) > 180 ? 1 : 0
    return `M ${x1.toFixed(1)} ${y1.toFixed(1)} A ${radius} ${radius} 0 ${large} 1 ${x2.toFixed(1)} ${y2.toFixed(1)}`
  }
  const activeEnd = startAngle + sweep * ratio
  return (
    <div className="dash-gauge-wrap">
      <svg viewBox="0 0 160 116" className="dash-gauge-svg" role="img" aria-label={widget.title}>
        <path d={arcPath(startAngle, startAngle + sweep)} fill="none" stroke="var(--border-2)" strokeWidth="11" strokeLinecap="round" />
        {val !== null && val !== undefined && ratio > 0.002 && (
          <path d={arcPath(startAngle, activeEnd)} fill="none" stroke={stroke} strokeWidth="11" strokeLinecap="round" className="dash-gauge-arc" />
        )}
        <text x={cx} y={cy - 2} textAnchor="middle" className="dash-gauge-val">{reading?.display ?? '—'}</text>
        <text x={cx} y={cy + 16} textAnchor="middle" className="dash-gauge-unit">{reading?.unit || (reading?.enumLabel ?? (english ? 'Unit' : ''))}</text>
        <text x={24} y={108} textAnchor="middle" className="dash-gauge-bound">{min}</text>
        <text x={136} y={108} textAnchor="middle" className="dash-gauge-bound">{max}</text>
      </svg>
    </div>
  )
}

function LevelBody({ widget, reading }: { widget: DashboardWidget; reading: Reading | null }) {
  const min = widget.min, max = widget.max > min ? widget.max : min + 100
  const val = reading?.numeric
  const pct = val === null || val === undefined ? 0 : Math.max(0, Math.min(100, ((val - min) / (max - min)) * 100))
  const tone = toneForValue(widget, val ?? null)
  const fill = tone === 'danger' ? 'var(--error)' : tone === 'warn' ? 'var(--warn)' : ACCENT_HEX[widget.accent ?? 'blue']
  const vertical = widget.orientation !== 'horizontal'
  if (vertical) {
    return (
      <div className="dash-level-vertical">
        <div className="dash-tank">
          <div className="dash-tank-fill" style={{ height: pct + '%', background: fill }} />
          <span className="dash-tank-pct">{val === null || val === undefined ? '—' : Math.round(pct) + '%'}</span>
        </div>
        <div className="dash-level-readout">
          <div className="dash-kpi-number">{reading?.display ?? '—'}</div>
          {reading?.unit && <span className="dash-kpi-unit">{reading.unit}</span>}
          <div className="dash-level-bounds">{min} – {max}</div>
        </div>
      </div>
    )
  }
  return (
    <div className="dash-level-horizontal">
      <div className="dash-level-head">
        <strong className="dash-kpi-number">{reading?.display ?? '—'}{reading?.unit ? <small> {reading.unit}</small> : null}</strong>
        <span className="kv">{val === null || val === undefined ? '—' : Math.round(pct) + '%'}</span>
      </div>
      <div className="dash-bar-track"><div className="dash-bar-fill" style={{ width: pct + '%', background: fill }} /></div>
      <div className="dash-level-bounds"><span>{min}</span><span>{max}</span></div>
    </div>
  )
}

function SparklineBody({ widget, reading, history, english }: { widget: DashboardWidget; reading: Reading | null; history: number[]; english: boolean }) {
  const color = ACCENT_HEX[widget.accent ?? 'blue']
  const tone = toneForValue(widget, reading?.numeric ?? null)
  const stroke = tone === 'danger' ? 'var(--error)' : tone === 'warn' ? 'var(--warn)' : color
  let min = Infinity, max = -Infinity
  for (const v of history) { min = Math.min(min, v); max = Math.max(max, v) }
  const valid = history.length >= 2 && Number.isFinite(min) && Number.isFinite(max)
  const pad = min === max ? Math.max(1, Math.abs(min) * 0.1) : (max - min) * 0.12
  const lo = min - pad, hi = max + pad
  const W = 300, H = 96
  const pts = valid
    ? history.map((v, i) => `${((i / (history.length - 1)) * W).toFixed(1)},${(H - ((v - lo) / (hi - lo)) * (H - 12) - 6).toFixed(1)}`).join(' ')
    : ''
  const area = valid ? `0,${H} ${pts} ${W},${H}` : ''
  return (
    <div className="dash-spark-wrap">
      <div className="dash-spark-head">
        <span className="dash-kpi-number">{reading?.display ?? '—'}{reading?.unit ? <small className="dash-kpi-unit"> {reading.unit}</small> : null}</span>
        {valid && <span className="dash-spark-stats">Min <b>{min.toFixed(1)}</b> · Max <b>{max.toFixed(1)}</b></span>}
      </div>
      <div className="dash-spark-canvas">
        {valid ? (
          <svg viewBox={`0 0 ${W} ${H}`} preserveAspectRatio="none" className="dash-spark-svg">
            <polygon points={area} fill={stroke} fillOpacity="0.14" />
            <polyline points={pts} fill="none" stroke={stroke} strokeWidth="2.2" strokeLinejoin="round" strokeLinecap="round" />
          </svg>
        ) : (
          <div className="dash-spark-empty">{english ? 'Collecting live samples…' : '正在收集实时趋势样本…'}</div>
        )}
      </div>
    </div>
  )
}

function ControlBody({
  widget,
  reading,
  device,
  english,
  editing,
}: {
  widget: DashboardWidget
  reading: Reading | null
  device: DashboardDevice
  english: boolean
  editing: boolean
}) {
  const [busy, setBusy] = useState(false)
  const [feedback, setFeedback] = useState<{ ok: boolean; text: string } | null>(null)
  const [customVal, setCustomVal] = useState('')
  const [mode, setMode] = useState<'raw' | 'physical'>('raw')
  const presets = widget.controlPresets ?? []
  const preview = reading && dashboardWritePreview(reading.reg, customVal, mode)
  const allowPhysical = reading && reading.reg.factor !== 0 && !isHexType(reading.reg.dataType) && !isBinType(reading.reg.dataType)

  const sendValue = async (rawValue: string) => {
    if (editing || busy || !reading || !reading.writable || !widget.controlBound || !dashboardWritePreview(reading.reg, rawValue, 'raw')) return
    setBusy(true); setFeedback(null)
    try {
      const source = registerWriteSource(device, reading.group, reading.reg)
      const width = registerWidth(reading.reg.dataType)
      const method = width > 1 ? 'multiple' : 'single'
      const prepared = await writeRequest('/api/registers/' + reading.reg.id + '/write/prepare', { version: 1, source, value: rawValue.trim(), method })
      const executed = await writeRequest('/api/register-writes/' + prepared.id + '/execute', { version: 1 }, prepared.plan.timeoutMs * 3 + 15000)
      if (executed.state === 'acknowledged') {
        setFeedback({ ok: true, text: english ? `Written ${rawValue}` : `已写入 ${rawValue}` })
        setCustomVal('')
      } else {
        setFeedback({ ok: false, text: executed.message || (english ? 'Write not confirmed' : '写入未确认') })
      }
    } catch (e) {
      setFeedback({ ok: false, text: e instanceof Error ? e.message : String(e) })
    } finally {
      setBusy(false)
    }
  }

  return (
    <div className="dash-control-wrap">
      <div className="dash-control-current">
        <span className="kv">{english ? 'Current' : '当前值'}</span>
        <strong>{reading?.display ?? '—'}{reading?.unit ? ' ' + reading.unit : ''}</strong>
        {reading?.enumLabel && <span className="dash-enum-pill">{reading.enumLabel}</span>}
      </div>
      {!reading || !widget.controlBound ? (
        <span className="kv">{english ? 'Bind a holding register to control' : '请先绑定保持寄存器 (FC03)'}</span>
      ) : !reading.writable ? (
        <span className="kv">{english ? 'Read-only point (requires master FC03)' : '只读点位（仅主站保持寄存器可写）'}</span>
      ) : (
        <>
          <small className="kv">{reading.reg.alias} · {english ? 'Slave' : '从站'} {reading.group.slaveId} · FC03 · {reading.reg.startAddress}</small>
          <div className="dash-control-buttons">
            {presets.map((p, idx) => (
              <button
                key={idx}
                type="button"
                className={'btn btn-sm' + (p.tone === 'primary' ? ' primary' : p.tone === 'danger' ? ' danger' : '')}
                disabled={editing || busy || !dashboardWritePreview(reading.reg, p.value, 'raw')}
                title={(english ? 'Raw ' : '原始值 ') + p.value}
                onClick={() => void sendValue(p.value)}
              >
                {p.label}
              </button>
            ))}
            <div className="dash-control-inline">
              <select className="hist-input" disabled={busy || editing} aria-label={english ? 'Input mode' : '输入方式'} value={mode}
                onChange={e => { setMode(e.target.value === 'physical' ? 'physical' : 'raw'); setCustomVal(''); setFeedback(null) }}>
                <option value="raw">{english ? 'Raw' : '原始值'}</option>
                {allowPhysical && <option value="physical">{english ? 'Physical' : '物理值'}</option>}
              </select>
              <input
                className="hist-input"
                placeholder={english ? 'Value' : '输入值'}
                value={customVal}
                disabled={editing || busy}
                onChange={e => setCustomVal(e.target.value)}
                onKeyDown={e => { if (e.key === 'Enter' && preview) void sendValue(preview.raw) }}
              />
              <button type="button" className="btn btn-sm" disabled={editing || busy || !preview} onClick={() => preview && void sendValue(preview.raw)}>
                {english ? 'Send' : '发送'}
              </button>
            </div>
          </div>
          {customVal && <small className="kv">{preview ? (english ? 'Raw ' : '原始值 ') + preview.raw + (preview.physical == null ? '' : ' → ' + preview.physical + ' ' + (reading.reg.unit ?? '')) : (english ? 'Value cannot be encoded' : '此数值无法写入当前类型')}</small>}
          {feedback && <div className={'dash-control-msg ' + (feedback.ok ? 'ok' : 'err')}>{feedback.text}</div>}
        </>
      )}
    </div>
  )
}

export function DashboardView({
  device,
  groups,
  latest,
  groupErrors,
  now,
  threshold,
  english = false,
}: {
  device: DashboardDevice
  groups: DashboardGroup[]
  latest: Record<string, Sample>
  groupErrors: Record<number, string>
  now: number
  threshold: number
  english?: boolean
}) {
  const text = (zh: string, en: string) => english ? en : zh
  const { widgets, change: setWidgets, writable, editing, setEditing, status, message, retry, travel, canUndo, canRedo } = useDashboardLayout(device.id, english)
  const statusLabel = {
    loading: text('加载看板中…', 'Loading…'), saved: text('已保存', 'Saved'), saving: text('正在保存…', 'Saving…'),
    editing: text('待保存', 'Unsaved'), failed: text('同步失败', 'Sync failed'), readonly: text('只读', 'Read only'),
    conflict: text('服务器布局已更改，请先导出本地草稿', 'Layout changed elsewhere. Export your draft first.'),
  }[status]
  const [selectedId, setSelectedId] = useState<string | null>(null)
  const [paletteOpen, setPaletteOpen] = useState(false)
  const [fullscreen, setFullscreen] = useState(false)
  const [dragId, setDragId] = useState<string | null>(null)
  const [overId, setOverId] = useState<string | null>(null)
  const [pointQuery, setPointQuery] = useState('')
  const [importError, setImportError] = useState('')
  const importRef = useRef<HTMLInputElement>(null)
  const gridRef = useRef<HTMLDivElement>(null)
  const sparkHistory = useRef(new Map<string, { binding: string; key?: string; values: number[] }>())

  useEffect(() => {
    if (!fullscreen) return
    const onKey = (e: KeyboardEvent) => { if (e.key === 'Escape') setFullscreen(false) }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [fullscreen])

  const regLookup = useMemo(() => {
    const map = new Map<number, { reg: DashboardRegister; group: DashboardGroup }>()
    for (const g of groups) for (const r of g.registers) map.set(r.id, { reg: r, group: g })
    return map
  }, [groups])

  const readings = useMemo(() => {
    const map = new Map<string, Reading | null>()
    for (const w of widgets) {
      const entry = w.registerId ? regLookup.get(w.registerId) : undefined
      map.set(w.id, entry ? resolveReading(entry.reg, entry.group, device, latest, groupErrors, now, threshold, w.valueMode) : null)
    }
    return map
  }, [widgets, regLookup, device, latest, groupErrors, now, threshold])

  // Only append new device observations. A clock tick is not a new sample.
  useEffect(() => {
    for (const id of sparkHistory.current.keys()) if (!readings.has(id)) sparkHistory.current.delete(id)
    for (const w of widgets) {
      if (w.kind !== 'sparkline') continue
      const r = readings.get(w.id)
      if (!r) { sparkHistory.current.delete(w.id); continue }
      const binding = [r.reg.id, r.reg.startAddress, r.group.slaveId, r.reg.dataType, r.reg.factor, r.reg.offset, w.valueMode].join('/')
      let track = sparkHistory.current.get(w.id)
      if (track?.binding !== binding) {
        track = { binding, values: [] }
        sparkHistory.current.set(w.id, track)
      }
      if (!r.invalid && !r.stale && r.numeric !== null && Number.isFinite(r.numeric) && track.key !== r.sampleKey) {
        track.key = r.sampleKey
        track.values.push(r.numeric)
        if (track.values.length > 60) track.values.shift()
      }
    }
  }, [widgets, readings])

  const updateWidget = (id: string, patch: Partial<DashboardWidget>) => {
    setWidgets(prev => {
      const old = prev.find(w => w.id === id)
      if (!old || old.locked && patch.locked !== false || Object.entries(patch).every(([key, v]) => old[key as keyof DashboardWidget] === v)) return prev
      return prev.map(w => w.id === id ? { ...w, ...patch } : w)
    })
  }
  const addWidget = (kind: WidgetKind) => {
    const firstReg = groups.flatMap(g => g.registers)[0] ?? null
    const next = createDefaultWidget(kind, firstReg, english)
    setWidgets(prev => [...prev, next])
    setSelectedId(next.id)
    setEditing(true)
    setPaletteOpen(false)
  }
  const removeWidget = (id: string) => {
    setWidgets(prev => prev.filter(w => w.id !== id))
    if (selectedId === id) setSelectedId(null)
  }
  const duplicateWidget = (w: DashboardWidget) => {
    const copy: DashboardWidget = { ...w, id: createWidgetId(), title: w.title + (english ? ' (copy)' : ' (副本)') }
    setWidgets(prev => [...prev, copy])
    setSelectedId(copy.id)
  }
  const autoGenerate = () => {
    const generated = buildAutoDashboard(groups, device.mode, english)
    if (!generated.length) return
    if (widgets.length && !window.confirm(text('用新布局替换当前看板？可在编辑画布中撤销。', 'Replace current layout? You can undo this in Edit Layout.'))) return
    setWidgets(generated)
    setSelectedId(null)
    setEditing(false)
  }
  const exportJson = () => {
    const blob = new Blob([JSON.stringify({ version: 1, deviceName: device.name, updatedAt: new Date().toISOString(), widgets }, null, 2)], { type: 'application/json' })
    const url = URL.createObjectURL(blob)
    const a = document.createElement('a')
    a.href = url
    a.download = `probestation-dashboard-${device.id}.json`
    a.click()
    URL.revokeObjectURL(url)
  }
  const importJson = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0]
    e.target.value = ''
    if (!file) return
    setImportError('')
    try {
      const imported = parseDashboardImport(await file.text())
      setWidgets(imported.map(w => w.kind === 'control' ? { ...w, registerId: null, controlBound: false, controlPresets: [] } : w))
      setSelectedId(null)
    } catch {
      setImportError(text('无法解析看板 JSON 文件', 'Invalid dashboard JSON file'))
    }
  }

  const startResize = (e: React.PointerEvent, widget: DashboardWidget) => {
    e.preventDefault(); e.stopPropagation()
    const gridWidth = gridRef.current?.getBoundingClientRect().width || 960
    const colPx = Math.max(40, gridWidth / 12)
    const rowPx = 128
    const startX = e.clientX, startY = e.clientY
    const origCol = widget.colSpan, origRow = widget.rowSpan
    const onMove = (ev: PointerEvent) => {
      const nextCol = clampSpan(origCol + Math.round((ev.clientX - startX) / colPx), 2, 12)
      const nextRow = clampSpan(origRow + Math.round((ev.clientY - startY) / rowPx), 1, 4)
      updateWidget(widget.id, { colSpan: nextCol, rowSpan: nextRow })
    }
    const onUp = () => {
      window.removeEventListener('pointermove', onMove)
      window.removeEventListener('pointerup', onUp)
    }
    window.addEventListener('pointermove', onMove)
    window.addEventListener('pointerup', onUp)
  }

  const selectedWidget = widgets.find(w => !w.locked && w.id === selectedId) ?? null
  const allRegs = useMemo(() => groups.flatMap(g => g.registers.map(r => ({ reg: r, group: g }))), [groups])
  const filteredRegs = useMemo(() => {
    const q = pointQuery.trim().toLowerCase()
    if (!q) return allRegs
    return allRegs.filter(({ reg, group }) =>
      `${reg.alias ?? ''} ${group.name} ${reg.startAddress} 0x${reg.startAddress.toString(16)} #${reg.id}`.toLowerCase().includes(q)
    )
  }, [allRegs, pointQuery])

  return (
    <div className={'dash-root' + (fullscreen ? ' is-fullscreen' : '') + (editing ? ' is-editing' : '')}>
      <div className="dash-toolbar">
        <div className="dash-toolbar-left">
          <div className="seg">
            <button type="button" className={!editing ? 'selected' : ''} onClick={() => { setEditing(false); setPaletteOpen(false); setSelectedId(null) }}>
              {text('运行预览', 'Live View')}
            </button>
            <button type="button" className={editing ? 'selected' : ''} disabled={!writable} onClick={() => setEditing(true)}>
              {text('编辑画布', 'Edit Layout')}
            </button>
          </div>
          {editing && <>
            <button type="button" className="btn btn-sm" disabled={!canUndo} onClick={() => travel(true)}>{text('撤销', 'Undo')}</button>
            <button type="button" className="btn btn-sm" disabled={!canRedo} onClick={() => travel(false)}>{text('重做', 'Redo')}</button>
          </>}
          {editing && (
            <button type="button" className="btn primary" onClick={() => setPaletteOpen(v => !v)}>
              ＋ {text('添加组件', 'Add Widget')}
            </button>
          )}
          {groups.some(g => g.registers.length > 0) && (
            <button type="button" className="btn" disabled={!writable} onClick={autoGenerate} title={text('按当前设备点表快速生成一套初始可视化看板', 'Generate a starter dashboard from current points')}>
              ✦ {text('自动生成看板', 'Auto-Build')}
            </button>
          )}
        </div>
        <div className="dash-toolbar-right">
          <span className="kv" role="status" title={message}>{statusLabel}</span>
          {['failed','conflict','readonly','editing'].includes(status) && <button type="button" className="btn btn-sm" onClick={retry}>
            {status === 'editing' ? text('立即保存', 'Save now') : status === 'conflict' ? text('重新加载', 'Reload') : status === 'readonly' ? text('刷新权限', 'Refresh access') : text('重试', 'Retry')}
          </button>}
          <input ref={importRef} type="file" accept=".json" hidden onChange={e => void importJson(e)} />
          <button type="button" className="btn btn-sm" disabled={!writable} onClick={() => importRef.current?.click()}>{text('导入布局', 'Import')}</button>
          <button type="button" className="btn btn-sm" disabled={!widgets.length} onClick={exportJson}>{text('导出布局', 'Export')}</button>
          {editing && widgets.length > 0 && (
            <button type="button" className="btn btn-sm danger" onClick={() => { if (window.confirm(text('清空当前看板的所有组件？', 'Clear all widgets on this dashboard?'))) { setWidgets([]); setSelectedId(null) } }}>
              {text('清空', 'Clear')}
            </button>
          )}
          <button type="button" className="btn btn-sm" onClick={() => setFullscreen(v => !v)}>
            {fullscreen ? text('退出全屏', 'Exit Fullscreen') : text('全屏大屏', 'Fullscreen')}
          </button>
        </div>
      </div>

      {importError && <div className="write-msg error" role="alert">{importError}</div>}

      {editing && paletteOpen && (
        <div className="dash-palette">
          <div className="dash-palette-head">
            <strong>{text('选择要添加的小组件', 'Choose a widget to add')}</strong>
            <button type="button" className="modal-close" onClick={() => setPaletteOpen(false)}>×</button>
          </div>
          <div className="dash-palette-grid">
            {WIDGET_PALETTE.map(item => (
              <button key={item.kind} type="button" className="dash-palette-card" onClick={() => addWidget(item.kind)}>
                <span className="dash-palette-icon" aria-hidden="true">{item.icon}</span>
                <div>
                  <strong>{english ? item.en : item.zh}</strong>
                  <small>{english ? item.descEn : item.descZh}</small>
                </div>
              </button>
            ))}
          </div>
        </div>
      )}

      <div className={'dash-workspace' + (editing && selectedWidget ? ' has-inspector' : '')}>
        <div className="dash-canvas-area">
          {!writable && !widgets.length ? <div className="dash-empty">{statusLabel} {message}</div> : widgets.length === 0 ? (
            <div className="dash-empty">
              <div className="dash-empty-icon" aria-hidden="true">⊞</div>
              <h3>{text('打造你的专属设备可视化看板', 'Build your custom device dashboard')}</h3>
              <p>{text('自由拖拽仪表盘、指标卡、液位柱、状态灯、实时趋势图和控制开关，并直接绑定后台 Modbus 点位。', 'Drag and resize gauges, KPI cards, level bars, status lamps, sparklines and safe write controls bound to live Modbus points.')}</p>
              <div className="dash-empty-actions">
                {groups.some(g => g.registers.length > 0) && (
                  <button type="button" className="btn primary" disabled={!writable} onClick={autoGenerate}>✦ {text('一键自动生成初始看板', 'Auto-generate starter dashboard')}</button>
                )}
                <button type="button" className="btn" onClick={() => { setEditing(true); setPaletteOpen(true) }}>＋ {text('手动添加第一个组件', 'Add first widget')}</button>
              </div>
            </div>
          ) : (
            <div ref={gridRef} className="dash-grid">
              {widgets.map(widget => {
                const reading = readings.get(widget.id) ?? null
                const tone = toneForValue(widget, reading?.numeric ?? null)
                const movable = editing && !widget.locked
                const isSelected = movable && selectedId === widget.id
                const statusMatch = widget.kind === 'status' ? evaluateStatusRule(reading?.numeric ?? null, widget.statusRules) : null
                return (
                  <article
                    key={widget.id}
                    draggable={movable}
                    onDragStart={() => { if (movable) setDragId(widget.id) }}
                    onDragOver={e => { if (movable && dragId && dragId !== widget.id) { e.preventDefault(); setOverId(widget.id) } }}
                    onDragLeave={() => { if (overId === widget.id) setOverId(null) }}
                    onDrop={e => {
                      e.preventDefault()
                      if (movable && dragId && dragId !== widget.id) setWidgets(prev => reorderWidgets(prev, dragId, widget.id))
                      setDragId(null); setOverId(null)
                    }}
                    onDragEnd={() => { setDragId(null); setOverId(null) }}
                    onClick={() => { if (movable) setSelectedId(widget.id) }}
                    className={
                      'dash-card'
                      + (isSelected ? ' is-selected' : '')
                      + (dragId === widget.id ? ' is-dragging' : '')
                      + (overId === widget.id ? ' is-drop-target' : '')
                      + (tone !== 'normal' ? ' tone-' + tone : '')
                      + (reading?.stale ? ' is-stale' : '')
                    }
                    style={{ gridColumn: `span ${widget.colSpan}`, gridRow: `span ${widget.rowSpan}` }}
                  >
                    <header className="dash-card-head">
                      <div className="dash-card-title-group">
                        {movable && <span className="dash-drag-grip" title={text('拖动调整位置', 'Drag to reorder')} aria-hidden="true">⠿</span>}
                        <span className="dash-card-title" title={widget.title}>{widget.title || text('未命名组件', 'Untitled')}</span>
                      </div>
                      <div className="dash-card-meta">
                        {!editing && reading && (
                          <span className={'dash-fresh-dot' + (reading.invalid ? ' err' : reading.stale ? ' stale' : ' ok')} title={reading.invalid ? text('无有效数据', 'No valid sample') : reading.stale ? text('数据过期', 'Stale') : text('实时正常', 'Live')} />
                        )}
                        {editing && (
                          <div className="dash-card-actions" onClick={e => e.stopPropagation()}>
                            <button type="button" className="dash-icon-btn" title={widget.locked ? text('解锁', 'Unlock') : text('锁定组件', 'Lock widget')} onClick={() => updateWidget(widget.id, { locked: !widget.locked })}>{widget.locked ? '🔒' : '🔓'}</button>
                            <button type="button" className="dash-icon-btn" title={text('复制', 'Duplicate')} onClick={() => duplicateWidget(widget)}>⧉</button>
                            <button type="button" className="dash-icon-btn danger" disabled={!!widget.locked} title={text('删除', 'Delete')} onClick={() => removeWidget(widget.id)}>×</button>
                          </div>
                        )}
                      </div>
                    </header>

                    <div className="dash-card-body">
                      {widget.kind === 'metric' && (
                        <div className="dash-metric-wrap">
                          <div className="dash-metric-main">
                            <span className="dash-kpi-number">{reading?.display ?? '—'}</span>
                            {reading?.unit && <span className="dash-kpi-unit">{reading.unit}</span>}
                          </div>
                          <div className="dash-metric-sub">
                            {reading?.enumLabel && <span className="dash-enum-pill">{reading.enumLabel}</span>}
                            {reading && <span className="kv">FC{reading.group.functionCode} · {reading.reg.startAddress}</span>}
                            {!reading && <span className="kv">{text('未绑定点位', 'Not bound')}</span>}
                          </div>
                        </div>
                      )}

                      {widget.kind === 'gauge' && <RadialGaugeBody widget={widget} reading={reading} english={english} />}

                      {widget.kind === 'level' && <LevelBody widget={widget} reading={reading} />}

                      {widget.kind === 'status' && (
                        <div className="dash-status-wrap">
                          <span className={'dash-lamp ' + (statusMatch?.color ?? (reading && !reading.invalid ? 'accent' : 'neutral'))} />
                          <div className="dash-status-copy">
                            <strong>{reading?.enumLabel ?? statusMatch?.label ?? (reading?.display ?? '—')}</strong>
                            <small>{reading ? `${text('值', 'Val')}: ${reading.display}${reading.unit ? ' ' + reading.unit : ''}` : text('未绑定点位', 'Not bound')}</small>
                          </div>
                        </div>
                      )}

                      {widget.kind === 'sparkline' && (
                        <SparklineBody widget={widget} reading={reading} history={sparkHistory.current.get(widget.id)?.values ?? []} english={english} />
                      )}

                      {widget.kind === 'control' && (
                        <ControlBody key={[widget.registerId, reading?.group.slaveId, reading?.reg.startAddress, reading?.reg.dataType, reading?.reg.factor, reading?.reg.offset].join(':')} widget={widget} reading={reading} device={device} english={english} editing={editing || !writable} />
                      )}
                    </div>

                    {movable && (
                      <div
                        className="dash-resize-handle"
                        title={text('拖动调整大小', 'Drag to resize')}
                        onPointerDown={e => startResize(e, widget)}
                        onClick={e => e.stopPropagation()}
                      />
                    )}
                  </article>
                )
              })}
            </div>
          )}
        </div>

        {editing && selectedWidget && (
          <aside className="dash-inspector" aria-label={text('组件属性设置', 'Widget inspector')}>
            <div className="dash-inspector-head">
              <strong>{text('组件配置', 'Widget Settings')}</strong>
              <button type="button" className="modal-close" onClick={() => setSelectedId(null)}>×</button>
            </div>
            <div className="dash-inspector-body">
              <label className="dash-field">
                <span>{text('组件标题', 'Title')}</span>
                <input className="hist-input" value={selectedWidget.title} onChange={e => updateWidget(selectedWidget.id, { title: e.target.value })} />
              </label>

              <div className="dash-field">
                <span>{text('绑定 Modbus 点位', 'Bound Modbus Point')}</span>
                <input className="hist-input" placeholder={text('筛选点位名或地址…', 'Filter points…')} value={pointQuery} onChange={e => setPointQuery(e.target.value)} />
                <select
                  className="hist-input"
                  value={selectedWidget.registerId ?? ''}
                  onChange={e => {
                    const id = e.target.value ? Number(e.target.value) : null
                    const found = id ? regLookup.get(id) : undefined
                    updateWidget(selectedWidget.id, {
                      registerId: id,
                      ...(selectedWidget.kind === 'status' ? { statusRules: [] } : {}),
                      ...(selectedWidget.kind === 'control' ? {
                        controlBound: !!found, controlPresets: Object.entries(parseEnum(found?.reg.enumJson) ?? {}).map(([value, label]) => ({ value, label })),
                        title: found?.reg.alias || (id ? '#' + id : text('未绑定组件', 'Unbound widget')),
                      } : {}),
                      ...(found && (!selectedWidget.title || selectedWidget.title === text('未绑定组件', 'Unbound widget')) ? { title: found.reg.alias || `#${found.reg.id} (${found.reg.startAddress})` } : {}),
                    })
                  }}
                >
                  <option value="">{text('— 未绑定 —', '— Unbound —')}</option>
                  {filteredRegs.filter(({ group }) => selectedWidget.kind !== 'control' || device.mode === 'master' && group.functionCode === 3).map(({ reg, group }) => (
                    <option key={reg.id} value={reg.id}>
                      {reg.alias || `#${reg.id}`} · {group.name} (FC{group.functionCode} · {reg.startAddress} · {reg.dataType})
                    </option>
                  ))}
                </select>
              </div>

              <div className="dash-field-row">
                <label className="dash-field">
                  <span>{text('宽度（12 栅格）', 'Width (12 cols)')}</span>
                  <select className="hist-input" value={selectedWidget.colSpan} onChange={e => updateWidget(selectedWidget.id, { colSpan: Number(e.target.value) })}>
                    {[2, 3, 4, 6, 8, 12].map(n => <option key={n} value={n}>{n} / 12</option>)}
                  </select>
                </label>
                <label className="dash-field">
                  <span>{text('高度（行）', 'Height (rows)')}</span>
                  <select className="hist-input" value={selectedWidget.rowSpan} onChange={e => updateWidget(selectedWidget.id, { rowSpan: Number(e.target.value) })}>
                    {[1, 2, 3, 4].map(n => <option key={n} value={n}>{n} {text('行', 'row(s)')}</option>)}
                  </select>
                </label>
              </div>

              <div className="dash-field-row">
                <label className="dash-field">
                  <span>{text('数值模式', 'Value Mode')}</span>
                  <select className="hist-input" value={selectedWidget.valueMode} onChange={e => updateWidget(selectedWidget.id, { valueMode: e.target.value as 'physical' | 'raw' })}>
                    <option value="physical">{text('物理值', 'Physical')}</option>
                    <option value="raw">{text('原始值', 'Raw')}</option>
                  </select>
                </label>
                <label className="dash-field">
                  <span>{text('主题色', 'Accent')}</span>
                  <select className="hist-input" value={selectedWidget.accent ?? 'blue'} onChange={e => updateWidget(selectedWidget.id, { accent: e.target.value as DashboardWidget['accent'] })}>
                    <option value="blue">{text('仪表蓝', 'Blue')}</option>
                    <option value="emerald">{text('翡翠绿', 'Emerald')}</option>
                    <option value="amber">{text('琥珀黄', 'Amber')}</option>
                    <option value="rose">{text('警示红', 'Rose')}</option>
                    <option value="violet">{text('紫罗兰', 'Violet')}</option>
                  </select>
                </label>
              </div>

              {(selectedWidget.kind === 'gauge' || selectedWidget.kind === 'level') && (
                <div className="dash-field-row">
                  <label className="dash-field">
                    <span>{text('量程下限 Min', 'Min')}</span>
                    <input className="hist-input" type="number" step="any" value={selectedWidget.min} onChange={e => updateWidget(selectedWidget.id, { min: Number(e.target.value) || 0 })} />
                  </label>
                  <label className="dash-field">
                    <span>{text('量程上限 Max', 'Max')}</span>
                    <input className="hist-input" type="number" step="any" value={selectedWidget.max} onChange={e => updateWidget(selectedWidget.id, { max: Number(e.target.value) || 100 })} />
                  </label>
                </div>
              )}

              {selectedWidget.kind === 'level' && (
                <label className="dash-field">
                  <span>{text('方向', 'Orientation')}</span>
                  <select className="hist-input" value={selectedWidget.orientation ?? 'vertical'} onChange={e => updateWidget(selectedWidget.id, { orientation: e.target.value as 'vertical' | 'horizontal' })}>
                    <option value="vertical">{text('垂直液位柱', 'Vertical Tank')}</option>
                    <option value="horizontal">{text('水平进度条', 'Horizontal Bar')}</option>
                  </select>
                </label>
              )}

              {['metric', 'gauge', 'level', 'sparkline'].includes(selectedWidget.kind) && (
                <div className="dash-field-row">
                  <label className="dash-field">
                    <span>{text('警告阈值 (≥)', 'Warn (≥)')}</span>
                    <input className="hist-input" type="number" step="any" placeholder={text('可选', 'Optional')} value={selectedWidget.warnHigh ?? ''} onChange={e => updateWidget(selectedWidget.id, { warnHigh: e.target.value === '' ? null : Number(e.target.value) })} />
                  </label>
                  <label className="dash-field">
                    <span>{text('危险阈值 (≥)', 'Danger (≥)')}</span>
                    <input className="hist-input" type="number" step="any" placeholder={text('可选', 'Optional')} value={selectedWidget.dangerHigh ?? ''} onChange={e => updateWidget(selectedWidget.id, { dangerHigh: e.target.value === '' ? null : Number(e.target.value) })} />
                  </label>
                </div>
              )}

              {selectedWidget.kind === 'control' && (
                <div className="dash-field">
                  <span>{text('快捷写值按钮（原始值）', 'Quick write buttons (raw)')}</span>
                  {(selectedWidget.controlPresets ?? []).map((preset, idx) => (
                    <div key={idx} className="dash-preset-edit">
                      <input className="hist-input" value={preset.label} placeholder={text('按钮文字', 'Label')} onChange={e => {
                        const next = [...(selectedWidget.controlPresets ?? [])]
                        next[idx] = { ...preset, label: e.target.value }
                        updateWidget(selectedWidget.id, { controlPresets: next })
                      }} />
                      <input className="hist-input" value={preset.value} placeholder={text('写入值', 'Value')} onChange={e => {
                        const next = [...(selectedWidget.controlPresets ?? [])]
                        next[idx] = { ...preset, value: e.target.value }
                        updateWidget(selectedWidget.id, { controlPresets: next })
                      }} />
                      <button type="button" className="dash-icon-btn danger" onClick={() => {
                        const next = (selectedWidget.controlPresets ?? []).filter((_, i) => i !== idx)
                        updateWidget(selectedWidget.id, { controlPresets: next })
                      }}>×</button>
                    </div>
                  ))}
                  <button type="button" className="btn btn-sm" onClick={() => updateWidget(selectedWidget.id, { controlPresets: [...(selectedWidget.controlPresets ?? []), { label: text('预设', 'Preset'), value: '', tone: 'default' }] })}>
                    ＋ {text('添加按钮', 'Add Button')}
                  </button>
                </div>
              )}

              <div className="dash-inspector-footer">
                <button type="button" className="btn danger" onClick={() => removeWidget(selectedWidget.id)}>{text('删除此组件', 'Delete Widget')}</button>
              </div>
            </div>
          </aside>
        )}
      </div>
    </div>
  )
}
export default DashboardView
