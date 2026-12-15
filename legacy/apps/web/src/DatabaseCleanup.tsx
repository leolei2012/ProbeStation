import React, { useEffect, useRef, useState } from 'react'
import { formatRetentionSeconds } from '../../../packages/core/src/retention-policy'
import { bytes as prettyBytes, chinaInput, chinaTime, deviceLabel, parseChina } from './database-utils'
import type { DatabaseDevice } from './DatabaseView'
import { retentionDraftValue } from './global-retention-state'
import { cleanupPreview, CleanupFailure, databaseRequest, retentionChoice, retentionPresets, retentionState, type RemovalPreview, type RemovalRange, type RetentionState } from './database-cleanup'
import './database-cleanup.css'

interface Props {
  devices: DatabaseDevice[]
  english?: boolean
  onExport: (range: RemovalRange) => void
  onChanged: () => void
}
const size = (bytes: number) => {
  if (!Number.isFinite(bytes) || bytes < 0) throw new Error('Invalid size')
  return prettyBytes(bytes)
}
type Kind = 'policy' | 'preview' | 'execute' | 'checkpoint'
type Message = { kind: Kind; error?: boolean; text: string }

export function DatabaseCleanup(props: Props) {
  const [version, refresh] = useState(0)
  // Device list refreshes often. Only replace drafts if the actual target set changed.
  const scope = JSON.stringify(props.devices.filter(d => !d.archived).map(d => [d.id, d.name]).sort(([a], [b]) => Number(a) - Number(b)))
  return <CleanupPanel {...props} key={scope + ':' + version} onRefresh={() => refresh(v => v + 1)} />
}

