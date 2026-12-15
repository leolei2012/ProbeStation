import { useCallback, useEffect, useMemo, useState } from 'react'
import { showOperationNotice } from './OperationNotifications'
import { PersistenceStatus } from './PersistenceStatus'
import { DatabaseBackups } from './DatabaseBackups'
import { DatabaseCleanup } from './DatabaseCleanup'
import { DatabaseExport } from './DatabaseExport'
import { DatabaseExperiments } from './DatabaseExperiments'
import ExperimentEditor from './ExperimentEditor'
import { bytes, chinaTime, chinaInput, parseChina, elapsed, coverageUrl, useDatabase,
  type WindowRange, type Coverage, type ExportSeed } from './database-utils'
import './database.css'

export interface DatabaseDevice {
  id: number
  name: string
  ip: string
  port: number
  transport: string
  serialPath: string | null
  archived?: boolean
  dataRetainSeconds?: number | null
  pollIntervalMs?: number
}

interface DeviceStats {
  id: number; count: number; firstMs: number; lastMs: number; recent: number
  retainSeconds: number | null; archived: boolean
}
interface Overview {
  now: number; freeBytes: number | null; bytes: number | null; deltaBytes: number | null; baselineMs: number | null
  retention: number; devices: DeviceStats[]
}
type Actions = { english: boolean; onExport: (seed: ExportSeed) => void; onExperiment: (range: WindowRange) => void }
const DAY = 86400000
function duration(seconds: number, english: boolean) {
  if (!seconds) return english ? 'Keep forever' : '永久'
  if (!(seconds % 86400)) return seconds / 86400 + (english ? ' days' : ' 天')
  if (!(seconds % 3600)) return seconds / 3600 + (english ? ' h' : ' 小时')
  return seconds + ' s'
}
function CoveragePanel({ device, row, english, onExport, onExperiment }: Actions & { device: DatabaseDevice; row: DeviceStats }) {
  const t = (zh: string, en: string) => english ? en : zh
  const [start, from] = useState(() => chinaInput(Math.max(row.firstMs, row.lastMs + 1 - DAY)))
  const [end, to] = useState(() => chinaInput(row.lastMs + 1))
  const [gap, threshold] = useState(String(Math.max(10, Math.ceil(3 * (device.pollIntervalMs ?? 1000) / 1000))))
  const [page, go] = useState(0)
  const range = { objectId: device.id, startMs: parseChina(start), endMs: parseChina(end) }
  const valid = range.endMs > range.startMs && Number(gap) > 0 && Number.isSafeInteger(+gap * 1000)
  const { value, error } = useDatabase<Coverage>(valid ? coverageUrl(range, +gap * 1000, page) : null)
  return <div className="dm-check">
    <div className="dm-row">
      <label>{t('开始 · 北京时间','Start · UTC+8')}<input className="hist-input" type="datetime-local" step=".001" value={start} onChange={e => { from(e.target.value); go(0) }} /></label>
      <label>{t('结束 · 不含此刻','End · exclusive')}<input className="hist-input" type="datetime-local" step=".001" value={end} onChange={e => { to(e.target.value); go(0) }} /></label>
      <label>{t('空档超过（秒）','Gap over (s)')}<input className="hist-input" type="number" min={.001} step="any" value={gap} onChange={e => { threshold(e.target.value); go(0) }} /></label>
      <button className="btn btn-sm" onClick={() => { from(chinaInput(row.firstMs)); to(chinaInput(row.lastMs + 1)); go(0) }}>{t('全部时段','Full range')}</button>
      <button className="btn btn-sm" disabled={!value?.count} onClick={() => onExperiment(range)}>{t('存为实验','Save experiment')}</button>
      <button className="btn btn-sm" disabled={!value?.count} onClick={() => onExport({deviceIds:[device.id], startMs: range.startMs, endMs:range.endMs})}>{t('导出时段','Export range')}</button>
    </div>
    {!value ? <p>{!valid ? t('请检查时间和间隔','Check range and threshold') : error || t('正在检查…','Checking…')}</p> : <>
      <div className="dm-strip" aria-label={t('按等长时段统计的记录数','Rows per equal time interval')}>
        {value.bars.map((n,i) => <i key={i} title={chinaTime(range.startMs + (range.endMs-range.startMs)*i/24, true) + ' · ' + n.toLocaleString()}
          style={n ? { opacity: .35 + .65 * n / Math.max(...value.bars) } : { background:'var(--border-2)' }} />)}
      </div>
      <b>{value.count.toLocaleString()} {t('条记录','rows')}　{value.gapCount} {t('处空档','gaps')}</b>
      <span className="dm-muted">　{chinaTime(value.firstMs,true)} → {chinaTime(value.lastMs,true)}</span>
      <p className="dm-muted">{t('色块深浅表示每段记录数。按设备任一点位有记录统计，停采也会形成空档，单个点位仍可能缺数。','Darker bins show more rows. Any point counts as activity. Pauses create gaps and individual points can still be missing.')}</p>
      <div className="dm-gaps">{value.gaps.map(g => <div key={g.startMs}>{chinaTime(g.startMs,true)} → {chinaTime(g.endMs,true)}　<b>{elapsed(g.endMs - g.startMs,true)}</b></div>)}</div>
      {(page > 0 || value.gapCount > 100) && <div className="dm-row">
        <button className="btn btn-sm" disabled={!page} onClick={() => go(page - 1)}>←</button>
        {page + 1} / {Math.ceil(value.gapCount/100)}
        <button className="btn btn-sm" disabled={(page + 1)*100 >= value.gapCount} onClick={() => go(page + 1)}>→</button></div>}
    </>}
  </div>
}

