import { useState } from 'react'
import { createPortal } from 'react-dom'
import type { DatabaseDevice } from './DatabaseView'
import { chinaInput, parseChina, chinaTime, coverageUrl, databaseJson, deviceLabel, experimentsUrl, useDatabase,
  type Coverage, type Experiment, type WindowRange } from './database-utils'
import './database.css'

interface Props {
  english: boolean
  devices: DatabaseDevice[]
  item?: Experiment
  initial?: WindowRange
  onClose: () => void
  onSave: (item: Experiment) => void
}

export default function ExperimentEditor({ english, devices, item, initial, onClose, onSave }: Props) {
  const t = (zh: string, en: string) => english ? en : zh
  const [objectId, select] = useState(item?.objectId ?? initial?.objectId ?? devices[0]?.id ?? 0)
  const [title, name] = useState(item?.title ?? '')
  const [notes, note] = useState(item?.notes ?? '')
  const [locked, protect] = useState(item?.locked ?? true)
  const [start, from] = useState(() => chinaInput(item?.startMs ?? initial?.startMs ?? Date.now() - 3600_000))
  const [end, to] = useState(() => chinaInput(item?.endMs ?? initial?.endMs ?? Date.now()))
  const [busy, pending] = useState(false)
  const [error, fail] = useState('')
  const startMs = parseChina(start), endMs = parseChina(end)
  const range = { objectId, startMs, endMs }
  const valid = objectId > 0 && endMs > startMs && endMs <= Date.now() + 1
  const coverage = useDatabase<Coverage>(valid && !item ? coverageUrl(range) : null)
  async function save() {
    if (busy || !title.trim() || (!valid && !item)) return
    pending(true); fail('')
    try {
      const data = await databaseJson<Experiment>(item ? experimentsUrl + '/' + item.id : experimentsUrl,
        item ? 'PUT' : 'POST', { title, notes, locked, ...(item ? { revision: item.revision } : range) })
      onSave(data)
    } catch (e) { fail((e as Error).message); pending(false) }
  }
  return createPortal(<div className="modal-mask">
    <form className="modal dm-editor" role="dialog" aria-modal="true" aria-labelledby="experiment-heading"
      onSubmit={event => { event.preventDefault(); void save() }}>
      <div className="modal-head"><b id="experiment-heading">{item ? t('编辑实验','Edit experiment') : t('存为实验','Save experiment')}</b>
        <button type="button" className="modal-close" disabled={busy} onClick={onClose} aria-label={t('关闭','Close')}>×</button></div>
      <fieldset disabled={busy}>
        <label>{t('实验名称','Experiment name')}
          <input autoFocus required maxLength={160} placeholder={t('例如，低频启动测试','e.g. Low-frequency start')} value={title} onChange={e => name(e.target.value)} /></label>
        {item ? <p>{item.deviceName} · #{item.objectId} · {item.connection}<br />{chinaTime(item.startMs, true)} → {chinaTime(item.endMs, true)} UTC+8</p> : <>
          <label>{t('设备 · 所有点位','Device · all points')}<select value={objectId} onChange={e => select(Number(e.target.value))}>
            {devices.map(d => <option key={d.id} value={d.id}>{deviceLabel(d)}</option>)}</select></label>
          <div className="dm-grid-2">
            <label>{t('开始 · 北京时间','Start · UTC+8')}<input required type="datetime-local" step=".001" value={start} onChange={e => from(e.target.value)} /></label>
            <label>{t('结束 · 不含此刻','End · exclusive')}<input required type="datetime-local" step=".001" value={end} onChange={e => to(e.target.value)} /></label>
          </div>
          <p>{!valid ? t('请选择已结束的时间段。','Choose an interval in the past.') : coverage.error ??
            (coverage.value ? coverage.value.count.toLocaleString() + t(' 条已入库记录 · 超过 60 秒的空档 ',' persisted rows · gaps over 60s ') + coverage.value.gapCount : '…')}</p>
        </>}
        <label>{t('实验备注','Notes')}<textarea maxLength={16000} rows={4} value={notes} onChange={e => note(e.target.value)}
          placeholder={t('工况、设定值、固件版本、观察结果…','Conditions, setpoints, firmware, observations…')} /></label>
        <label className="checkbox-row"><input type="checkbox" checked={locked} onChange={e => protect(e.target.checked)} />{t('锁定实验数据','Protect experiment data')}</label>
        <p className={locked ? '' : 'dm-warning'}>{locked ? t('自动和手动清理都会跳过这段数据。实验引用原始历史，迁移前请备份。','Automatic and manual cleanup skip this range. Back up history before migration.') :
          t('未锁定时，保留策略或手动清理可能随时删除这段数据。','Unlocked samples can be removed by retention or manual cleanup at any time.')}</p>
        {error && <div className="write-msg error" role="alert">{error}</div>}
        <div className="modal-actions"><button type="button" className="btn" onClick={onClose}>{t('取消','Cancel')}</button>
          <button type="submit" className="btn primary" disabled={(!item && !valid) || !title.trim()}>{busy ? '…' : t('保存','Save')}</button></div>
      </fieldset>
    </form>
  </div>, document.body)
}
