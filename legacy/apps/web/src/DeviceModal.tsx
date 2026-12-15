import type { DraftRegistration } from './draft-navigation'
import { DetachedEditorNotice, ConfigurationSaveHint } from './RetainedDraftNotice'
import { bindBeforeUnload } from './before-unload'
import { useDraftDialogFocus, draftDialogKey } from './dialog-focus'
import React, { useEffect, useId, useRef, useState } from 'react'
import { captureDeviceEditBaseline, type DeviceEditBaseline } from '../../../packages/core/src/device-settings-edit'
import { SerialPortPicker } from './SerialPortPicker'
import type { SerialPortList } from './serial-ports'
import { deviceDraftFields, deviceDraftChanged } from './device-draft-close'
import { PointDraftCloseGuard } from './point-draft-close'
import { PointDraftDiscard } from './PointDraftDiscard'

export type DeviceFields = { mode: string; name: string; ip: string; port: number; transport: string; serialPath: string; baudRate: number; parity: string; stopBits: number; dataBits: number; flowControl: string; slaveId: number; pollIntervalMs: number; timeoutMs: number }
export type DeviceCloneSource = DeviceEditBaseline & { name: string }
export type DeviceCloneOptions = { isActive: 0 | 1; copyGroups: boolean; syncGroupSlaveId: boolean; copyRules: boolean; copyDashboard: boolean }