function OverviewPanel({ stats, devices, ...actions }: Actions & { stats: Overview; devices: DatabaseDevice[] }) {
  const { english } = actions
  const t = (zh: string, en: string) => english ? en : zh
  const [detail, expand] = useState<number>()
  const [search, filter] = useState('')
  const count = stats.devices.reduce((s, d) => s + d.count, 0)
  const recent = stats.devices.reduce((s, d) => s + d.recent, 0)
  const today = stats.deltaBytes
  const map = new Map(devices.map(d => [d.id, d]))
  const rows = stats.devices.filter(row => {
    const d = map.get(row.id)
    return d && [d.name, d.id, d.serialPath, d.ip].join(' ').toLowerCase().includes(search.trim().toLowerCase())
  })
  return <>
    <div className="dm-metrics">
      {[
        [t('历史库占用','History size'), bytes(stats.bytes), 'DuckDB + WAL'],
        [t('磁盘可用','Disk available'), bytes(stats.freeBytes), t('历史库所在磁盘','History volume')],
        [t('近 24 小时净增长','24 h net growth'), today == null ? '—' : (today > 0 ? '+' : '') + bytes(today),
          stats.baselineMs == null ? t('等待满 24 小时的基线','Waiting for a 24 h baseline') : 'Δ ' + chinaTime(stats.baselineMs)],
        [t('记录总数','Stored rows'), count.toLocaleString(), '24 h　+' + recent.toLocaleString() + t(' 条',' rows')],
      ].map(([name, value, sub]) => <div key={name}><span>{name}</span><strong>{value}</strong><small>{sub}</small></div>)}
    </div>
    <div className="dm-row dm-title">
      <b>{t('设备存储','Devices')} · {rows.length}</b><span className="dm-muted">{t('按原始寄存器记录数统计 · 北京时间','Raw word counts · UTC+8')}</span>
      <input className="hist-input" type="search" value={search} placeholder={t('搜索名称、ID、地址','Name, ID or host')} onChange={e => filter(e.target.value)} />
    </div>
    <div className="dm-box">
      <div className="dm-device dm-muted">{[t('设备','Device'),t('记录数 / 占比','Rows / share'), t('最早 → 最近','First → latest'), t('保留时间','Retention'), ''].map(x => <span key={x}>{x}</span>)}</div>
      {rows.map(row => {
        const device = map.get(row.id)!
        const share = count ? row.count / count * 100 : 0
        return <div key={row.id} className="dm-device-wrap">
          <div className="dm-device">
            <div><b>{device.name}</b><small>#{device.id} · {row.archived ? t('仅历史','Archived') : device.transport === 'rtu' ? 'RTU · ' + device.serialPath : 'TCP · ' + device.ip + ':' + device.port}</small></div>
            <div><b>{row.count.toLocaleString()}</b>　{share.toFixed(1)}%<div className="dm-share"><i style={{width: share + '%'}} /></div></div>
            <div>{row.count ? <>{chinaTime(row.firstMs)}<small>→ {chinaTime(row.lastMs)}</small></> : '—'}</div>
            <div>{duration(row.retainSeconds ?? stats.retention, english)}<small>{row.retainSeconds == null ? t('跟随全局','Global') : t('独立','Custom')}</small></div>
            <div className="dm-row">
              <button className="btn btn-sm" disabled={!row.count} aria-expanded={detail===row.id} onClick={() => expand(detail===row.id ? undefined : row.id)}>{detail===row.id ? t('收起','Close') : t('检查空档','Gaps')}</button>
              <button className="btn btn-sm" disabled={!row.count} onClick={() => actions.onExport({ deviceIds:[device.id],startMs:row.firstMs,endMs:row.lastMs+1 })}>{t('导出','Export')}</button>
            </div>
          </div>
          {detail===row.id && !!row.count && <CoveragePanel {...actions} device={device} row={row} />}
        </div>
      })}
      {!rows.length && <div className="hist-empty">{t('暂无匹配的设备','No matching devices')}</div>}
    </div>
    <PersistenceStatus objectId={detail ?? null} english={english} />
  </>
}

