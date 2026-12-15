import { useEffect, useRef, useState } from 'react'
import type { DatabaseExportPreview, DatabaseExportRange, DatabaseExportRequest } from '../../../packages/core/src/database-export'
import type { DatabaseDevice } from './DatabaseView'
import { useExportQueue } from './DatabaseExportQueue'
import { downloadJobUrl, exportApi, exportBusy } from './database-export-jobs'
import { bytes, deviceLabel } from './database-utils'
import { exportDateInput, exportPreset, parseExportDate, type ExportClock, type ExportPreset } from './database-export-time'
import './database-export.css'

type Scope = 'one' | 'some' | 'all'
type Preview = { devices: DatabaseExportPreview[]; fingerprint: string }
type Text = (zh: string, en: string) => string
type Props = {
  devices: DatabaseDevice[]
  english: boolean
  seed?: DatabaseExportRange & { layout?: DatabaseExportRequest['layout'] }
}

const localZone = Intl.DateTimeFormat().resolvedOptions().timeZone || 'UTC'
const count = (n: number) => n.toLocaleString()
const stamp = (ms: number, zone: ExportClock) => exportDateInput(ms, zone).replace('T', ' ')

function deviceTitle(device: DatabaseDevice, text: Text) {
  return deviceLabel(device) + (device.archived ? text(' · 已归档', ' · Archived') : '')
}

function Coverage({ row, request, zone, name, text }: {
  row: DatabaseExportPreview; request: DatabaseExportRequest; zone: ExportClock; name: string; text: Text
}) {
  const { firstMs, lastMs, gapCount, gaps } = row
  const empty = firstMs == null || lastMs == null
  const leading = !empty && firstMs - request.startMs > 60_000
  const trailing = !empty && request.endMs - lastMs > 60_000
  const time = (ms: number) => stamp(ms, zone)
  return <div className="dbx-coverage">
    <div className="dbx-line">
      <strong>{name}</strong>
      <span>{count(row.rawRows)} {text('条原始记录', 'raw rows')}</span>
    </div>
    {empty ? <span className="dbx-note">{request.layout === 'wide' && !row.pointCount
      ? text('该时段无点位定义，可改用原始长表。', 'No definitions in range. Try raw rows.')
      : text('整个时段无记录，将跳过该设备。', 'No records in this range. Device will be skipped.')}</span> :
      <>
        <div className="kv">{request.layout === 'wide' && <>{count(row.pointCount)} {text('个点位版本', 'point versions')} · </>}
          {count(row.timestamps)} {text('个采样时刻', 'timestamps')}</div>
        <div className="dbx-times"><span>{text('首条', 'First')}</span><time>{time(firstMs)}</time>
          <span>{text('末条', 'Last')}</span><time>{time(lastMs)}</time></div>
        {Boolean(leading || trailing || gapCount) && <details className="dbx-note">
          <summary>{text('超过 1 分钟无记录', 'Over one minute between samples')} · {count(gapCount + Number(leading) + Number(trailing))}</summary>
          {leading && <div>{time(request.startMs)} → {time(firstMs)}</div>}
          {gaps.map(gap => <div key={gap.beforeMs}>{time(gap.beforeMs)} → {time(gap.afterMs)}</div>)}
          {trailing && <div>{time(lastMs)} → {time(request.endMs)}</div>}
          {gapCount > gaps.length && <div>{text('仅列出最长的 20 个内部间隔。', 'Showing the 20 largest internal intervals.')}</div>}
          <div className="kv">{text('按设备采样时刻统计，长采样周期也会出现间隔。', 'Long sampling periods also produce gaps.')}</div>
        </details>}
      </>}
  </div>
}