export function DeviceModal({ t, initial, onClose, onSave, portFetcher, draftScope, existingDevices, defaultCloneSourceId = null, onClone }: {
  t: (key: string) => string
  initial: DeviceEditBaseline | null
  onClose: () => void
  onSave: (f: DeviceFields, expected: DeviceEditBaseline | null) => Promise<void>
  portFetcher?: (signal: AbortSignal) => Promise<SerialPortList>
  draftScope?: DraftRegistration
  existingDevices?: readonly DeviceCloneSource[]
  defaultCloneSourceId?: number | null
  onClone?: (sourceId: number, f: DeviceFields, options: DeviceCloneOptions) => Promise<void>
}) {
  const english = t('cancel') === 'Cancel'
  const txt = (zh: string, en: string) => english ? en : zh
  const cloneable = !initial && !!onClone && Array.isArray(existingDevices) && existingDevices.length > 0
  const suggestName = (sourceName: string, list: readonly DeviceCloneSource[]) => {
    const names = new Set(list.map(d => d.name.trim()))
    const makeUnique = (base: string) => {
      if (!names.has(base)) return base
      for (let i = 2; i < 1000; i++) {
        const candidate = `${base} (${i})`
        if (!names.has(candidate)) return candidate
      }
      return `${base} - ${Date.now()}`
    }
    const leadNum = /^(\d+)(\s*[#号\-_].*)$/.exec(sourceName)
    if (leadNum) {
      let n = Number(leadNum[1]) + 1
      const pad = leadNum[1].length
      while (n < 10000) {
        const candidate = String(n).padStart(pad, '0') + leadNum[2]
        if (!names.has(candidate)) return candidate
        n++
      }
    }
    const tailNum = /^(.*?)(\d+)$/.exec(sourceName)
    if (tailNum && tailNum[1].trim()) {
      let n = Number(tailNum[2]) + 1
      const pad = tailNum[2].length
      while (n < 10000) {
        const candidate = tailNum[1] + String(n).padStart(pad, '0')
        if (!names.has(candidate)) return candidate
        n++
      }
    }
    return makeUnique(english ? `${sourceName} Copy` : `${sourceName} - 副本`)
  }
  const suggestSlaveId = (src: DeviceCloneSource, list: readonly DeviceCloneSource[]) => {
    if (src.transport !== 'rtu') return src.slaveId ?? 1
    const used = new Set(list.filter(d => d.transport === 'rtu' && (d.serialPath ?? '') === (src.serialPath ?? '')).map(d => d.slaveId))
    for (let next = (src.slaveId ?? 1) + 1; next <= 247; next++) {
      if (!used.has(next)) return next
    }
    return src.slaveId ?? 1
  }
  const countSourceDashboardWidgets = (deviceId: number) => {
    try {
      const raw = window.localStorage?.getItem('ps-dashboard-v1-' + deviceId)
      if (!raw) return 0
      const parsed = JSON.parse(raw)
      return parsed?.version === 1 && Array.isArray(parsed.widgets) ? parsed.widgets.length : 0
    } catch { return 0 }
  }
  const initialCloneSource = cloneable && defaultCloneSourceId != null
    ? existingDevices!.find(d => d.id === defaultCloneSourceId) ?? existingDevices![0]
    : null
  const [createMode, setCreateMode] = useState<'blank' | 'clone'>(() => initialCloneSource ? 'clone' : 'blank')
  const [cloneSourceId, setCloneSourceId] = useState<number>(() => initialCloneSource?.id ?? (cloneable ? existingDevices![0].id : 0))
  const [copyGroups, setCopyGroups] = useState(true)
  const [syncGroupSlaveId, setSyncGroupSlaveId] = useState(true)
  const [copyRules, setCopyRules] = useState(true)
  const [copyDashboard, setCopyDashboard] = useState(true)
  const [startActiveOnClone, setStartActiveOnClone] = useState(false)
  const [clonePreview, setClonePreview] = useState<{ sourceId: number; groups: number; registers: number; rules: number } | null>(null)
  const [clonePreviewLoading, setClonePreviewLoading] = useState(false)

  const [opening] = useState(() => {
    const base = deviceDraftFields(initial)
    const fields = initialCloneSource ? {
      ...base,
      name: suggestName(initialCloneSource.name, existingDevices!),
      mode: initialCloneSource.mode,
      transport: initialCloneSource.transport,
      ip: initialCloneSource.ip,
      port: String(initialCloneSource.port),
      serialPath: initialCloneSource.serialPath ?? '',
      baudRate: String(initialCloneSource.baudRate),
      parity: initialCloneSource.parity,
      stopBits: String(initialCloneSource.stopBits),
      dataBits: String(initialCloneSource.dataBits),
      flowControl: initialCloneSource.flowControl,
      slaveId: String(suggestSlaveId(initialCloneSource, existingDevices!)),
      pollInterval: String(initialCloneSource.pollIntervalMs),
      timeout: String(initialCloneSource.timeoutMs),
    } : base
    try { return { fields, expected: initial ? captureDeviceEditBaseline(initial) : null, error: '' } }
    catch { return { fields, expected: null, error: '设备配置不完整，请关闭窗口并刷新后重新编辑。' } }
  })
  const [name, setName] = useState(opening.fields.name)
  const [mode, setMode] = useState(opening.fields.mode)
  const [transport, setTransport] = useState(opening.fields.transport)
  const [ip, setIp] = useState(opening.fields.ip)
  const [port, setPort] = useState(opening.fields.port)
  const [serialPath, setSerialPath] = useState(opening.fields.serialPath)
  const [baudRate, setBaudRate] = useState(opening.fields.baudRate)
  const [parity, setParity] = useState(opening.fields.parity)
  const [stopBits, setStopBits] = useState(opening.fields.stopBits)
  const [flowControl, setFlowControl] = useState(opening.fields.flowControl)
  const [slaveId, setSlaveId] = useState(opening.fields.slaveId)
  const [pollInterval, setPollInterval] = useState(opening.fields.pollInterval)
  const [timeout, setTimeout_] = useState(opening.fields.timeout)
  const [dataBits, setDataBits] = useState(opening.fields.dataBits)
  const applyCloneSource = (src: DeviceCloneSource) => {
    setCloneSourceId(src.id)
    setName(suggestName(src.name, existingDevices ?? []))
    setMode(src.mode)
    setTransport(src.transport)
    setIp(src.ip)
    setPort(String(src.port))
    setSerialPath(src.serialPath ?? '')
    setBaudRate(String(src.baudRate))
    setParity(src.parity)
    setStopBits(String(src.stopBits))
    setDataBits(String(src.dataBits))
    setFlowControl(src.flowControl)
    setSlaveId(String(suggestSlaveId(src, existingDevices ?? [])))
    setPollInterval(String(src.pollIntervalMs))
    setTimeout_(String(src.timeoutMs))
    setError('')
  }
  useEffect(() => {
    if (!cloneable || createMode !== 'clone' || !cloneSourceId) { setClonePreview(null); setClonePreviewLoading(false); return }
    const controller = new AbortController()
    let alive = true
    setClonePreviewLoading(true)
    void fetch(`/api/monitor_objects/${cloneSourceId}/clone-preview`, { signal: controller.signal })
      .then(res => res.ok ? res.json() : null)
      .then(data => { if (alive && data && typeof data.groups === 'number') setClonePreview(data) })
      .catch(() => {})
      .finally(() => { if (alive) setClonePreviewLoading(false) })
    return () => { alive = false; controller.abort() }
  }, [cloneable, createMode, cloneSourceId])

  const selectedSource = cloneable && createMode === 'clone'
    ? existingDevices!.find(d => d.id === cloneSourceId) ?? existingDevices![0]
    : null
  const sourceDashboardCount = selectedSource ? countSourceDashboardWidgets(selectedSource.id) : 0
  const sameEndpointAsSource = !!selectedSource && (
    transport === 'tcp'
      ? selectedSource.transport === 'tcp' && ip.trim() === selectedSource.ip && Number(port) === selectedSource.port && Number(slaveId) === selectedSource.slaveId
      : selectedSource.transport === 'rtu' && serialPath.trim() === (selectedSource.serialPath ?? '') && Number(slaveId) === selectedSource.slaveId
  )
  const titleId = useId()
  const [busy, setBusy] = useState(false), [error, setError] = useState(opening.error)
  const locked = useRef(false)
  const [closeGuard] = useState(() => new PointDraftCloseGuard()), [discarding, setDiscarding] = useState(false)
  const [dialog, resumeButton, closeTrigger] = useDraftDialogFocus(busy, discarding)
  const dirty = deviceDraftChanged(opening.fields, { name, mode, transport, ip, port, serialPath, baudRate, parity, stopBits, flowControl, slaveId, pollInterval, timeout, dataBits })
  const detached = useRef(draftScope?.removalPending?.() ?? false)
  const [, notifyDetached] = useState(false)
  const navigationState = useRef(() => ({ dirty: false, busy: false }))
  navigationState.current = () => ({ dirty: !detached.current && dirty && (closeGuard.canSave || closeGuard.confirming), busy: locked.current })
  const unloadRisk = navigationState.current().dirty || locked.current
  useEffect(() => bindBeforeUnload(window, unloadRisk, () => { const state = navigationState.current(); return state.dirty || state.busy }), [unloadRisk])
  const snapshotState = useRef(() => ({ context: '', text: '' }))
  snapshotState.current = () => { detached.current = true; notifyDetached(true); return { context: opening.fields.name, text: JSON.stringify({ opening: opening.fields, fields: { name, mode, transport, ip, port, serialPath, baudRate, parity, stopBits, flowControl, slaveId, pollInterval, timeout, dataBits } }, null, 2) } }
  useEffect(() => draftScope?.register('device', () => navigationState.current(), () => snapshotState.current()), [draftScope])
  const closeAction = (action: 'none' | 'prompt' | 'resume' | 'close') => {
    if (action === 'none') return
    setDiscarding(closeGuard.confirming)
    if (action === 'prompt') closeTrigger[0] = document.activeElement as HTMLElement | null
    if (action === 'resume') closeTrigger[1] = true
    if (action === 'close') onClose()
  }
  const requestClose = () => closeAction(closeGuard.request(!detached.current && dirty, locked.current))
  const save = async () => {
    if (draftScope?.removalPending?.()) { detached.current = true; notifyDetached(true); return }
    if (detached.current || locked.current || !closeGuard.canSave || initial && !opening.expected) return
    locked.current = true; setBusy(true); setError('')
    const payload: DeviceFields = { mode, name: name.trim(), ip: ip.trim(), port: transport === 'tcp' ? Number(port) : opening.expected?.port ?? 8899, transport, serialPath: serialPath.trim(), baudRate: Number(baudRate), parity, stopBits: Number(stopBits), dataBits: Number(dataBits), flowControl, slaveId: Number(slaveId), pollIntervalMs: Number(pollInterval), timeoutMs: Number(timeout) }
    try {
      if (cloneable && createMode === 'clone' && selectedSource && onClone) {
        await onClone(selectedSource.id, payload, {
          isActive: startActiveOnClone ? 1 : 0,
          copyGroups,
          syncGroupSlaveId: copyGroups && syncGroupSlaveId,
          copyRules: copyGroups && copyRules,
          copyDashboard: copyGroups && copyDashboard,
        })
      } else {
        await onSave(payload, opening.expected)
      }
    }
    catch (e) { setError(e instanceof Error ? e.message : t('operationFailed')) }
    finally { locked.current = false; setBusy(false) }
  }
  const textField = (label: string, value: string, change: (value: string) => void, placeholder = '', numeric?: { min: number; max?: number }, unit?: string) => (
    <label className="device-field"><span>{label}</span><span className="device-input-wrap">
      <input aria-label={label} required type={numeric ? 'number' : 'text'} min={numeric?.min} max={numeric?.max} step={numeric ? 1 : undefined} value={value} onChange={e => change(e.target.value)} placeholder={placeholder} pattern={numeric ? undefined : '.*\\S.*'} />
      {unit && <span className="device-input-unit">{unit}</span>}
    </span></label>
  )
  const selectField = (label: string, value: string, change: (value: string) => void, options: string[]) => (
    <label className="device-field"><span>{label}</span><select aria-label={label} value={value} onChange={e => change(e.target.value)}>{options.map(v => <option key={v} value={v}>{v}</option>)}</select></label>
  )
  return (
    <div className="modal-mask">
      <form ref={dialog} tabIndex={-1} className="modal device-modal" role="dialog" aria-modal="true" aria-labelledby={titleId} onSubmit={e => { e.preventDefault(); if (!busy) void save() }} onKeyDown={e => draftDialogKey(e, closeGuard, locked.current, closeAction, requestClose)}>
        <div className="device-modal-header"><h3 id={titleId}>{initial ? t('editDeviceTitle') : t('newDeviceTitle')}</h3><button type="button" className="modal-close" aria-label={t('cancel')} disabled={busy || discarding} onClick={requestClose}>✕</button></div>
        <div className="device-modal-body">
          {initial && <ConfigurationSaveHint device english={english} />}
          {error && <div className="write-msg error" role="alert">{error}</div>}
          {detached.current && <DetachedEditorNotice english={english} />}

          {cloneable && (
            <div className="device-clone-section">
              <div className="seg device-clone-mode" role="tablist" aria-label={txt('创建方式', 'Creation mode')}>
                <button
                  type="button"
                  role="tab"
                  aria-selected={createMode === 'blank'}
                  className={createMode === 'blank' ? 'selected' : ''}
                  disabled={busy || discarding}
                  onClick={() => {
                    setCreateMode('blank')
                    setName(opening.fields.name); setMode(opening.fields.mode); setTransport(opening.fields.transport)
                    setIp(opening.fields.ip); setPort(opening.fields.port); setSerialPath(opening.fields.serialPath)
                    setBaudRate(opening.fields.baudRate); setParity(opening.fields.parity); setStopBits(opening.fields.stopBits)
                    setDataBits(opening.fields.dataBits); setFlowControl(opening.fields.flowControl); setSlaveId(opening.fields.slaveId)
                    setPollInterval(opening.fields.pollInterval); setTimeout_(opening.fields.timeout); setError('')
                  }}
                >
                  {txt('空白新建', 'Blank device')}
                </button>
                <button
                  type="button"
                  role="tab"
                  aria-selected={createMode === 'clone'}
                  className={createMode === 'clone' ? 'selected' : ''}
                  disabled={busy || discarding}
                  onClick={() => {
                    setCreateMode('clone')
                    const target = existingDevices!.find(d => d.id === cloneSourceId) ?? existingDevices![0]
                    if (target) applyCloneSource(target)
                  }}
                >
                  {txt('从已有设备复制', 'Copy existing device')}
                </button>
              </div>
              {createMode === 'clone' && selectedSource && (
                <div className="device-clone-box">
                  <label className="device-field">
                    <span>{txt('复制来源设备', 'Source device')}</span>
                    <select
                      aria-label={txt('复制来源设备', 'Source device')}
                      disabled={busy || discarding}
                      value={selectedSource.id}
                      onChange={e => {
                        const found = existingDevices!.find(d => d.id === Number(e.target.value))
                        if (found) applyCloneSource(found)
                      }}
                    >
                      {existingDevices!.map(d => (
                        <option key={d.id} value={d.id}>
                          {d.name} · {d.transport === 'rtu' ? `RTU ${d.serialPath || ''} (${txt('从站', 'Slave')} ${d.slaveId})` : `TCP ${d.ip}:${d.port}`}
                        </option>
                      ))}
                    </select>
                  </label>
                  <div className="device-clone-options">
                    <label className="checkbox-row">
                      <input type="checkbox" checked={copyGroups} disabled={busy || discarding} onChange={e => setCopyGroups(e.target.checked)} />
                      <span>
                        {txt('复制分组与点位表', 'Copy groups & point table')}
                        {clonePreview && clonePreview.sourceId === selectedSource.id && (
                          <small className="device-clone-count">（{clonePreview.groups} {txt('分组', 'groups')} · {clonePreview.registers} {txt('点位', 'pts')}）</small>
                        )}
                        {clonePreviewLoading && <small className="device-clone-count">…</small>}
                      </span>
                    </label>
                    {copyGroups && mode === 'master' && (
                      <label className="checkbox-row device-clone-sub">
                        <input type="checkbox" checked={syncGroupSlaveId} disabled={busy || discarding} onChange={e => setSyncGroupSlaveId(e.target.checked)} />
                        <span>{txt('将全部分组从站号同步改为新设备从站号', 'Sync all group slave IDs to the new device slave ID')}</span>
                      </label>
                    )}
                    {copyGroups && (
                      <label className="checkbox-row device-clone-sub">
                        <input type="checkbox" checked={copyRules} disabled={busy || discarding} onChange={e => setCopyRules(e.target.checked)} />
                        <span>
                          {txt('复制告警规则（自动重映射点位）', 'Copy alarm rules (auto-remapped)')}
                          {clonePreview && clonePreview.sourceId === selectedSource.id && (
                            <small className="device-clone-count">（{clonePreview.rules} {txt('条', 'rules')}）</small>
                          )}
                        </span>
                      </label>
                    )}
                    {copyGroups && (
                      <label className="checkbox-row device-clone-sub">
                        <input type="checkbox" checked={copyDashboard} disabled={busy || discarding} onChange={e => setCopyDashboard(e.target.checked)} />
                        <span>
                          {txt('复制可视化看板布局（自动重映射组件绑定）', 'Copy dashboard layout (auto-remapped)')}
                          {sourceDashboardCount > 0 && <small className="device-clone-count">（{sourceDashboardCount} {txt('个组件', 'widgets')}）</small>}
                        </span>
                      </label>
                    )}
                    <label className="checkbox-row">
                      <input type="checkbox" checked={startActiveOnClone} disabled={busy || discarding} onChange={e => setStartActiveOnClone(e.target.checked)} />
                      <span>{txt('创建后立即启动采集', 'Start polling immediately after creation')}</span>
                    </label>
                  </div>
                  {sameEndpointAsSource && (
                    <div className="device-clone-warn" role="status">
                      {txt('当前连接地址与源设备相同；如指向另一台硬件，请修改下方 IP / 端口或从站地址。', 'Connection target matches the source device. Update IP/port or slave ID below if targeting different hardware.')}
                    </div>
                  )}
                </div>
              )}
            </div>
          )}

          <fieldset disabled={busy || discarding || detached.current}>
            <legend>基本信息 / General</legend>
            <label className="device-field"><span>{t('name')}</span><input aria-label={t('name')} required pattern={'.*\\S.*'} value={name} onChange={e => setName(e.target.value)} autoFocus /></label>
            <label className="device-field"><span>{english ? 'Device role' : '设备角色'}</span><select aria-label={english ? 'Device role' : '设备角色'} value={mode} onChange={e => { const next = e.target.value; setMode(next); if (next === 'slave') { setIp('0.0.0.0'); setDataBits('8') } }}><option value="master">{english ? 'Master · Poll external devices' : '主站 · 主动轮询外部设备'}</option><option value="slave">{english ? 'Slave · Respond to external masters' : '从站 · 等待外部主站读写'}</option></select></label>
            <div className="device-transport" role="group" aria-label={t('transport')}>
              <button type="button" className={'btn' + (transport === 'tcp' ? ' selected' : '')} aria-pressed={transport === 'tcp'} onClick={() => setTransport('tcp')}>{t('transportTcp')}</button>
              <button type="button" className={'btn' + (transport === 'rtu' ? ' selected' : '')} aria-pressed={transport === 'rtu'} onClick={() => setTransport('rtu')}>{t('transportRtu')}</button>
            </div>
          </fieldset>
          <fieldset disabled={busy || discarding || detached.current}>
            <legend>连接参数 / Connection</legend>
            <div className="device-field-grid">
              {transport === 'tcp' ? <>
                {textField(mode === 'slave' ? '监听地址 / Bind address' : t('ip'), ip, setIp, mode === 'slave' ? '0.0.0.0' : '192.168.1.10')}
                {textField(mode === 'slave' ? '监听端口 / Listen port' : t('port'), port, setPort, '8899', { min: 1, max: 65535 })}
              </> : <>
                <SerialPortPicker fetcher={portFetcher} value={serialPath} onChange={setSerialPath} english={english} />
                {textField(t('baudRate'), baudRate, setBaudRate, '9600', { min: 1 })}
                {selectField(t('parity'), parity, setParity, ['even', 'odd', 'none'])}
                {selectField('数据位 / Data bits', dataBits, setDataBits, mode === 'slave' ? ['8'] : ['5', '6', '7', '8'])}
                {selectField(t('stopBits'), stopBits, setStopBits, ['1', '2'])}
                {selectField(t('flowControl'), flowControl, setFlowControl, ['none', 'rtscts', 'xonxoff'])}
              </>}
            </div>
          </fieldset>
          <fieldset disabled={busy || discarding || detached.current}>
            <legend>{mode === 'slave' ? '从站设置 / Slave' : '采集设置 / Sampling'}</legend>
            <div className="device-field-grid">
              {textField(t('slaveIdLabel'), slaveId, setSlaveId, '1', { min: mode === 'slave' ? 1 : 0, max: 247 })}
              {mode === 'master' && textField(t('pollIntervalLabel'), pollInterval, setPollInterval, '1000', { min: 1, max: 2147483647 }, 'ms')}
              {mode === 'master' && textField(t('timeoutLabel'), timeout, setTimeout_, '3000', { min: 1, max: 2147483647 }, 'ms')}
            </div>
            {mode === 'slave' ? <p className="device-field-hint">从站等待外部主站读写。TCP 的 0.0.0.0 接受本机所有网卡连接；外部主站使用本机实际 IP。RTU 使用独占串口。</p> : <><p className="device-field-hint">{t('pollIntervalHint')}</p><p className="device-field-hint">{t('timeoutHint')}</p></>}
          </fieldset>
          {discarding && <PointDraftDiscard ref={resumeButton} label={english ? 'Device draft close confirmation' : '确认关闭设备草稿'} english={english} busy={busy} onResume={() => closeAction(closeGuard.resume(locked.current))} onDiscard={() => closeAction(closeGuard.discard(locked.current))} />}
        </div>
        <div className="modal-actions device-modal-footer">
          <button type="button" className="btn" disabled={busy || discarding} onClick={requestClose}>{t('cancel')}</button>
          <button type="submit" className="btn primary" disabled={busy || discarding || detached.current || !!initial && !opening.expected}>{busy ? t('working') : initial ? t('save') : cloneable && createMode === 'clone' ? txt('复制并创建', 'Clone & Create') : t('add')}</button>
        </div>
      </form>
    </div>
  )
}
