import { useMemo, useState } from 'react'
import { historyLineStarts, isolatedHistoryPoints, nearestHistorySample, type HistorySeries, type HistorySample } from './history-curve'
import { curveValue, displayNumber, type DisplayRegister, type ValueMode } from './physical-value'
import type { DatabaseDevice } from './DatabaseView'
import ExperimentEditor from './ExperimentEditor'
import { chinaTime, elapsed, coverageUrl, experimentsUrl, useDatabase, databaseJson,
  type Coverage, type Experiment, type ExportSeed } from './database-utils'

type Point = DisplayRegister & { id: number; registerId: number; versionId: number; slaveId: number; alias?: string; functionCode: number; startAddress: number }
type Response = { point: Point; series: HistorySeries[]; sourceSamples: number; displayedSamples: number; downsampled: boolean }
type Line = { item: Experiment; response: Response; color: string }
const label = (p: Point) => [p.alias, 'FC' + p.functionCode, 'S' + p.slaveId, '0x' + p.startAddress.toString(16).toUpperCase(), p.unit, 'v' + p.versionId].filter(Boolean).join(' · ')

function shape(line: Line, mode: ValueMode) {
  const { point, series: [s] } = line.response
  const samples: HistorySample[] = s.samples.map(([ts,raw]) => [ts, curveValue(raw, point, mode)])
  const starts = historyLineStarts(samples, s.gapMs, s.segments)
  const isolated = isolatedHistoryPoints(samples, s.gapMs, s.segments)
  return { ...line, point, samples, starts, isolated }
}

function Plot({ lines, english, mode }: { lines: Line[]; english: boolean; mode: ValueMode }) {
  const [cursor, move] = useState<number>()
  const t = (zh: string, en: string) => english ? en : zh
  const plot = useMemo(() => {
    const shapes = lines.map(l => shape(l, mode))
    const values = shapes.flatMap(l => l.samples.flatMap(s => s[1] == null ? [] : [s[1]]))
    if (!values.length) return
    const duration = Math.max(...lines.map(l => l.item.endMs - l.item.startMs))
    const min = Math.min(...values), max = Math.max(...values)
    const pad = (max - min || Math.abs(max) || 1) * .08
    const x = (ms: number) => ms * 1000 / duration
    const y = (value: number) => 240 * (max + pad - value) / (max - min + 2*pad)
    const paths = shapes.map(l => ({
      ...l,
      path: l.samples.map(([ts,v],i) => v == null ? '' : (l.starts.has(i) ? 'M' : 'L') + x(ts-l.item.startMs).toFixed(2) + ' ' + y(v).toFixed(2)).join(' '),
    }))
    return { paths, x, y, duration, min, max, pad }
  }, [lines, mode])
  if (!plot) return <div className="hist-empty">{t('所选点位没有可绘制的有效样本。','No valid samples for this selection.')}</div>
  const { duration, paths, x, y, min, max, pad } = plot
  return <div className="dm-plot">
    <div className="dm-y">{[0,1,2,3,4].map(i => <span key={i}>{Number((max + pad - i * (max-min+2*pad)/4).toPrecision(5))}</span>)}</div>
    <svg role="img" aria-label={t('按实验经过时间对齐的曲线','Curves by elapsed time')} viewBox="0 0 1000 240" preserveAspectRatio="none"
      onPointerMove={event => { const r = event.currentTarget.getBoundingClientRect(); move(Math.max(0, Math.min(duration, Math.round((event.clientX-r.left)*duration/r.width)))) }}
      onPointerLeave={() => move(undefined)}>
      {[0,1,2,3,4].map(i => <path key={i} d={'M0 ' + 60*i + 'h1000'} stroke="var(--border-1)" vectorEffect="non-scaling-stroke" />)}
      {paths.map(l => <g key={l.item.id}>
        <path d={l.path} stroke={l.color} fill="none" strokeWidth={2} vectorEffect="non-scaling-stroke" />
        {l.isolated.map(([ts,v]) => <circle key={ts} cx={x(ts-l.item.startMs)} cy={y(v)} r={3} fill={l.color} />)}
      </g>)}
      {cursor != null && <path d={'M' + x(cursor) + ' 0v240'} stroke="var(--text-2)" strokeDasharray="4 4" />}
    </svg>
    <div className="dm-x">{[0,1,2,3,4].map(i => <span key={i}>{elapsed(duration*i/4,duration < 4000)}</span>)}</div>
    <div className="dm-legend"><b>{t('经过时间','Elapsed')}　{cursor == null ? t('移动光标查看最近样本','Hover for nearest samples') : elapsed(cursor,true)}</b>
      {paths.map(l => {
        const nearest = cursor != null && cursor < l.item.endMs-l.item.startMs ? nearestHistorySample(l.samples, l.item.startMs+cursor) : undefined
        return <div key={l.item.id}><b style={{color:l.color}}>{l.item.title}</b> · {l.point.alias || label(l.point)}　
          {nearest && <>{chinaTime(nearest[0],true)}　<strong>{nearest[1] == null ? '—' : displayNumber(nearest[1], mode==='physical' ? l.point : undefined)}</strong> </>}
          {mode==='physical' && l.point.unit}　<span className="dm-muted">{l.response.displayedSamples.toLocaleString()} / {l.response.sourceSamples.toLocaleString()}
          {l.response.downsampled && t(' · 已抽样',' · sampled')}{!!l.response.series[0].integrity?.unverified && t(' · 有未验证样本',' · unverified samples')}</span></div>
      })}
    </div>
  </div>
}

