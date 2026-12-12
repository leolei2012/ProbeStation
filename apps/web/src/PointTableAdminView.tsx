import React, { useEffect, useId, useMemo, useRef, useState } from 'react'
import { parseEnum, registerWidth } from '../../../packages/core/src/codec'
import { captureActivation } from '../../../packages/core/src/activation-settings'
import { captureDeviceEditBaseline } from '../../../packages/core/src/device-settings-edit'
import { captureGroupEditGraph, type GroupEditGraph, type GroupEditSnapshot } from '../../../packages/core/src/group-settings-edit'
import { capturePointEditBaseline, type PointEditBaseline } from '../../../packages/core/src/point-settings-edit'
import {
  formatAddressSpan,
  nextFreeAddress,
  planPointDelete,
  planPointInsert,
  type PointDeleteMode,
  type PointInsertMode,
} from '../../../packages/core/src/point-table-mutation'
import { validSlaveId } from '../../../packages/core/src/sample-source'
import { AlarmPanel } from './AlarmPanel'
import { AliasCell } from './AliasCell'
import { DeferredGroupModal as GroupModal, DeferredPointSettingsEditor as PointSettingsEditor } from './DeferredConfigModal'
import { PointBookImportResult, type PointBookResult } from './PointBookImportResult'
import { saveActivation } from './activation-settings-save'
import { CONFIG_WRITE_NOT_STARTED, configurationWriteBlocked } from './configuration-write-outcome'
import type { DraftRegistration } from './draft-navigation'
import { fullGroupForEditing } from './group-settings-save'
import { liveSnapshotComparisonKey } from './live-snapshot-comparison'
import type { Sample } from './observation'
import { showOperationNotice } from './OperationNotifications'
import { saveGuardedPointSettings } from './point-settings-save'
import { capturePointBookOpening, pointBookOpeningMatches, pointBookReplacementPrompt } from './pointbook-confirmation'
import { InvalidPointBookReportError, pointBookReportKind, uploadPointBook as sendPointBook, type PointBookReport } from './pointbook-result'
import './point-table-admin.css'

const TYPE_GROUPS = [
  { key: 'grp16BE', types: ['int16', 'uint16', 'float16', 'hex16', 'bin16'] },
  { key: 'grp16LE', types: ['int16-LE', 'uint16-LE', 'float16-LE', 'hex16-LE', 'bin16-LE'] },
  { key: 'grp32BE', types: ['int32', 'uint32', 'float32', 'hex32', 'bin32'] },
  { key: 'grp32LE', types: ['int32-LE', 'uint32-LE', 'float32-LE', 'hex32-LE', 'bin32-LE'] },
  { key: 'grp64BE', types: ['int64', 'uint64', 'float64', 'hex64', 'bin64'] },
  { key: 'grp64LE', types: ['int64-LE', 'uint64-LE', 'float64-LE', 'hex64-LE', 'bin64-LE'] },
]

export interface AdminDevice {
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
  pollIntervalMs: number
  timeoutMs: number
  dataRetainSeconds: number | null
  connected: boolean
}

export interface AdminRegister {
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
}

export interface AdminGroup {
  id: number
  name: string
  slaveId: number
  functionCode: number
  startAddress: number
  quantity: number
  isActive: number
  registers: AdminRegister[]
}

async function reqJson(url: string, init?: RequestInit) {
  const res = await fetch(url, init)
  const text = await res.text()
  let body: any = null
  try { body = text ? JSON.parse(text) : null } catch { body = null }
  if (!res.ok) {
    const err = new Error(body?.error || body?.message || `HTTP ${res.status}`) as Error & { statusCode?: number; code?: string; outcome?: string }
    err.statusCode = res.status
    if (body?.code) err.code = body.code
    if (body?.outcome) err.outcome = body.outcome
    throw err
  }
  return body
}

const api = {
  get: (url: string, signal?: AbortSignal) => reqJson(url, { signal }),
  post: (url: string, body: unknown) => reqJson(url, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) }),
  put: (url: string, body: unknown, signal?: AbortSignal) => reqJson(url, { method: 'PUT', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body), signal }),
  del: (url: string) => reqJson(url, { method: 'DELETE' }),
}

function buildLocalGraph(device: AdminDevice, group: AdminGroup): GroupEditGraph {
  return captureGroupEditGraph({
    device: captureDeviceEditBaseline(device),
    group: {
      id: group.id,
      objectId: device.id,
      name: group.name,
      slaveId: group.slaveId,
      functionCode: group.functionCode,
      startAddress: group.startAddress,
      quantity: group.quantity,
      mode: 'read',
      isActive: group.isActive,
    },
    registers: group.registers.map(r => ({
      id: r.id,
      objectId: r.objectId ?? device.id,
      groupId: r.groupId ?? group.id,
      alias: r.alias ?? null,
      functionCode: r.functionCode ?? group.functionCode,
      startAddress: r.startAddress,
      quantity: 1,
      dataType: r.dataType,
      unit: r.unit ?? null,
      factor: r.factor ?? 1,
      offset: r.offset ?? 0,
      enumJson: r.enumJson ?? null,
      decimalPlaces: r.decimalPlaces ?? null,
    })),
    rules: [],
  })
}

function semanticSummary(r: AdminRegister, english: boolean): string {
  const parts: string[] = []
  const factor = r.factor ?? 1
  const offset = r.offset ?? 0
  if (factor !== 1 || offset !== 0) {
    parts.push(`×${factor}${offset ? (offset > 0 ? `+${offset}` : String(offset)) : ''}`)
  }
  if (r.unit) parts.push(r.unit)
  const parsedEnum = parseEnum(r.enumJson)
  if (parsedEnum) {
    const count = Object.keys(parsedEnum).length
    if (count > 0) parts.push(english ? `Enum (${count})` : `枚举 (${count}项)`)
  }
  if (r.decimalPlaces != null) parts.push(english ? `${r.decimalPlaces}dp` : `${r.decimalPlaces}位小数`)
  return parts.length ? parts.join(' · ') : '—'
}