export default function DatabaseView({ t, devices }: { t: (key: string) => string; devices: DatabaseDevice[] }) {
  const english = t('cancel') === 'Cancel'
  const tabs = english ? ['Storage','Experiments','Export','Retention & cleanup','Backup & restore'] :
    ['存储概览','实验记录','数据导出','保留与清理','备份与恢复']
  const [tab, show] = useState(0)
  const [revision, refresh] = useState(0)
  const [seed, setSeed] = useState<ExportSeed>()
  const [active, keep] = useState<number[]>([])
  const [editor, edit] = useState<WindowRange>()
  const notify = (text: string, ok: boolean) => showOperationNotice({ text, error: !ok }, t('dismiss'))
  const reload = useCallback(() => refresh(n => n + 1), [])
  const overview = useDatabase<Overview>('/api/database/overview', revision)
  const [stats, remember] = useState<Overview>()
  useEffect(() => { if (overview.value) remember(overview.value) }, [overview.value])
  const all = useMemo(() => {
    const rows = stats?.devices ?? []
    const ids = new Set(devices.map(d => d.id))
    return devices.concat(rows.filter(r => r.archived && !ids.has(r.id)).map(r => ({
      id: r.id, name: english ? 'Archived device' : '历史设备', archived: true, serialPath: null, ip: '', transport: '', port: 0,
    })))
  }, [devices, stats, english])
  function open(i: number) {
    show(i)
    if (!active.includes(i)) keep(a => [...a, i])
  }
  const onExport = (next: ExportSeed) => { setSeed(next); open(2) }
  return <div className="dm">
    <div className="dm-row dm-header"><h2>{t('tabDatabase')}</h2>
      <span className="dm-muted">{overview.loading ? '…' : chinaTime(stats?.now) + ' UTC+8'}</span>
      <button className="btn" disabled={overview.loading} onClick={reload}>{t('dbRefresh')}</button>
      <button className="btn primary" onClick={() => open(2)}>{english ? 'Export data' : '导出数据'}</button>
    </div>
    <nav className="dm-tabs">{tabs.map((title,i) => <button key={i} aria-current={tab===i ? 'page' : undefined} onClick={() => open(i)}>{title}</button>)}</nav>
    {overview.error && <div role="alert" className="write-msg error">{overview.error}</div>}
    {tab === 0 && (stats ? <OverviewPanel stats={stats} devices={all} english={english} onExport={onExport} onExperiment={edit} /> :
      overview.loading && <div className="hist-empty">{english ? 'Reading storage…' : '正在读取存储统计…'}</div>)}
    {tab === 1 && <DatabaseExperiments english={english} devices={all} revision={revision} onChanged={reload} onExport={onExport} notify={notify} />}
    {active.includes(2) && <div hidden={tab!==2}><DatabaseExport english={english} devices={all} seed={seed} /></div>}
    {active.includes(3) && <div hidden={tab!==3}><DatabaseCleanup english={english} devices={all} onExport={range => onExport({ ...range, layout: 'long' })} onChanged={reload} /></div>}
    {tab === 4 && <DatabaseBackups english={english} />}
    {editor && <ExperimentEditor initial={editor} devices={all} english={english} onClose={() => edit(undefined)}
      onSave={item => { edit(undefined); reload(); open(1); notify((english ? 'Saved · ' : '已保存实验 · ') + item.title, true) }} />}
  </div>
}