export function DatabaseExport({ devices, english, seed }: Props) {
  const text: Text = (zh, en) => english ? en : zh
  const [scope, setScope] = useState<Scope>(seed && seed.deviceIds.length > 1 ? 'some' : 'one')
  const [selection, setSelection] = useState<number[]>(seed?.deviceIds ?? [])
  const [query, setQuery] = useState('')
  const [zone, setZone] = useState<ExportClock>('beijing')
  const [range, setRange] = useState(() => seed ? { startMs: seed.startMs, endMs: seed.endMs } : exportPreset('hour', 'beijing'))
  const [layoutChoice, setLayout] = useState<DatabaseExportRequest['layout'] | undefined>(seed?.layout)
  const [mode, setMode] = useState<DatabaseExportRequest['valueMode']>('both')
  const [format, setFormat] = useState<DatabaseExportRequest['format']>('csv')
  const [clean, setClean] = useState(true)
  const [preview, setPreview] = useState<(Preview & { key: string }) | null>(null)
  const [failure, setFailure] = useState({ key: '', message: '' })
  const [revision, refresh] = useState(0)
  const tasks = useExportQueue()
  const latestTask = useRef<HTMLElement>(null)
  useEffect(() => {
    if (tasks.jobs[0] && exportBusy(tasks.jobs[0])) latestTask.current?.scrollIntoView?.({ block: 'nearest' })
  }, [tasks.jobs[0]?.id])
  useEffect(() => {
    if (!seed) return
    setRange({ startMs: seed.startMs, endMs: seed.endMs })
    setSelection([...seed.deviceIds])
    setScope(seed.deviceIds.length === 1 ? 'one' : 'some')
    setLayout(seed.layout)
    setMode('both')
    setZone('beijing')
    setQuery('')
    refresh(n => n + 1)
  }, [seed])

  const first = selection[0] ?? devices[0]?.id
  const deviceIds = scope === 'all' ? devices.map(d => d.id) : scope === 'one' ? first ? [first] : [] : selection
  // A deleted device can have raw words without any surviving point definitions.
  const configured = new Set(devices.filter(d => !d.archived).map(d => d.id))
  const layout = layoutChoice ?? (deviceIds.some(id => !configured.has(id)) ? 'long' : 'wide')
  const labels = new Map(devices.map(device => [device.id, deviceTitle(device, text)]))
  const deviceName = (id: number) => labels.get(id) ?? text('归档设备 #', 'Archived device #') + id
  const options = Array.from(new Set([...labels.keys(), ...selection]))
  const request: DatabaseExportRequest = {
    ...range, deviceIds, layout, valueMode: layout === 'long' ? 'raw' : mode, format, clean,
    timeZone: zone === 'beijing' ? 'Asia/Shanghai' : localZone,
  }
  const valid = deviceIds.length > 0 && range.startMs < range.endMs
  const key = valid ? JSON.stringify([range.startMs, range.endMs, deviceIds, layout, revision]) : ''
  useEffect(() => {
    setPreview(null)
    setFailure({ key: '', message: '' })
    if (!key) return
    const controller = new AbortController()
    const timer = window.setTimeout(async () => {
      try {
        const result = await exportApi<Preview>('/preview', request, controller.signal)
        if (!controller.signal.aborted) setPreview({ ...result, key })
      } catch (e) {
        if (!controller.signal.aborted) setFailure({ key, message: (e as Error).message })
      }
    }, 450)
    return () => { window.clearTimeout(timer); controller.abort() }
  }, [key])
  const result = preview?.key === key ? preview : null
  const raw = result?.devices.reduce((sum, d) => sum + d.rawRows, 0) ?? 0
  const outputRows = layout === 'long' ? raw : result?.devices.reduce((sum, d) => sum + d.timestamps, 0) ?? 0
  const presets: [ExportPreset, string][] = [
    ['hour', text('近 1 小时', '1 hour')], ['six', text('近 6 小时', '6 hours')], ['day', text('近 24 小时', '24 hours')],
    ['today', text('今天', 'Today')], ['yesterday', text('昨天', 'Yesterday')], ['week', text('近 7 天', '7 days')],
  ]

  return <div className="dbx">
    <div className="dbx-main">
      <section className="dbx-form">
        <div className="dbx-line">
          <h3>{text('导出范围', 'Export scope')}</h3>
          <div className="seg">
            {(['one', 'some', 'all'] as const).map(value => <button key={value} aria-pressed={scope === value}
              className={scope === value ? 'active' : ''} onClick={() => {
                if (value === 'some' && scope === 'all') setSelection(deviceIds)
                else if (value === 'some' && !selection.length && first) setSelection([first])
                setScope(value)
              }}>{value === 'one' ? text('单台', 'One') : value === 'some' ? text('多选', 'Multiple') : text('全部', 'All')}</button>)}
          </div>
        </div>
        {scope === 'one' && <select aria-label={text('导出设备', 'Export device')} value={first ?? ''} onChange={e => setSelection([Number(e.target.value)])}>
          {options.map(id => <option key={id} value={id}>{deviceName(id)}</option>)}
        </select>}
        {scope === 'some' && <div className="dbx-picker">
          <div className="dbx-picker-head"><input type="search" aria-label={text('筛选设备', 'Filter devices')} placeholder={text('名称、编号或连接地址', 'Name, ID or endpoint')} value={query} onChange={e => setQuery(e.target.value)} />
            <button className="btn btn-ghost" onClick={() => setSelection([])}>{text('清空', 'Clear')} ({selection.length})</button></div>
          <div className="dbx-options">
            {options.filter(id => deviceName(id).toLowerCase().includes(query.trim().toLowerCase())).map(id => <label key={id}>
              <input type="checkbox" checked={selection.includes(id)} onChange={e => setSelection(e.target.checked ? [...selection, id] : selection.filter(x => x !== id))} />
              <span>{deviceName(id)}</span></label>)}
          </div>
        </div>}
        {scope === 'all' && <span className="kv">{text('包含已归档设备', 'Archived devices included')} · {devices.length}</span>}

        <div className="dbx-line dbx-divide">
          <h3>{text('时间范围', 'Time range')}</h3>
          <select aria-label={text('时区', 'Time zone')} value={zone} onChange={e => setZone(e.target.value as ExportClock)}>
            <option value="beijing">{text('北京时间', 'Beijing')} (UTC+8)</option>
            <option value="local">{text('本地时间', 'Local')} · {localZone}</option>
          </select>
        </div>
        <div className="dbx-presets">{presets.map(([id, label]) => <button key={id} className="btn" onClick={() => setRange(exportPreset(id, zone))}>{label}</button>)}</div>
        <div className="dbx-fields">{(['startMs', 'endMs'] as const).map(bound => <label key={bound}>
          {bound === 'startMs' ? text('开始时间（含）', 'Start (inclusive)') : text('结束时间（不含）', 'End (exclusive)')}
          <input type="datetime-local" step="0.001" value={exportDateInput(range[bound], zone)}
            onChange={e => setRange({ ...range, [bound]: parseExportDate(e.target.value, zone) })} />
        </label>)}</div>

        <h3 className="dbx-divide">{text('文件内容', 'File contents')}</h3>
        <div className="dbx-fields">
          <label>{text('数据布局', 'Layout')}
            <select value={layout} onChange={e => setLayout(e.target.value === 'long' ? 'long' : 'wide')}>
              <option value="wide">{text('全部点位 · 宽表', 'All points · wide')}</option>
              <option value="long">{text('全部原始字 · 长表', 'All raw words · long')}</option>
            </select>
          </label>
          <label>{text('文件格式', 'Format')}
            <select value={format} onChange={e => setFormat(e.target.value === 'xlsx' ? 'xlsx' : 'csv')}>
              <option value="csv">CSV (UTF-8)</option><option value="xlsx">Excel (.xlsx)</option>
            </select>
          </label>
        </div>
        {layout === 'wide' ? <>
          <div className="dbx-fields">
            <label>{text('导出数值', 'Values')}
              <select value={mode} onChange={e => setMode(e.target.value as DatabaseExportRequest['valueMode'])}>
                <option value="both">{text('原始值 + 物理值', 'Raw + physical')}</option>
                <option value="raw">{text('原始值', 'Raw')}</option><option value="physical">{text('物理值', 'Physical')}</option>
              </select>
            </label>
            <label className="dbx-toggle"><input type="checkbox" checked={!clean} onChange={e => setClean(!e.target.checked)} />
              {text('附带批次核验状态', 'Include verification status')}</label>
          </div>
          <span className="kv">{text('每个采样时刻一行，按采样时的点位版本分列。无点位定义的记录请用长表。', 'One row per timestamp. Point versions use separate columns. For records without point definitions choose long format.')}</span>
        </> : <span className="kv">{text('每个原始字一行，保留设备、从站、数据区、地址、质量和批次，无需点位定义。', 'One row per raw word, with device, slave, area, address, quality and batch. No definitions required.')}</span>}
      </section>
      <section className="dbx-preview">
        <div className="dbx-line"><h3>{text('导出预览', 'Preview')}</h3>
          <button className="btn btn-ghost" disabled={!valid} onClick={() => refresh(n => n + 1)}>{text('刷新预览', 'Refresh')}</button>
        </div>
        <div aria-live="polite">
          {!valid ? <span className="dbx-note">{!deviceIds.length ? text('请选择设备。', 'Select a device.') : text('请选择有效时间，结束时间须晚于开始时间。', 'End must follow start.')}</span>
            : failure.key === key ? <span className="dbx-error">{failure.message}</span>
              : result ? <div className="dbx-result">
                <strong>{count(outputRows)}</strong> {text('行数据', 'data rows')}
                <div className="kv">{count(raw)} {text('条原始记录', 'raw rows')} · {count(result.devices.filter(d => d.rawRows).length)} / {deviceIds.length} {text('台设备有数据', 'devices with data')}</div>
              </div> : <span className="kv">{text('正在统计数据…', 'Checking records…')}</span>}
        </div>
        {result && <div className="dbx-coverage-list">{result.devices.map(row =>
          <Coverage key={row.deviceId} row={row} request={request} name={deviceName(row.deviceId)} zone={zone} text={text} />)}</div>}
        <span className="kv">{deviceIds.length > 1 && text('每台设备一个文件，合并为 ZIP。', 'One file per device in a ZIP. ')}
          {text('预览为估算，实际数量以各设备导出快照为准。', 'Estimates may differ from each device’s export snapshot.')}</span>
        <button className="btn primary" disabled={!raw || !result || tasks.starting || tasks.running || failure.key === key}
          onClick={() => result && void tasks.start(request, result.fingerprint)}>
          {tasks.starting ? text('正在启动…', 'Starting…') : tasks.running ? text('后台导出中…', 'Exporting…') : text('开始导出', 'Start export')}
        </button>
        {tasks.error && <div className="dbx-error" role="alert">{tasks.error}</div>}
      </section>
    </div>
    {tasks.retrying && <div className="dbx-note">{text('连接中断，正在重试查询导出进度。', 'Retrying the job status connection.')}</div>}
    {tasks.jobs.map((job, index) => {
      const ready = job.status === 'done'
      const done = job.devices.filter(d => d.done).length
      const current = job.devices.find(d => !d.done)
      const completed = job.devices.reduce((sum, d) => sum + d.exportedRawRows, 0)
      return <section className="dbx-task" key={job.id} ref={index === 0 ? latestTask : null}>
        <div className="dbx-line">
          <strong role="status">{ready ? text('导出完成', 'Ready') : job.status === 'packing' ? text('正在打包', 'Packing')
            : job.status === 'running' ? text('正在导出', 'Exporting') : job.status === 'cancelled' ? text('已取消', 'Cancelled') : text('导出失败', 'Failed')}
            {' · '}{job.request.format.toUpperCase()}{' · '}{done}/{job.devices.length} {text('台设备', 'devices')}</strong>
          <div className="dbx-actions">
            {ready && <a className="btn primary" download={job.filename} href={downloadJobUrl(job)}>{text('下载', 'Download')} · {bytes(job.bytes)}</a>}
            <button className="btn" onClick={() => void tasks.act(job)}>{exportBusy(job) ? text('取消导出', 'Cancel') : ready ? text('清除临时文件', 'Remove file') : text('移除', 'Dismiss')}</button>
          </div>
        </div>
        {exportBusy(job) && <progress aria-label={text('导出进度', 'Export progress')} max={job.devices.length} value={done + (current?.totalRawRows ? current.exportedRawRows / current.totalRawRows : 0)} />}
        <div className="kv">{job.filename || current?.name} · {count(completed)} {text('条原始记录', 'raw rows')}
          {ready && job.expiresAt && ' · ' + text('下载截止（本地）', 'Expires (local) ') + new Date(job.expiresAt).toLocaleString()}</div>
        {job.error && <span className="dbx-error">{job.error}</span>}
        {ready && <details><summary>{text('各设备实际导出量', 'Actual counts by device')}</summary>
          {job.devices.map(d => <div key={d.deviceId} className="kv">{d.name} #{d.deviceId} · {count(d.exportedRawRows)} {text('条原始记录', 'raw rows')} · {count(d.exportedTimestamps)} {text('个时刻', 'timestamps')}</div>)}
        </details>}
      </section>
    })}
  </div>
}