interface InsertDialogState {
  group: AdminGroup
  initialAddress: number
  initialMode: PointInsertMode
  title: string
}

interface DeleteDialogState {
  group: AdminGroup
  point: AdminRegister
}

function PointInsertModal({
  device,
  dialog,
  t,
  english,
  onClose,
  onSaved,
}: {
  device: AdminDevice
  dialog: InsertDialogState
  t: (key: string) => string
  english: boolean
  onClose: () => void
  onSaved: (message: string) => void
}) {
  const titleId = useId()
  const txt = (zh: string, en: string) => (english ? en : zh)
  const [mode, setMode] = useState<PointInsertMode>(dialog.initialMode)
  const [alias, setAlias] = useState('')
  const [startAddress, setStartAddress] = useState(String(dialog.initialAddress))
  const [dataType, setDataType] = useState('int16')
  const [unit, setUnit] = useState('')
  const [factor, setFactor] = useState('1')
  const [offset, setOffset] = useState('0')
  const [decimalPlaces, setDecimalPlaces] = useState('')
  const [snapshot, setSnapshot] = useState<GroupEditSnapshot | null>(null)
  const [loadingSnap, setLoadingSnap] = useState(true)
  const [snapError, setSnapError] = useState('')
  const [attempt, setAttempt] = useState(0)
  const [busy, setBusy] = useState(false)
  const [submitError, setSubmitError] = useState('')

  const fallbackGraph = useMemo(() => {
    try { return buildLocalGraph(device, dialog.group) } catch { return null }
  }, [device, dialog.group])

  useEffect(() => {
    const controller = new AbortController()
    let alive = true
    setLoadingSnap(true)
    setSnapError('')
    void api.get(`/api/groups/${dialog.group.id}/settings`, controller.signal).then(
      data => { if (alive) setSnapshot(data as GroupEditSnapshot) },
      err => { if (alive && !controller.signal.aborted) setSnapError(err instanceof Error ? err.message : String(err)) },
    ).finally(() => { if (alive) setLoadingSnap(false) })
    return () => { alive = false; controller.abort() }
  }, [dialog.group.id, attempt])

  const graph = snapshot ?? fallbackGraph
  const parsedAddr = startAddress.trim() === '' ? NaN : Number(startAddress)
  const parsedFactor = factor.trim() === '' ? 1 : Number(factor)
  const parsedOffset = offset.trim() === '' ? 0 : Number(offset)
  const parsedDecimals = decimalPlaces === '' ? null : Number(decimalPlaces)

  const preview = useMemo(() => {
    if (!graph) return { plan: null, error: txt('无法读取分组点位信息。', 'Cannot inspect group registers.') }
    try {
      const plan = planPointInsert(graph, {
        mode,
        startAddress: parsedAddr,
        dataType,
        alias: alias.trim() || null,
        unit: unit.trim() || null,
        factor: parsedFactor,
        offset: parsedOffset,
        decimalPlaces: parsedDecimals,
        expandGroup: true,
      })
      return { plan, error: '' }
    } catch (err) {
      return { plan: null, error: err instanceof Error ? err.message : String(err) }
    }
  }, [graph, mode, parsedAddr, dataType, alias, unit, parsedFactor, parsedOffset, parsedDecimals])

  const submit = async (e: React.FormEvent) => {
    e.preventDefault()
    if (busy || !preview.plan) return
    if (!snapshot) {
      setSubmitError(snapError || txt('正在等待分组版本快照，请稍候或点击重试。', 'Waiting for group revision snapshot.'))
      return
    }
    setBusy(true)
    setSubmitError('')
    try {
      const res = await api.post(`/api/groups/${dialog.group.id}/points/insert`, {
        expectedRevision: snapshot.revision,
        point: {
          mode,
          startAddress: parsedAddr,
          dataType,
          alias: alias.trim() || null,
          unit: unit.trim() || null,
          factor: parsedFactor,
          offset: parsedOffset,
          decimalPlaces: parsedDecimals,
          expandGroup: true,
        },
      })
      const shiftedCount = Array.isArray(res?.shifted) ? res.shifted.length : 0
      const summary = shiftedCount > 0
        ? txt(`已插入点位，并顺延 ${shiftedCount} 个后续点位`, `Point inserted; shifted ${shiftedCount} subsequent point(s)`)
        : txt('已添加点位', 'Point added')
      const warnings = Array.isArray(res?.warnings) ? res.warnings : []
      onSaved([summary, ...warnings].join(' · '))
    } catch (err) {
      const blocked = configurationWriteBlocked(err, true, english)
      setSubmitError(blocked ? blocked.message : err instanceof Error ? err.message : t('operationFailed'))
    } finally {
      setBusy(false)
    }
  }

  return (
    <div className="modal-mask" onClick={e => { if (e.target === e.currentTarget && !busy) onClose() }}>
      <form
        className="modal pta-modal"
        role="dialog"
        aria-modal="true"
        aria-labelledby={titleId}
        onSubmit={e => void submit(e)}
        onKeyDown={e => { if (e.key === 'Escape' && !busy) { e.preventDefault(); onClose() } }}
      >
        <div className="modal-head">
          <h3 id={titleId}>{dialog.title}</h3>
          <button type="button" className="modal-close" aria-label={t('cancel')} disabled={busy} onClick={onClose}>×</button>
        </div>
        <p className="pta-modal-subtitle">
          {dialog.group.name} · FC0{dialog.group.functionCode} · {txt('当前范围', 'Range')} {dialog.group.startAddress}~{dialog.group.startAddress + Math.max(1, dialog.group.quantity) - 1} ({dialog.group.quantity}{txt('字', ' words')})
        </p>

        <div className="pta-mode-grid" role="radiogroup" aria-label={txt('插入模式', 'Insert mode')}>
          <button
            type="button"
            role="radio"
            aria-checked={mode === 'shift'}
            className={'pta-mode-card' + (mode === 'shift' ? ' is-selected' : '')}
            onClick={() => { setMode('shift'); setSubmitError('') }}
          >
            <strong>{txt('顺延后续地址', 'Shift subsequent addresses')}</strong>
            <span>{txt('像插表行：地址 ≥ 目标位置的点位自动后移 +字宽，分组范围自动扩展', 'Shifts points at or after target address by +width and expands group range')}</span>
          </button>
          <button
            type="button"
            role="radio"
            aria-checked={mode === 'fixed'}
            className={'pta-mode-card' + (mode === 'fixed' ? ' is-selected' : '')}
            onClick={() => { setMode('fixed'); setSubmitError('') }}
          >
            <strong>{txt('仅插当前地址', 'Fixed address only')}</strong>
            <span>{txt('补录空隙或末尾追加：不改变其他点位地址，超出分组范围时自动扩组', 'Keeps all other addresses unchanged; expands group range if needed')}</span>
          </button>
        </div>

        <fieldset disabled={busy} style={{ border: 0, margin: 0, padding: 0 }}>
          <div className="pta-form-grid">
            <label className="pta-span-2">
              {txt('点位名称 / 别名', 'Point name / alias')}
              <input value={alias} autoFocus placeholder={txt('例如：母线电压、输出频率（可留空）', 'e.g. Bus Voltage (optional)')} onChange={e => setAlias(e.target.value)} />
            </label>
            <label>
              {txt('起始地址', 'Start address')}
              <input type="number" min={0} max={65535} step={1} required value={startAddress} onChange={e => { setStartAddress(e.target.value); setSubmitError('') }} />
            </label>
            <label>
              {txt('数据类型', 'Data type')}
              <select value={dataType} onChange={e => { setDataType(e.target.value); setSubmitError('') }}>
                {TYPE_GROUPS.map(grp => (
                  <optgroup key={grp.key} label={t(grp.key)}>
                    {grp.types.map(type => (
                      <option key={type} value={type}>{type} ({registerWidth(type)}{txt('字', 'w')})</option>
                    ))}
                  </optgroup>
                ))}
              </select>
            </label>
          </div>

          <details className="pta-advanced-fold">
            <summary>{txt('单位、换算系数与小数位（可选）', 'Unit, scaling & decimals (optional)')}</summary>
            <div className="pta-form-grid-3">
              <label>{t('pointUnit')}<input value={unit} maxLength={64} placeholder="℃ / V / Hz" onChange={e => setUnit(e.target.value)} /></label>
              <label>{t('pointFactor')}<input type="number" step="any" value={factor} onChange={e => setFactor(e.target.value)} /></label>
              <label>{t('pointOffset')}<input type="number" step="any" value={offset} onChange={e => setOffset(e.target.value)} /></label>
            </div>
            <label style={{ marginTop: 8 }}>
              {t('pointDecimals')}
              <select value={decimalPlaces} onChange={e => setDecimalPlaces(e.target.value)}>
                <option value="">{t('pointDecimalsAuto')}</option>
                {Array.from({ length: 9 }, (_, i) => <option key={i} value={i}>{i}</option>)}
              </select>
            </label>
          </details>
        </fieldset>

        {preview.error ? (
          <div className="pta-error-box" role="alert">
            <span>{preview.error}</span>
            {mode === 'fixed' && preview.error.includes('重叠') && (
              <button type="button" className="btn btn-sm" onClick={() => setMode('shift')}>
                {txt('切换为「顺延后续地址」模式', 'Switch to Shift mode')}
              </button>
            )}
          </div>
        ) : preview.plan && (
          <div className="pta-preview" aria-label={txt('变更预览', 'Change preview')}>
            <div className="pta-preview-title">{txt('变更预览', 'Change preview')}</div>
            <div className="pta-preview-chip">
              ＋ {preview.plan.newPoint.alias || txt('未命名点位', 'Unnamed')} · {txt('地址', 'Addr')} {formatAddressSpan(preview.plan.newPoint.startAddress, preview.plan.newPoint.dataType)} ({preview.plan.newPoint.dataType})
            </div>
            {preview.plan.shifts.length > 0 ? (
              <>
                <div className="pta-range-change">
                  {txt(`将顺延 ${preview.plan.shifts.length} 个后续点位（告警规则会随点位保留）：`, `Will shift ${preview.plan.shifts.length} subsequent point(s) (alarm rules stay attached):`)}
                </div>
                <ul className="pta-shift-list">
                  {preview.plan.shifts.map(item => (
                    <li key={item.id}>
                      <span className="pta-shift-name">{item.alias || `#${item.id}`}</span>
                      <span className="pta-shift-arrow">
                        {formatAddressSpan(item.fromAddress, item.dataType)} → {formatAddressSpan(item.toAddress, item.dataType)}
                      </span>
                    </li>
                  ))}
                </ul>
              </>
            ) : (
              <div className="pta-range-change">{txt('不会改动其他点位地址。', 'No other point addresses will change.')}</div>
            )}
            {preview.plan.groupChanged && (
              <div className="pta-range-change">
                {txt('分组读取范围自动扩展：', 'Group poll range auto-expands: ')}
                <b>{preview.plan.groupBefore.startAddress}~{preview.plan.groupBefore.startAddress + preview.plan.groupBefore.quantity - 1} ({preview.plan.groupBefore.quantity}{txt('字', 'w')})</b>
                {' → '}
                <b>{preview.plan.groupAfter.startAddress}~{preview.plan.groupAfter.startAddress + preview.plan.groupAfter.quantity - 1} ({preview.plan.groupAfter.quantity}{txt('字', 'w')})</b>
              </div>
            )}
          </div>
        )}

        {snapError && (
          <div className="pta-error-box" role="alert">
            <span>{txt('读取分组版本失败：', 'Failed to read group revision: ')}{snapError}</span>
            <button type="button" className="btn btn-sm" onClick={() => setAttempt(v => v + 1)}>{txt('重试读取', 'Retry')}</button>
          </div>
        )}
        {submitError && <div className="write-msg error" role="alert">{submitError}</div>}

        <div className="modal-actions">
          <button type="button" className="btn" disabled={busy} onClick={onClose}>{t('cancel')}</button>
          <button type="submit" className="btn primary" disabled={busy || loadingSnap || !snapshot || !preview.plan}>
            {busy ? t('working') : loadingSnap ? txt('读取中…', 'Loading…') : txt('确认添加', 'Confirm Add')}
          </button>
        </div>
      </form>
    </div>
  )
}

