import { useCallback, useEffect, useRef, useState } from 'react'
import { ConfigBackupSettings } from './ConfigBackupSettings'
import { bytes, chinaTime } from './database-utils'
import './database-backups.css'

type Plan = { frequency: 'off' | 'daily' | 'weekly'; day: number; time: string; next: number | null; error?: string }
type Entry = {
  id: string; kind: 'history' | 'project'; origin: 'manual' | 'automatic' | 'rollback'; createdAt: string
  samples: number; devices: number; points: number; experiments: number; bytes: number
}
type State = {
  directory: string; entries: Entry[]; invalid: string[]; busy: boolean; schedule: Plan
  pending: { id: string } | null; last: { at: string; error?: string; rollback?: string } | null
}

async function request(path = '', body?: object) {
  const response = await fetch('/api/database/backups' + path, {
    method: body ? 'POST' : 'GET', cache: 'no-store',
    headers: { 'X-ProbeStation-Backup': '1', ...(body ? { 'Content-Type': 'application/json' } : {}) },
    body: body && JSON.stringify(body),
  })
  const result = await response.json()
  if (!response.ok) throw new Error(result.message || result.error || 'HTTP ' + response.status)
  return result
}

export function DatabaseBackups({ english }: { english: boolean }) {
  const t = (cn: string, en: string) => english ? en : cn
  const [state, setState] = useState<State>()
  const [draft, setDraft] = useState<Plan>()
  const [preview, setPreview] = useState<{ id: string; token: string; locks: { count: number } }>()
  const [confirmed, setConfirmed] = useState(false)
  const [acceptLocked, setAcceptLocked] = useState(false)
  const [working, setWorking] = useState('')
  const [notice, setNotice] = useState('')
  const [error, setError] = useState('')
  const serial = useRef(0)
  const reload = useCallback(async () => {
    const key = ++serial.current
    try {
      const next: State = await request()
      if (key === serial.current) setState(next)
    } catch (e) { if (key === serial.current) setError(String(e)) }
  }, [])
  useEffect(() => { void reload(); return () => { ++serial.current } }, [reload])
  useEffect(() => {
    if (!state?.busy || working) return
    const timer = setTimeout(() => { void reload() }, 3000)
    return () => clearTimeout(timer)
  }, [state, working, reload])

  const busy = !!working || !!state?.busy
  const stamp = (value: string | number) => chinaTime(new Date(value).getTime())
  const plan = draft ?? state?.schedule
  const weekdays = english ? ['Sun','Mon','Tue','Wed','Thu','Fri','Sat'] : ['周日','周一','周二','周三','周四','周五','周六']
  const kinds = { project: t('整个工程', 'Project'), history: t('历史数据库', 'History') }
  const origins = { manual: t('手动', 'Manual'), automatic: t('自动', 'Automatic'), rollback: t('恢复前副本', 'Before restore') }

  async function act(path: string, body: object, title: string, success = '') {
    setWorking(title)
    setError('')
    setNotice('')
    try {
      if (path) {
        if (path !== '/open') { setPreview(undefined); setConfirmed(false); setAcceptLocked(false) }
        const response = await request(path, body)
        if (path === '/verify') setPreview(response)
        if (path === '/schedule') setDraft(undefined)
        setNotice(success)
      }
    } catch (e) { setError(e instanceof Error ? e.message : String(e)) }
    finally { await reload(); setWorking('') }
  }

  const refresh = <button type="button" className="btn" disabled={!!working} onClick={() => void act('', {}, t('正在刷新…', 'Refreshing…'))}>{t('刷新', 'Refresh')}</button>
  const open = (id?: string) => <button type="button" className="btn" disabled={!!working} onClick={() => void act('/open', { id }, t('正在打开…', 'Opening…'))}>{id ? t('打开', 'Open') : t('打开备份目录', 'Open backup folder')}</button>
  const create = (kind: Entry['kind']) => <button type="button" className={kind === 'project' ? 'btn primary' : 'btn'} disabled={busy}
    onClick={() => void act('/create', { kind }, t('正在备份…', 'Backing up…'), t('备份已保存。', 'Backup saved.'))}>
    {kind === 'project' ? t('一键备份整个工程', 'Back up project') : t('备份历史库', 'Back up history')}</button>

  return <div className="db-backups">
    <section className="db-section">
      <div className="dbb-line">
        <div><strong>{t('备份与恢复', 'Backup and restore')}</strong>
          <p>{t('历史库包含全部采样、实验记录和保留策略。整个工程另含设备、看板、告警及点表版本。', 'History includes all samples, experiments and retention policy. Project backups also include devices, dashboards, alarms and point revisions.')}</p>
          <p>{t('网络设置、固件、日志、密钥和写入回执留在本机。', 'Network settings, firmware, logs, credentials and write receipts stay local.')}</p>
        </div>
        <div className="dbb-tools">{state ? <>{create('history')}{create('project')}</> : refresh}</div>
      </div>
      {error && <p className="dbb-error" role="alert">{error}</p>}
      {(busy || notice) && <p className="dbb-notice" role="status">{working || (state?.busy ? t('备份任务运行中…', 'Backup task in progress…') : notice)}</p>}
      {state?.pending ? <div className="dbb-line dbb-note">
        <div><strong>{t('已安排恢复', 'Restore scheduled')} · {state.pending.id.slice(0, 12)}</strong>
          <p>{t('请保存工作并重启后台服务。启动时会复核备份、保留当前工程副本，再切换数据库。', 'Save your work and restart the service. Startup rechecks the archive and saves a copy of the current project before switching databases.')}</p></div>
        <button type="button" className="btn" disabled={busy} onClick={() => void act('/cancel', { id: state.pending!.id }, t('正在取消…', 'Cancelling…'), t('已取消恢复。', 'Restore cancelled.'))}>{t('取消恢复', 'Cancel restore')}</button>
      </div> : state?.last && <p className={state.last.error ? 'dbb-error' : 'dbb-notice'}>{stamp(state.last.at)} · {state.last.error || t('恢复完成。恢复前副本', 'Restored. Previous copy')} {state.last.rollback?.slice(0, 12)}</p>}
      {state && plan && <div className="dbb-line dbb-schedule">
        <div><strong>{t('自动备份整个工程', 'Automatic project backups')}</strong>
          <p>{t('按北京时间（UTC+8）运行，错过时在下次启动补备。', 'Beijing time (UTC+8). Missed runs resume at startup.')}</p>
          {state.schedule.next && <p>{t('下次备份', 'Next backup')} · {stamp(state.schedule.next)}</p>}
          {state.schedule.error && <p className="dbb-error">{state.schedule.error}</p>}</div>
        <div className="dbb-tools">
          <select aria-label={t('备份频率', 'Frequency')} value={plan.frequency} disabled={busy} onChange={e => setDraft({ ...plan, frequency: e.target.value as Plan['frequency'] })}>
            <option value="off">{t('关闭', 'Off')}</option><option value="daily">{t('每天', 'Daily')}</option><option value="weekly">{t('每周', 'Weekly')}</option>
          </select>
          {plan.frequency === 'weekly' && <select aria-label={t('星期', 'Weekday')} value={plan.day} disabled={busy} onChange={e => setDraft({ ...plan, day: Number(e.target.value) })}>
            {weekdays.map((name, day) => <option value={day} key={day}>{name}</option>)}
          </select>}
          {plan.frequency !== 'off' && <input aria-label={t('备份时间', 'Backup time')} type="time" value={plan.time} disabled={busy} onChange={e => setDraft({ ...plan, time: e.target.value })}/>}
          <button type="button" className="btn" disabled={busy || !draft || !plan.time} onClick={() => void act('/schedule', plan, t('正在保存…', 'Saving…'), t('备份计划已保存。', 'Schedule saved.'))}>{t('保存计划', 'Save schedule')}</button>
        </div>
      </div>}
    </section>
    {state && <section className="db-section">
      <div className="dbb-line"><div><strong>{t('本机备份', 'Local backups')} · {state.entries.length}</strong> · UTC+8<p className="dbb-path">{state.directory}</p></div>
        <div className="dbb-tools">{open()}{refresh}</div></div>
      <p>{t('迁移到另一台电脑时，将完整工程的整个编号文件夹复制到目标电脑的备份目录，刷新后核对编号并校验。请只恢复可信来源。', 'To migrate, copy the whole numbered project folder into the other computer’s backup directory. Refresh, compare the ID and verify. Restore only trusted backups.')}</p>
      {!!state.invalid.length && <p className="dbb-error" role="alert">{t('备份不完整或不受支持', 'Incomplete or unsupported backups')} · {state.invalid.map(id => id.slice(0, 12)).join(', ')}</p>}
      {!state.entries.length && <p className="dbb-empty">{t('暂无备份', 'No local backups yet')}</p>}
      {state.entries.map(item => <div className="dbb-item" key={item.id}>
        <div className="dbb-line"><div>
          <strong>{kinds[item.kind]}</strong> · {origins[item.origin]} · {stamp(item.createdAt)}
          <p>{bytes(item.bytes)} · {item.samples.toLocaleString()} {t('条采样', 'samples')} · {item.experiments} {t('项实验', 'experiments')} · {item.devices} {t('台设备', 'devices')} · {item.points} {t('个点位', 'points')}</p>
          <code title={item.id}>{item.id.slice(0, 12)}</code>
        </div><div className="dbb-tools">{open(item.id)}
          <button type="button" className="btn" disabled={busy} onClick={() => void act('/verify', { id: item.id }, t('正在校验…', 'Verifying…'))}>{t('校验与恢复', 'Verify and restore')}</button>
        </div></div>
        {preview?.id === item.id && <div className="dbb-note">
          <strong>{t('文件校验通过', 'File checks passed')}</strong>
          <p className="dbb-path">SHA-256 · {item.id}</p>
          <p>{item.kind === 'project'
            ? t('恢复将替换当前配置和历史库。设备恢复后保持暂停，请核对连接参数并手动启用。', 'Replaces the current configuration and history. Verify connections before enabling restored devices manually.')
            : t('恢复将替换历史库、实验记录和保留策略。当前配置不变。', 'Replaces history, experiments and retention policy. Current configuration stays in place.')}</p>
          <p>{t('下次重启时生效。切换前将完整备份当前工程，请确保磁盘空间充足。恢复后仍会按保留策略清理过期数据。', 'Applies on restart. Allow space for the new database and a full copy of the current project. Retention rules still apply after restore.')}</p>
          {!!preview.locks.count && <div className="dbb-tools">
            <label><input type="checkbox" checked={acceptLocked} disabled={busy || !!state.pending} onChange={e => setAcceptLocked(e.target.checked)} />
              {t('我确认当前 ' + preview.locks.count + ' 项锁定实验会保留在恢复前副本中，不会合并到新库。', 'I understand the ' + preview.locks.count + ' locked experiments stay in the pre-restore copy and will not be merged.')}</label>
          </div>}
          <div className="dbb-tools">
            <label><input type="checkbox" checked={confirmed} disabled={busy || !!state.pending} onChange={e => setConfirmed(e.target.checked)} /> {t('已核对备份来源及替换范围', 'I checked the source and replacement scope')}</label>
            <button type="button" className="btn" disabled={busy} onClick={() => setPreview(undefined)}>{t('关闭', 'Close')}</button>
            <button type="button" className="btn primary" disabled={busy || !confirmed || !!state.pending || (!!preview.locks.count && !acceptLocked)}
              onClick={() => void act('/restore', { id: item.id, token: preview.token, confirmed, acceptLocked }, t('正在复核…', 'Rechecking…'), t('已安排下次重启时恢复。', 'Restore scheduled for the next restart.'))}>
              {t('下次重启时恢复', 'Restore on restart')}</button>
          </div>
        </div>}
      </div>)}
    </section>}
    <section className="db-section"><ConfigBackupSettings lang={english ? 'en' : 'zh'} /></section>
  </div>
}