function CleanupPanel({ devices, english = false, onExport, onChanged, onRefresh }: Props & { onRefresh: () => void }) {
  const t = (zh: string, en: string) => english ? en : zh
  const format = (seconds: number) => formatRetentionSeconds(seconds, english)
  const [policy, setPolicy] = useState<RetentionState | null>(null)
  const [busy, setBusy] = useState<Kind | 'loading' | null>('loading')
  const [message, setMessage] = useState<Message | null>(null)
  const inFlight = useRef(false)
  const [device, setDevice] = useState('')
  const [range, setRange] = useState(() => {
    const now = Math.floor(Date.now() / 1000) * 1000
    return { start: chinaInput(now - 86400000), end: chinaInput(now) }
  })
  const [preview, setPreview] = useState<RemovalPreview | null>(null)
  const [confirmed, setConfirmed] = useState(false)
  const [policyTarget, setPolicyTarget] = useState('')
  const [selector, setSelector] = useState('')
  const [custom, setCustom] = useState('')
  const [policyConfirmed, setPolicyConfirmed] = useState(false)

  useEffect(() => {
    let current = true
    const controller = new AbortController()
    const timeout = setTimeout(() => controller.abort(), 15000)
    void databaseRequest('retention', undefined, controller.signal).then(retentionState).then(result => {
      if (current) setPolicy(result)
    }).catch(() => {
      if (current) setMessage({ kind: 'policy', error: true, text: t('无法核实保留策略，请刷新重试。', 'Unable to verify the retention policy. Refresh to try again.') })
    }).finally(() => { clearTimeout(timeout); if (current) setBusy(null) })
    return () => { current = false; clearTimeout(timeout); controller.abort() }
  }, [])
  useEffect(() => {
    if (!preview || !preview.affectedRows) return
    const timer = setTimeout(() => {
      setPreview(null); setConfirmed(false)
      setMessage({ kind: 'preview', error: true, text: t('预览已过期，请重新预览。', 'This preview has expired. Preview again.') })
    }, Math.max(0, preview.expiresAt - Date.now()))
    return () => clearTimeout(timer)
  }, [preview])

  const index = new Map(devices.map(d => [d.id, d]))
  const available = policy?.devices.filter(row => index.get(row.id)?.name === row.name && !index.get(row.id)?.archived) ?? []
  const options = available.map(d => <option key={d.id} value={d.id}>{deviceLabel(index.get(d.id)!)}</option>)
  const archived = devices.filter(d => d.archived)
  const selected = available.find(d => String(d.id) === policyTarget)
  const previous = selected ? selected.seconds : policy?.globalSeconds ?? null
  const setting = selector || retentionChoice(previous)
  const input = selector ? custom : String(previous ?? '')
  const seconds = setting === 'inherit' ? null : retentionDraftValue(setting === 'custom' ? input : setting)
  const valid = setting === 'inherit' ? !!selected : seconds !== null
  const edited = valid && seconds !== previous
  const revision = policy?.revision
  const startMs = parseChina(range.start), endMs = parseChina(range.end), validTime = startMs < endMs
  const selectedId = Number(device)
  const hasDevice = index.get(selectedId)?.archived || available.some(d => d.id === selectedId)
  const deviceIds = device === 'all' ? available.map(d => d.id) : hasDevice ? [selectedId] : []
  const scope = { deviceIds, startMs, endMs }
  const canPreview = !!policy && validTime && deviceIds.length > 0
  const disabled = !!busy || !policy
  const clear = () => { setConfirmed(false); setPreview(null); setMessage(null) }
  const resetPolicy = () => { setSelector(''); setCustom(''); setPolicyConfirmed(false); setMessage(null) }

  async function run(kind: Kind, action: () => Promise<void>) {
    if (inFlight.current || disabled) return
    inFlight.current = true; setBusy(kind); clear()
    try { await action() }
    catch (error) {
      const refused = error instanceof CleanupFailure && [400, 403, 404, 409, 413].includes(error.status)
      const failure = refused
        ? english ? 'Request rejected. Check the scope, refresh and review again.' : error.message
        : kind === 'preview' ? t('预览失败，未执行删除。', 'Preview failed. No deletion was requested.')
        : t('操作结果未核实，请刷新核对后再操作。', 'Result unverified. Refresh and check before continuing.')
      setMessage({ kind, error: true, text: failure })
    } finally { setBusy(null); inFlight.current = false }
  }

  const save = () => run('policy', async () => {
    if (!edited || !policyConfirmed) return
    setPolicyConfirmed(false)
    const result = retentionState(await databaseRequest('retention', { revision, deviceId: selected?.id ?? null, seconds, confirmed: true }))
    if ((selected ? result.devices.find(d => d.id === selected.id)?.seconds : result.globalSeconds) !== seconds) throw new Error('Policy has changed')
    setPolicy(result); resetPolicy()
    setMessage({ kind: 'policy', text: t('保留策略已保存。', 'Retention policy saved.') })
    onChanged()
  })
  const inspect = () => run('preview', async () => {
    const result = cleanupPreview(await databaseRequest('cleanup/preview', { ...scope, revision }), scope)
    setPreview(result)
  })
  const remove = () => run('execute', async () => {
    if (!canPreview || !preview || !confirmed || !preview.affectedRows) return
    const result = await databaseRequest('cleanup/execute', { revision, token: preview.token, confirmedRows: preview.affectedRows, confirmed: true }) as Partial<RemovalPreview>
    if (result.affectedRows !== preview.affectedRows || result.protectedRows !== preview.protectedRows) throw new Error('Cleanup count mismatch')
    const deleted = result.affectedRows.toLocaleString(), kept = result.protectedRows.toLocaleString()
    setMessage({ kind: 'execute', text: t(`已删除 ${deleted} 行，保留锁定实验中的 ${kept} 行。`, `Deleted ${deleted} rows. Kept ${kept} protected rows.`) })
    onChanged()
  })
  const checkpoint = () => run('checkpoint', async () => {
    const result = await databaseRequest('checkpoint', { revision }) as { before: { bytes: number }; after: { bytes: number; reusableBytes: number } }
    const total = size(result.before.bytes) + ' → ' + size(result.after.bytes), reusable = size(result.after.reusableBytes)
    setMessage({ kind: 'checkpoint', text: t(`整理完成。已分配空间 ${total}，其中 ${reusable} 可复用。`, `Complete. Allocated space ${total}, including ${reusable} reusable.`) })
    onChanged()
  })
  const status = (...kinds: Kind[]) => message && kinds.includes(message.kind)
    ? <p role={message.error ? 'alert' : 'status'} className={message.error ? 'db-clean-error' : 'db-clean-success'}>{message.text}</p> : null

  return <div className="db-cleanup">
    <section className="db-section">
      <header><h3>{t('自动保留策略', 'Automatic retention')}</h3>
        <button type="button" className="btn" disabled={!!busy} onClick={onRefresh}>{t('刷新', 'Refresh')}</button>
      </header>
      {busy === 'loading' && <p role="status">{t('正在读取保留策略…', 'Loading retention policy…')}</p>}
      {policy && <>
        <p>{t('全局默认', 'Global default')} <strong>{format(policy.globalSeconds)}</strong>
          {' · '}{policy.checkMs > 0
            ? t(`每 ${policy.checkMs / 1000} 秒检查一次`, `Checked every ${policy.checkMs / 1000} seconds`)
            : t('定时检查已关闭', 'Scheduled checks off')}
          {' · '}{t('启动和重开历史库时也会清理过期数据。', 'Expired data is also removed at startup and on reopening history.')}</p>
        <fieldset disabled={disabled}>
          <div className="db-clean-fields">
            <label>{t('策略范围', 'Applies to')}
              <select className="hist-input" value={policyTarget} onChange={e => { setPolicyTarget(e.target.value); resetPolicy() }}>
                <option value="">{t('全局默认', 'Global default')}</option>{options}
              </select>
            </label>
            <label>{t('保留时长', 'Retention period')}
              <select className="hist-input" value={setting} onChange={e => { setSelector(e.target.value); setCustom(String(previous ?? '')); setPolicyConfirmed(false) }}>
                {selected && <option value="inherit">{t('跟随全局', 'Inherit')} · {format(policy.globalSeconds)}</option>}
                {retentionPresets.map(n => <option value={n} key={n}>{format(n)}</option>)}
                <option value="custom">{t('自定义秒数', 'Custom seconds')}</option>
              </select>
            </label>
            {setting === 'custom' && <label>{t('秒数，0 为永久', 'Seconds, 0 for forever')}
              <input className="hist-input" type="number" step="1" min="0" value={input} onChange={e => { setSelector('custom'); setCustom(e.target.value); setPolicyConfirmed(false) }}/>
            </label>}
            <button type="button" className="btn primary" disabled={!edited || !policyConfirmed} onClick={save}>
              {busy === 'policy' ? t('保存中…', 'Saving…') : t('保存策略', 'Save policy')}
            </button>
          </div>
          {!valid && <p role="alert" className="db-clean-error">{t('请输入非负整数秒。', 'Enter whole seconds, zero or more.')}</p>}
          {edited && <label className="db-clean-agree">
            <input type="checkbox" checked={policyConfirmed} onChange={e => setPolicyConfirmed(e.target.checked)}/>
            <span>{format(previous ?? policy.globalSeconds)} → {format(seconds ?? policy.globalSeconds)} · {selected
              ? t('确认在下次清理时按此策略删除过期数据。', 'Apply this policy on the next cleanup.')
              : t('确认保存并立即清理过期历史，包含有独立策略的设备。', 'Save and remove expired data now, including devices with their own policies.')}
              {' '}{t('删除无法撤销。', 'Deletion is irreversible.')}</span>
          </label>}
        </fieldset>
        <p>{t('策略重启后保留。独立策略优先于全局，暂停设备仍执行清理。锁定的实验始终受保护。', 'Policies persist across restarts. Device overrides take priority, including for paused devices. Locked experiments are protected.')}</p>
      </>}
      {status('policy')}
    </section>

    <section className="db-section">
      <header><h3>{t('按时段清理历史', 'Delete a history interval')}</h3>
        <button type="button" className="btn" disabled={disabled || !canPreview} onClick={() => {
          clear()
          setMessage({ kind: 'preview', text: t('已保留设备和时段。请核对原始长表文件，再重新预览清理范围。', 'Selection preserved. Check the raw long-table export, then preview removal again.') })
          onExport(scope)
        }}>{t('先导出', 'Export first')}</button>
      </header>
      <p>{t('包含开始时间，不含结束时间。仅删除历史采样，保留设备配置、当前读数和锁定的实验。', 'Includes the start and excludes the end. Device settings, live readings and locked experiments are preserved.')}</p>
      <fieldset disabled={disabled}>
        <div className="db-clean-fields">
          <label>{t('选择设备', 'Choose device')}
            <select className="hist-input" value={deviceIds.length ? device : ''} onChange={e => { setDevice(e.target.value); clear() }}>
              <option value="" disabled>{t('请选择设备', 'Select a device')}</option>
              {available.length > 1 && <option value="all">{t('所有当前设备', 'All current devices')} · {available.length}</option>}
              {options}
              {archived.length > 0 && <optgroup label={t('仅剩历史', 'Archived')}>
                {archived.map(d => <option key={d.id} value={d.id}>{deviceLabel(d)}</option>)}
              </optgroup>}
            </select>
          </label>
          <label>{t('开始 · 北京时间', 'Start · UTC+8')}
            <input className="hist-input" type="datetime-local" step="0.001" value={range.start} onChange={e => { clear(); setRange({ ...range, start: e.target.value }) }}/>
          </label>
          <label>{t('结束 · 不含此刻', 'End · exclusive')}
            <input className="hist-input" type="datetime-local" step="0.001" value={range.end} onChange={e => { clear(); setRange({ ...range, end: e.target.value }) }}/>
          </label>
          <button type="button" className="btn" disabled={!canPreview} onClick={inspect}>
            {busy === 'preview' ? t('统计中…', 'Counting…') : t('预览清理范围', 'Preview removal')}
          </button>
        </div>
        {!validTime && <p className="db-clean-error">{t('开始时间必须早于结束时间。', 'Start must precede end.')}</p>}
        {preview && canPreview && <div className="db-clean-preview">
          <p>{chinaTime(preview.startMs, true)} → {chinaTime(preview.endMs, true)} UTC+8</p>
          <div className="db-clean-figures" role="status">
            <span>{t('范围内采样', 'Rows in range')} <strong>{(preview.affectedRows + preview.protectedRows).toLocaleString()}</strong></span>
            <span>{t('锁定保护', 'Protected')} <strong>{preview.protectedRows.toLocaleString()}</strong></span>
            <span>{t('将删除', 'To delete')} <strong className={preview.affectedRows ? 'db-clean-error' : ''}>{preview.affectedRows.toLocaleString()}</strong></span>
          </div>
          {preview.affectedRows > 0 && <>
            <label className="db-clean-agree">
              <input type="checkbox" checked={confirmed} onChange={e => setConfirmed(e.target.checked)}/>
              {t(`已核对 ${preview.deviceIds.length} 台设备的时段和行数，了解删除无法撤销。`, `I checked the interval and row count for ${preview.deviceIds.length} device(s). Deletion cannot be undone.`)}
            </label>
            <button type="button" className="btn danger" disabled={!confirmed} onClick={remove}>
              {t('确认删除', 'Confirm deletion of')} {preview.affectedRows.toLocaleString()} {t('行', 'rows')}
            </button>
          </>}
        </div>}
      </fieldset>
      {busy === 'execute' && <p role="status">{t('正在清理，请等待结果…', 'Removing rows…')}</p>}
      {status('preview', 'execute')}
    </section>

    <section className="db-section">
      <header><h3>{t('数据库空间整理', 'Database space maintenance')}</h3>
        <button type="button" className="btn" disabled={disabled} onClick={checkpoint}>
          {busy === 'checkpoint' ? t('整理中…', 'Working…') : t('整理空间', 'Reclaim space')}
        </button>
      </header>
      <p>{t('将日志写回历史库，回收可复用的数据块。文件大小可能保持不变，建议在采集负载低时执行。', 'Checkpoint the history database to reclaim reusable blocks. File size may stay unchanged. Run during low activity.')}</p>
      {status('checkpoint')}
    </section>
  </div>
}