function PointDeleteModal({
  device,
  dialog,
  t,
  english,
  onClose,
  onDeleted,
}: {
  device: AdminDevice
  dialog: DeleteDialogState
  t: (key: string) => string
  english: boolean
  onClose: () => void
  onDeleted: (message: string) => void
}) {
  const titleId = useId()
  const txt = (zh: string, en: string) => (english ? en : zh)
  const [mode, setMode] = useState<PointDeleteMode>('keep')
  const [snapshot, setSnapshot] = useState<GroupEditSnapshot | null>(null)
  const [loadingSnap, setLoadingSnap] = useState(true)
  const [snapError, setSnapError] = useState('')
  const [attempt, setAttempt] = useState(0)
  const [confirmedRules, setConfirmedRules] = useState(false)
  const [busy, setBusy] = useState(false)
  const [submitError, setSubmitError] = useState('')

  const fallbackGraph = useMemo(() => {
    try { return buildLocalGraph(device, dialog.group) } catch { return null }
  }, [device, dialog.group])

  useEffect(() => {
    const controller = new AbortController()
    let alive = true
    setLoadingSnap(true)
    setSnapError('')
    setConfirmedRules(false)
    void api.get(`/api/groups/${dialog.group.id}/settings`, controller.signal).then(
      data => { if (alive) setSnapshot(data as GroupEditSnapshot) },
      err => { if (alive && !controller.signal.aborted) setSnapError(err instanceof Error ? err.message : String(err)) },
    ).finally(() => { if (alive) setLoadingSnap(false) })
    return () => { alive = false; controller.abort() }
  }, [dialog.group.id, dialog.point.id, attempt])

  const graph = snapshot ?? fallbackGraph
  const preview = useMemo(() => {
    if (!graph) return { plan: null, error: txt('无法读取分组点位信息。', 'Cannot inspect group registers.') }
    try {
      return { plan: planPointDelete(graph, { registerId: dialog.point.id, mode }), error: '' }
    } catch (err) {
      return { plan: null, error: err instanceof Error ? err.message : String(err) }
    }
  }, [graph, dialog.point.id, mode])

  const needsRuleConfirm = !!preview.plan?.removeRuleIds.length

  const submit = async (e: React.FormEvent) => {
    e.preventDefault()
    if (busy || !preview.plan || !snapshot || (needsRuleConfirm && !confirmedRules)) return
    setBusy(true)
    setSubmitError('')
    try {
      const res = await api.post(`/api/groups/${dialog.group.id}/points/delete`, {
        expectedRevision: snapshot.revision,
        registerId: dialog.point.id,
        mode,
        confirmedRuleIds: preview.plan.removeRuleIds,
      })
      const shiftedCount = Array.isArray(res?.shifted) ? res.shifted.length : 0
      const summary = shiftedCount > 0
        ? txt(`已删除点位，并前移 ${shiftedCount} 个后续点位`, `Point deleted; shifted ${shiftedCount} subsequent point(s)`)
        : txt('已删除点位', 'Point deleted')
      const warnings = Array.isArray(res?.warnings) ? res.warnings : []
      onDeleted([summary, ...warnings].join(' · '))
    } catch (err) {
      const blocked = configurationWriteBlocked(err, true, english)
      setSubmitError(blocked ? blocked.message : err instanceof Error ? err.message : t('operationFailed'))
    } finally {
      setBusy(false)
    }
  }

  return (
    <div className="modal-mask" onClick={e => { if (e.target === e.currentTarget && !busy) onClose() }}>
      <form
        className="modal pta-modal"
        role="dialog"
        aria-modal="true"
        aria-labelledby={titleId}
        onSubmit={e => void submit(e)}
        onKeyDown={e => { if (e.key === 'Escape' && !busy) { e.preventDefault(); onClose() } }}
      >
        <div className="modal-head">
          <h3 id={titleId}>{txt('删除点位', 'Delete Point')}</h3>
          <button type="button" className="modal-close" aria-label={t('cancel')} disabled={busy} onClick={onClose}>×</button>
        </div>
        <p className="pta-modal-subtitle">
          {dialog.point.alias || `#${dialog.point.id}`} · {txt('地址', 'Addr')} {formatAddressSpan(dialog.point.startAddress, dialog.point.dataType)} ({dialog.point.dataType})
        </p>

        <div className="pta-mode-grid" role="radiogroup" aria-label={txt('删除模式', 'Delete mode')}>
          <button
            type="button"
            role="radio"
            aria-checked={mode === 'keep'}
            className={'pta-mode-card' + (mode === 'keep' ? ' is-selected' : '')}
            onClick={() => { setMode('keep'); setSubmitError('') }}
          >
            <strong>{txt('仅删除该点位', 'Delete only this point')}</strong>
            <span>{txt('保留原地址空隙，同组其他点位地址保持不变', 'Leaves an address gap; all other point addresses remain unchanged')}</span>
          </button>
          <button
            type="button"
            role="radio"
            aria-checked={mode === 'shift'}
            className={'pta-mode-card' + (mode === 'shift' ? ' is-selected' : '')}
            onClick={() => { setMode('shift'); setSubmitError('') }}
          >
            <strong>{txt('删除并前移后续地址', 'Delete & shift up')}</strong>
            <span>{txt('固件删字段：后续点位地址自动前移 -字宽，分组长度自动收紧', 'Shifts subsequent points earlier by -width and tightens group range')}</span>
          </button>
        </div>

        {preview.error ? (
          <div className="pta-error-box" role="alert">{preview.error}</div>
        ) : preview.plan && (
          <div className="pta-preview">
            <div className="pta-preview-title">{txt('影响预览', 'Impact preview')}</div>
            {preview.plan.shifts.length > 0 ? (
              <>
                <div className="pta-range-change">
                  {txt(`将前移 ${preview.plan.shifts.length} 个后续点位：`, `Will shift ${preview.plan.shifts.length} subsequent point(s):`)}
                </div>
                <ul className="pta-shift-list">
                  {preview.plan.shifts.map(item => (
                    <li key={item.id}>
                      <span className="pta-shift-name">{item.alias || `#${item.id}`}</span>
                      <span className="pta-shift-arrow">
                        {formatAddressSpan(item.fromAddress, item.dataType)} → {formatAddressSpan(item.toAddress, item.dataType)}
                      </span>
                    </li>
                  ))}
                </ul>
              </>
            ) : (
              <div className="pta-range-change">{txt('不会改动其他点位地址。', 'No other point addresses will change.')}</div>
            )}
            {preview.plan.groupChanged && (
              <div className="pta-range-change">
                {txt('分组读取范围自动收紧：', 'Group poll range auto-tightens: ')}
                <b>{preview.plan.groupBefore.startAddress}~{preview.plan.groupBefore.startAddress + preview.plan.groupBefore.quantity - 1} ({preview.plan.groupBefore.quantity}{txt('字', 'w')})</b>
                {' → '}
                <b>{preview.plan.groupAfter.startAddress}~{preview.plan.groupAfter.startAddress + preview.plan.groupAfter.quantity - 1} ({preview.plan.groupAfter.quantity}{txt('字', 'w')})</b>
              </div>
            )}
            {needsRuleConfirm && (
              <label className="checkbox-row" style={{ marginTop: 4 }}>
                <input type="checkbox" checked={confirmedRules} onChange={e => setConfirmedRules(e.target.checked)} />
                <span>{txt(`确认一并删除绑定的 ${preview.plan.removeRuleIds.length} 条告警规则 (#${preview.plan.removeRuleIds.join(', #')})`, `Also delete ${preview.plan.removeRuleIds.length} bound alarm rule(s) (#${preview.plan.removeRuleIds.join(', #')})`)}</span>
              </label>
            )}
          </div>
        )}

        {snapError && (
          <div className="pta-error-box" role="alert">
            <span>{txt('读取分组版本失败：', 'Failed to read group revision: ')}{snapError}</span>
            <button type="button" className="btn btn-sm" onClick={() => setAttempt(v => v + 1)}>{txt('重试读取', 'Retry')}</button>
          </div>
        )}
        {submitError && <div className="write-msg error" role="alert">{submitError}</div>}

        <div className="modal-actions">
          <button type="button" className="btn" disabled={busy} onClick={onClose}>{t('cancel')}</button>
          <button type="submit" className="btn danger" disabled={busy || loadingSnap || !snapshot || !preview.plan || (needsRuleConfirm && !confirmedRules)}>
            {busy ? t('working') : loadingSnap ? txt('读取中…', 'Loading…') : txt('确认删除', 'Confirm Delete')}
          </button>
        </div>
      </form>
    </div>
  )
}