function useSignal(item?: Experiment, match?: Point) {
  const url = item ? experimentsUrl + '/' + item.id + '/series' : null
  const {value, error} = useDatabase<{points:Point[]}>(url)
  const [selection, select] = useState<{id:string; version:number}>()
  const options = value?.points ?? []
  const selected = options.find(p => selection?.id === item?.id && p.versionId === selection?.version) ??
    (match && options.find(p => p.slaveId===match.slaveId && p.functionCode===match.functionCode && p.startAddress===match.startAddress)) ?? options[0]
  const data = useDatabase<Response>(url && selected ? url + '?version=' + selected.versionId : null)
  return { item, options, selected, select, data, error: error ?? data.error, loading: !!url && !error && (!value || data.loading) }
}

function Analysis({ item, experiments, english }: { item: Experiment; experiments: Experiment[]; english: boolean }) {
  const t = (zh: string, en: string) => english ? en : zh
  const [compare, setCompare] = useState('')
  const [mode, change] = useState<ValueMode>('physical')
  const other = experiments.find(x => x.id === compare && x.id !== item.id)
  const a = useSignal(item), b = useSignal(other, a.selected)
  const scope = useDatabase<Coverage>(coverageUrl(item))
  const series: Line[] = []
  if (a.data.value) series.push({item, response:a.data.value, color:'var(--dm-a)'})
  if (other && b.data.value) series.push({item:other,response:b.data.value,color:'var(--dm-b)'})
  const different = mode==='physical' && series.length===2 && (a.selected?.unit ?? '') !== (b.selected?.unit ?? '')
  return <section className="dm-check">
    <div className="dm-grid-2">
      <label>{t('对比实验','Compare with')}<select className="hist-input" value={other?.id ?? ''} onChange={e => setCompare(e.target.value)}>
        <option value="">{t('仅查看本次实验','This experiment only')}</option>
        {experiments.filter(x => x.id!==item.id).map(x => <option key={x.id} value={x.id}>{x.title} · #{x.objectId} · {chinaTime(x.startMs)}</option>)}
      </select></label>
      <label>{t('数值','Values')}<select className="hist-input" value={mode} onChange={e => change(e.target.value as ValueMode)}>
        <option value="physical">{t('物理值','Physical')}</option><option value="raw">{t('原始值','Raw')}</option>
      </select></label>
      {[a,b].map((s,i) => s.item && <label key={s.item.id}><strong style={{color:i ? 'var(--dm-b)' : 'var(--dm-a)'}}>{s.item.title}</strong> · #{s.item.objectId}
        <select className="hist-input" disabled={!s.options.length} value={s.selected?.versionId ?? ''} onChange={e => s.select({id:s.item!.id,version:+e.target.value})}>
          {!s.options.length && <option>{s.loading ? '…' : t('无历史点位版本','No historical definitions')}</option>}
          {s.options.map(p => <option key={p.versionId} value={p.versionId}>{label(p)}</option>)}
        </select>
        {s.error && <span className="dm-warning">{s.error}</span>}
      </label>)}
    </div>
    {scope.error || (scope.value && <p className={scope.value.count < item.originalCount ? 'dm-warning' : 'dm-muted'}>
      {t('当前记录','Current rows')} {scope.value.count.toLocaleString()} · {t('保存时','At creation')} {item.originalCount.toLocaleString()} · {scope.value.gapCount} {t('处空档超过 60 秒','gaps over 60s')}</p>)}
    {(a.loading || b.loading) && <div role="status">{t('正在加载曲线…','Loading curves…')}</div>}
    {different && <p>{t('单位不同，分图显示。','Different units use separate plots.')}</p>}
    {different ? series.map(l => <Plot key={l.item.id} lines={[l]} english={english} mode={mode} />) :
      !!series.length && <Plot lines={series} english={english} mode={mode} />}
  </section>
}

interface Props {
  english: boolean; devices: DatabaseDevice[]; revision: number; onChanged: () => void
  onExport: (seed: ExportSeed) => void; notify: (message: string, ok: boolean) => void
}

export function DatabaseExperiments({ english, devices, revision, onChanged, onExport, notify }: Props) {
  const t = (zh: string, en: string) => english ? en : zh
  const { value, error, loading } = useDatabase<Experiment[]>(experimentsUrl, revision)
  const [editing, edit] = useState<Experiment | 'new'>()
  const [selection, open] = useState('')
  const [query, filter] = useState('')
  const [busy, setBusy] = useState(false)
  const items = value?.filter(x => [x.title, x.deviceName, x.connection, x.notes, '#' + x.objectId].join(' ').toLowerCase().includes(query.trim().toLowerCase()))
  async function update(item: Experiment, remove = false) {
    if (busy) return
    const prompt = remove ? t('仅移除实验记录和备注，保留历史采样。','Remove the experiment and notes only, keeping all samples.') :
      t('解锁后，自动和手动清理可删除这段数据。','Unlocking allows retention and manual cleanup to delete this range.')
    if ((remove || item.locked) && !window.confirm(item.title + '\n' + prompt)) return
    setBusy(true)
    try {
      await databaseJson(experimentsUrl + '/' + item.id, remove ? 'DELETE' : 'PUT', remove ? { revision: item.revision } :
        { revision:item.revision, title:item.title, notes:item.notes, locked:!item.locked })
      onChanged()
    } catch (e) { notify((e as Error).message, false) } finally { setBusy(false) }
  }
  return <>
    <div className="dm-row dm-title"><b>{t('实验记录','Experiments')} · {items?.length ?? '—'}</b>
      <span className="dm-muted">{t('北京时间 · 锁定后保留整段设备数据','UTC+8 · lock to protect the entire device interval')}</span>
      <input type="search" className="hist-input" value={query} placeholder={t('搜索实验、设备、备注','Search experiments')} onChange={e => filter(e.target.value)} />
      <button className="btn primary" disabled={!devices.length} onClick={() => edit('new')}>{t('＋ 新建实验','＋ New experiment')}</button>
    </div>
    {loading && <div role="status">…</div>}
    {error && <div className="write-msg error">{error}</div>}
    {!items?.length && !loading && !error && <div className="hist-empty">{query ? t('没有匹配的实验','No matches') :
      t('选择一台设备和测试时段保存实验，也可在历史曲线中点击「存为实验」。','Select a device and interval, or choose Save experiment on a history chart.')}</div>}
    {items?.map(item => <article key={item.id} className="dm-box">
      <div className="dm-record">
        <div className="dm-row"><strong>{item.title}</strong>
          <span className={item.locked ? 'dm-locked' : 'dm-muted'}>{item.locked ? t('已锁定','Protected') : t('未锁定','Unlocked')}</span>
          <span>{elapsed(item.endMs-item.startMs)} · {item.originalCount.toLocaleString()}{t(' 条（保存时）',' rows at creation')}</span></div>
        <div className="dm-muted">{item.deviceName} · #{item.objectId} · {item.connection}　{chinaTime(item.startMs,true)} → {chinaTime(item.endMs,true)}</div>
        {item.notes && <p>{item.notes}</p>}
        <div className="dm-row">
          <button className="btn btn-sm" aria-expanded={selection===item.id} onClick={() => open(selection===item.id ? '' : item.id)}>
            {selection===item.id ? t('收起曲线','Collapse') : t('曲线与对比','View & compare')}</button>
          <button className="btn btn-sm" onClick={() => onExport({deviceIds:[item.objectId],startMs:item.startMs,endMs:item.endMs})}>{t('导出数据','Export')}</button>
          <button className="btn btn-sm" onClick={() => edit(item)}>{t('编辑','Edit')}</button>
          <button className="btn btn-sm" disabled={busy} onClick={() => void update(item)}>{item.locked ? t('解锁','Unlock') : t('锁定','Protect')}</button>
          {!item.locked && <button className="btn btn-sm" disabled={busy} onClick={() => void update(item,true)}>{t('删除记录','Remove')}</button>}
        </div>
      </div>
      {selection===item.id && <Analysis item={item} experiments={value!} english={english} />}
    </article>)}
    {editing && <ExperimentEditor devices={devices} english={english} item={editing==='new' ? undefined : editing} onClose={() => edit(undefined)}
      onSave={() => { edit(undefined); onChanged(); notify(t('实验已保存','Experiment saved'), true) }} />}
  </>
}