export default function PointTableAdminView({
  device,
  groups,
  latest,
  groupErrors,
  now,
  threshold,
  configurationReady,
  draftScope,
  t,
  onRefresh,
}: {
  device: AdminDevice
  groups: AdminGroup[]
  latest: Record<string, Sample>
  groupErrors: Record<number, string>
  now: number
  threshold: number
  configurationReady: boolean
  draftScope?: DraftRegistration
  t: (key: string) => string
  onRefresh: () => void
}) {
  const english = t('cancel') === 'Cancel'
  const txt = (zh: string, en: string) => (english ? en : zh)
  const [search, setSearch] = useState('')
  const [collapsed, setCollapsed] = useState<Set<number>>(() => new Set())
  const [busy, setBusy] = useState(false)
  const [groupModal, setGroupModal] = useState<null | { mode: 'add' } | { mode: 'edit'; group: AdminGroup }>(null)
  const [insertDialog, setInsertDialog] = useState<InsertDialogState | null>(null)
  const [deleteDialog, setDeleteDialog] = useState<DeleteDialogState | null>(null)
  const [settingsReg, setSettingsReg] = useState<(AdminRegister & { editBaseline: PointEditBaseline }) | null>(null)
  const [alarmReg, setAlarmReg] = useState<AdminRegister | null>(null)
  const [bookResult, setBookResult] = useState<null | PointBookResult>(null)
  const bookInputRef = useRef<HTMLInputElement>(null)
  const bookOpeningRef = useRef<ReturnType<typeof capturePointBookOpening>>(null)
  const bookAlive = useRef(true)
  const snapshotComparisonScope = useMemo(
    () => (configurationReady ? Symbol('point-book') : null),
    [configurationReady, device, groups],
  )
  const bookCurrentRef = useRef((): ReturnType<typeof capturePointBookOpening> => null)
  bookCurrentRef.current = () => (
    bookAlive.current && configurationReady
      ? capturePointBookOpening(snapshotComparisonScope, liveSnapshotComparisonKey(device, groups), device.id)
      : null
  )
  if (!configurationReady) bookOpeningRef.current = null
  useEffect(() => {
    bookAlive.current = true
    return () => { bookAlive.current = false; bookOpeningRef.current = null }
  }, [])

  const notify = (error: boolean, text: string) => showOperationNotice({ error, text }, t('cancel'))

  const toggleCollapse = (gid: number) => {
    setCollapsed(prev => {
      const next = new Set(prev)
      if (next.has(gid)) next.delete(gid)
      else next.add(gid)
      return next
    })
  }

  const runAction = async (fn: () => Promise<void>) => {
    if (busy) return
    setBusy(true)
    try { await fn() }
    catch (err) { notify(true, err instanceof Error ? err.message : t('operationFailed')) }
    finally { setBusy(false) }
  }

  const toggleGroupPause = (g: AdminGroup) => {
    void runAction(async () => {
      const expected = captureActivation(device, { ...g, objectId: device.id })
      const warnings = await saveActivation(expected, expected.isActive ? 0 : 1, api.put, onRefresh)
      notify(false, [t('operationOk'), ...warnings].join(' · '))
    })
  }

  const deleteGroup = (g: AdminGroup) => {
    if (!window.confirm(txt(`确认删除分组「${g.name}」及其全部点位和告警规则？`, `Delete group "${g.name}" and all its points and alarm rules?`))) return
    void runAction(async () => {
      try {
        await api.del('/api/groups/' + g.id)
      } catch (error: any) {
        const blocked = configurationWriteBlocked(error, true, english)
        if (blocked) {
          notify(true, blocked.message)
          return
        }
        const message = error instanceof Error ? error.message : t('operationFailed')
        const status = error?.statusCode
        if (error?.code === CONFIG_WRITE_NOT_STARTED || status === 400 || status === 404 || status === 409) {
          notify(true, message)
        } else {
          notify(true, txt('删除结果待核实，可能已生效；请核对分组配置，勿自动重删。', 'Deletion outcome unverified; check group configuration before retrying.'))
        }
        return
      }
      onRefresh()
      notify(false, t('operationOk'))
    })
  }

  const chooseBook = () => {
    if (busy || !configurationReady || !snapshotComparisonScope) return
    bookOpeningRef.current = bookCurrentRef.current()
    if (bookOpeningRef.current) bookInputRef.current?.click()
  }

  const uploadBook = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0]
    if (e.target) e.target.value = ''
    const opening = bookOpeningRef.current
    bookOpeningRef.current = null
    if (!file || !bookAlive.current) return
    const changed = () => {
      notify(true, txt('目标设备或点表已变化，本次未导入；请确认当前配置后重新选择文件。', 'Target device or point table changed; import was not sent.'))
    }
    if (!pointBookOpeningMatches(opening, bookCurrentRef.current())) { changed(); return }
    if (!window.confirm(pointBookReplacementPrompt(file.name, device, groups, english))) return
    if (!pointBookOpeningMatches(opening, bookCurrentRef.current())) { changed(); return }
    const targetLabel = `${device.name} (#${device.id}) · ${device.transport.toUpperCase()} ${device.transport === 'rtu' ? device.serialPath ?? '?' : device.ip + ':' + device.port}`
    await runAction(async () => {
      setBookResult(null)
      let report: PointBookReport
      try { report = await sendPointBook(device.id, file) }
      catch (error) {
        const message = error instanceof InvalidPointBookReportError ? t('pointBookInvalidReport') : error instanceof Error ? error.message : String(error)
        setBookResult({ fileName: file.name, targetLabel, report: null, error: message })
        throw new Error(message)
      }
      setBookResult({ fileName: file.name, targetLabel, report })
      onRefresh()
      if (report.errors.length) throw new Error(t(pointBookReportKind(report) === 'uncertain' ? 'pointBookUncertain' : 'pointBookRejected'))
      notify(false, t('operationOk'))
    })
    if (bookInputRef.current) bookInputRef.current.value = ''
  }

  const query = search.trim().toLowerCase()
  const filteredGroups = useMemo(() => {
    return groups.map(g => {
      const sorted = [...g.registers].sort((a, b) => a.startAddress - b.startAddress || a.id - b.id)
      const groupHit = !query || g.name.toLowerCase().includes(query)
      const regs = groupHit
        ? sorted
        : sorted.filter(r =>
            (r.alias ?? '').toLowerCase().includes(query) ||
            String(r.startAddress).includes(query) ||
            formatAddressSpan(r.startAddress, r.dataType).includes(query) ||
            r.dataType.toLowerCase().includes(query),
          )
      return { ...g, registers: regs, allRegisters: sorted }
    }).filter(g => !query || g.registers.length > 0 || g.name.toLowerCase().includes(query))
  }, [groups, query])

  const openAppend = (g: AdminGroup, allRegs: AdminRegister[]) => {
    const addr = nextFreeAddress(g, allRegs)
    setInsertDialog({
      group: { ...g, registers: allRegs },
      initialAddress: addr,
      initialMode: 'fixed',
      title: txt('添加点位', 'Add Point'),
    })
  }

  const shortPointName = (r: AdminRegister) => {
    const raw = r.alias?.trim()
    if (!raw) return txt(`地址 ${r.startAddress}`, `Addr ${r.startAddress}`)
    return raw.length > 20 ? raw.slice(0, 20) + '…' : raw
  }

  const openInsertAbove = (g: AdminGroup, allRegs: AdminRegister[], r: AdminRegister) => {
    setInsertDialog({
      group: { ...g, registers: allRegs },
      initialAddress: r.startAddress,
      initialMode: 'shift',
      title: txt(`在「${shortPointName(r)}」上方插入点位`, `Insert Above ${shortPointName(r)}`),
    })
  }

  const openInsertBelow = (g: AdminGroup, allRegs: AdminRegister[], r: AdminRegister) => {
    const targetAddr = r.startAddress + registerWidth(r.dataType)
    const occupied = allRegs.some(other => {
      const w = registerWidth(other.dataType)
      return targetAddr >= other.startAddress && targetAddr < other.startAddress + w
    })
    setInsertDialog({
      group: { ...g, registers: allRegs },
      initialAddress: Math.min(65535, targetAddr),
      initialMode: occupied ? 'shift' : 'fixed',
      title: txt(`在「${shortPointName(r)}」下方插入点位`, `Insert Below ${shortPointName(r)}`),
    })
  }

  const openGapInsert = (g: AdminGroup, allRegs: AdminRegister[], gapStart: number) => {
    setInsertDialog({
      group: { ...g, registers: allRegs },
      initialAddress: gapStart,
      initialMode: 'fixed',
      title: txt(`在空隙地址 ${gapStart} 补录点位`, `Fill Gap at Addr ${gapStart}`),
    })
  }

  return (
    <div className="pta-root">
      <div className="pta-toolbar">
        <button type="button" className="btn primary btn-sm" onClick={() => setGroupModal({ mode: 'add' })}>＋ {t('newGroup')}</button>
        <button type="button" className="btn btn-sm" disabled={busy || !configurationReady || !snapshotComparisonScope} onClick={chooseBook}>⬆ {t('importPointBook')}</button>
        <button type="button" className="btn btn-sm" onClick={() => window.open('/api/monitor_objects/' + device.id + '/points/book')}>⬇ {t('exportPointBook')}</button>
        <input ref={bookInputRef} type="file" accept=".xlsx" style={{ display: 'none' }} onChange={e => void uploadBook(e)} />
        <div style={{ flex: 1 }} />
        <input
          type="search"
          className="pta-search"
          aria-label={txt('搜索点位名称、地址或分组', 'Search point name, address or group')}
          placeholder={txt('搜索点位名称、地址或分组…', 'Search points, address or group…')}
          value={search}
          onChange={e => setSearch(e.target.value)}
        />
      </div>

      {bookResult && <PointBookImportResult result={bookResult} t={t} onDismiss={() => setBookResult(null)} />}

      {filteredGroups.map(g => {
        const isCollapsed = !query && collapsed.has(g.id)
        const configuredSource = device.mode === 'slave' ? device.slaveId : g.slaveId
        const rangeEnd = g.startAddress + Math.max(1, g.quantity) - 1
        const nextAddr = nextFreeAddress(g, g.allRegisters)

        return (
          <section key={g.id} className="pta-group-card">
            <div className="pta-group-head">
              <button type="button" className="pta-group-title" aria-expanded={!isCollapsed} onClick={() => toggleCollapse(g.id)}>
                <span className={'group-chevron' + (isCollapsed ? ' is-collapsed' : '')}>▾</span>
                <span>{g.name}</span>
              </button>
              <span className="pta-group-meta">
                FC0{g.functionCode} · {txt('从站', 'Slave')} {validSlaveId(configuredSource) ? configuredSource : '?'} · {g.startAddress}~{rangeEnd} ({g.quantity}{txt('字', 'w')})
              </span>
              <span className={'pta-group-status' + (g.isActive ? ' is-active' : '')}>
                {g.isActive ? txt('已启用', 'Active') : txt('已暂停', 'Paused')}
              </span>
              <div style={{ flex: 1 }} />
              <div className="pta-group-actions">
                <button type="button" className="btn btn-sm pta-add-point-btn" disabled={busy} onClick={() => openAppend(g, g.allRegisters)}>
                  ＋ {txt('添加点位', 'Add Point')}
                </button>
                <button type="button" className="btn btn-sm btn-ghost" disabled={busy} onClick={() => toggleGroupPause(g)}>
                  {g.isActive ? t('pause') : t('resume')}
                </button>
                <button
                  type="button"
                  className="btn btn-sm btn-ghost"
                  onClick={() => {
                    try { setGroupModal({ mode: 'edit', group: fullGroupForEditing(groups, g.id) as AdminGroup }) }
                    catch (e) { notify(true, e instanceof Error ? e.message : t('operationFailed')) }
                  }}
                >
                  {txt('编辑分组', 'Edit Group')}
                </button>
                <button type="button" className="btn btn-sm btn-ghost danger" disabled={busy || !configurationReady} onClick={() => deleteGroup(g)}>
                  {t('deleteGroup')}
                </button>
              </div>
            </div>

            {!isCollapsed && (
              <>
                <div className="pta-table-wrap">
                  <table className="pta-table">
                    <thead>
                      <tr>
                        <th>{txt('地址', 'Address')}</th>
                        <th>{txt('点位名称', 'Point Name')}</th>
                        <th>{txt('数据类型', 'Data Type')}</th>
                        <th>{txt('换算 / 单位', 'Scaling / Unit')}</th>
                        <th className="pta-actions-col">{txt('操作', 'Actions')}</th>
                      </tr>
                    </thead>
                    <tbody>
                      {g.registers.map((r, idx) => {
                        const width = registerWidth(r.dataType)
                        const covered = g.allRegisters.some(other => other.id !== r.id && other.startAddress < r.startAddress && other.startAddress + registerWidth(other.dataType) > r.startAddress)
                        const prev = idx > 0 ? g.registers[idx - 1] : null
                        const prevEnd = prev ? prev.startAddress + registerWidth(prev.dataType) : null
                        const hasGapBefore = !query && prevEnd !== null && r.startAddress > prevEnd
                        return (
                          <React.Fragment key={r.id}>
                            {hasGapBefore && (
                              <tr className="pta-gap-row">
                                <td colSpan={5}>
                                  <div className="pta-gap-inner">
                                    <span>
                                      {txt('空隙地址', 'Gap')}: {r.startAddress - prevEnd! === 1 ? prevEnd : `${prevEnd}~${r.startAddress - 1}`}
                                    </span>
                                    <button type="button" className="pta-gap-btn" onClick={() => openGapInsert(g, g.allRegisters, prevEnd!)}>
                                      ＋ {txt(`补录地址 ${prevEnd}`, `Insert at ${prevEnd}`)}
                                    </button>
                                  </div>
                                </td>
                              </tr>
                            )}
                            <tr>
                              <td className="pta-addr-cell">
                                <span className="pta-addr-span">{formatAddressSpan(r.startAddress, r.dataType)}</span>
                                {width > 1 && <span className="pta-width-badge">{width}{txt('字', 'w')}</span>}
                                {covered && <span className="pta-covered-badge" title={t('valueCovered')}>{txt('被覆盖', 'Covered')}</span>}
                              </td>
                              <td className="pta-name-cell">
                                <AliasCell
                                  point={r}
                                  group={g}
                                  device={device}
                                  placeholder={txt('点击输入点位名称', 'Enter point name')}
                                  put={(url, body, signal) => api.put(url, body, signal)}
                                  get={(url, signal) => api.get(url, signal)}
                                  onRefresh={onRefresh}
                                />
                              </td>
                              <td className="pta-type-cell">
                                <span className="point-type">{r.dataType}</span>
                              </td>
                              <td className="pta-semantic-cell">{semanticSummary(r, english)}</td>
                              <td className="pta-actions-col">
                                <div className="pta-row-actions">
                                  <button type="button" className="pta-action-btn is-insert" title={txt('在此行上方插入点位', 'Insert point above')} onClick={() => openInsertAbove(g, g.allRegisters, r)}>
                                    ↑{txt('插上', 'Above')}
                                  </button>
                                  <button type="button" className="pta-action-btn is-insert" title={txt('在此行下方插入点位', 'Insert point below')} onClick={() => openInsertBelow(g, g.allRegisters, r)}>
                                    ↓{txt('插下', 'Below')}
                                  </button>
                                  <button
                                    type="button"
                                    className="pta-action-btn"
                                    disabled={covered}
                                    title={covered ? t('valueCovered') : t('pointSettings')}
                                    onClick={() => {
                                      try { setSettingsReg({ ...r, editBaseline: capturePointEditBaseline(r, g, device) }) }
                                      catch { notify(true, t('operationFailed')) }
                                    }}
                                  >
                                    {t('pointSettingsAction')}
                                  </button>
                                  <button type="button" className="pta-action-btn" disabled={covered} title={t('alarmRules')} onClick={() => setAlarmReg(r)}>
                                    {t('alarmLabel')}
                                  </button>
                                  <button type="button" className="pta-action-btn is-danger" title={txt('删除该点位', 'Delete point')} onClick={() => setDeleteDialog({ group: { ...g, registers: g.allRegisters }, point: r })}>
                                    {txt('删除', 'Delete')}
                                  </button>
                                </div>
                              </td>
                            </tr>
                          </React.Fragment>
                        )
                      })}
                      {g.registers.length === 0 && (
                        <tr>
                          <td colSpan={5} style={{ textAlign: 'center', color: 'var(--text-3)', padding: '20px 12px' }}>
                            {query ? txt('没有匹配的点位', 'No matching points') : txt('当前分组暂无点位，点击下方按钮添加', 'No points in this group yet')}
                          </td>
                        </tr>
                      )}
                    </tbody>
                  </table>
                </div>

                <div className="pta-group-footer">
                  <button type="button" className="pta-add-tail-btn" disabled={busy} onClick={() => openAppend(g, g.allRegisters)}>
                    ＋ {txt(`在末尾添加点位（下一可用地址：${nextAddr}）`, `Append point at end (next address: ${nextAddr})`)}
                  </button>
                </div>
              </>
            )}
          </section>
        )
      })}

      {filteredGroups.length === 0 && (
        <div className="hist-empty">{t(groups.length === 0 ? 'noRegisters' : 'noMatchingPoints')}</div>
      )}

      {groupModal && (
        <GroupModal
          draftScope={draftScope}
          creationReady={configurationReady}
          t={t}
          device={device}
          initial={groupModal.mode === 'edit' ? groupModal.group : null}
          onClose={() => setGroupModal(null)}
          onSaved={warnings => {
            setGroupModal(null)
            onRefresh()
            notify(false, [t('operationOk'), ...warnings].join(' · '))
          }}
          get={(url, signal) => api.get(url, signal)}
          put={api.put}
          create={api.post}
        />
      )}

      {insertDialog && (
        <PointInsertModal
          device={device}
          dialog={insertDialog}
          t={t}
          english={english}
          onClose={() => setInsertDialog(null)}
          onSaved={msg => {
            setInsertDialog(null)
            onRefresh()
            notify(false, msg)
          }}
        />
      )}

      {deleteDialog && (
        <PointDeleteModal
          device={device}
          dialog={deleteDialog}
          t={t}
          english={english}
          onClose={() => setDeleteDialog(null)}
          onDeleted={msg => {
            setDeleteDialog(null)
            onRefresh()
            notify(false, msg)
          }}
        />
      )}

      {settingsReg && (
        <PointSettingsEditor
          draftScope={draftScope}
          guarded
          name={settingsReg.alias || '#' + settingsReg.id}
          address={settingsReg.startAddress}
          settings={settingsReg}
          typeGroups={TYPE_GROUPS}
          available={(() => {
            const grp = groups.find(item => item.id === settingsReg.groupId)
            return grp ? grp.startAddress + grp.quantity - settingsReg.startAddress : 0
          })()}
          t={t}
          onClose={() => setSettingsReg(null)}
          onSave={async fields => {
            const warnings = await saveGuardedPointSettings(settingsReg.editBaseline, fields, api.put)
            onRefresh()
            notify(false, [t('operationOk'), ...warnings].join(' · '))
          }}
        />
      )}

      {alarmReg && (
        <AlarmPanel
          t={t}
          device={device}
          groups={groups}
          latest={latest}
          groupErrors={groupErrors}
          now={now}
          threshold={threshold}
          point={alarmReg}
          onClose={() => setAlarmReg(null)}
        />
      )}
    </div>
  )
}
