import { useEffect, useMemo, useRef, useState } from 'react'
import { readConfigRequest } from './config-read'
import { overviewPlans, overviewReadings, overviewSelection, type DevicePlan, type OverviewDevice, type OverviewMetadata, type OverviewPoint } from './device-overview'
import { sampleAgeSeconds, type Sample } from './observation'
import './device-overview.css'

export interface OverviewProps {
  devices: readonly OverviewDevice[]
  latest: Record<string, Sample>
  groupErrors: Record<number, string>
  connected: Readonly<Record<number, boolean | undefined>>
  configurationReady: boolean
  now?: number
  english: boolean
  onOpen: (id: number) => void
}

function pointDescription(p: OverviewPoint) {
  const address = '0x' + p.reg.startAddress.toString(16).toUpperCase().padStart(4, '0')
  return p.group.name + ' · ID ' + p.slaveId + ' · FC' + p.group.functionCode + ' · ' + address
}

function KeyPointPicker({ plan, selected, onChange, english }: {
  plan: DevicePlan
  selected: Set<string>
  onChange: (keys: Set<string>) => void
  english: boolean
}) {
  const [search, setSearch] = useState('')
  const [limit, setLimit] = useState(50)
  const matches = useMemo(() => {
    const needle = search.trim().toLowerCase()
    return needle ? plan.points.filter(p =>
      (p.name + ' ' + pointDescription(p) + ' ' + p.reg.startAddress).toLowerCase().includes(needle)) : plan.points
  }, [plan, search])
  const placeholder = english ? 'Search name, group or address' : '搜索点位、分组或地址'
  return <div className="overview-picker">
    <input type="search" placeholder={placeholder} aria-label={placeholder} value={search} onChange={e => { setSearch(e.target.value); setLimit(50) }} />
    <div className="overview-options">
      {matches.slice(0, limit).map(point => <label key={point.key}>
        <input type="checkbox" checked={selected.has(point.key)} onChange={e => {
          const keys = new Set(selected)
          if (e.target.checked) keys.add(point.key)
          else keys.delete(point.key)
          onChange(keys)
        }} />
        <span>{point.name}<small>{pointDescription(point)}</small></span>
      </label>)}
      {!matches.length && <span className="kv">{english ? 'No matching points' : '没有匹配的点位'}</span>}
      {limit < matches.length && <button type="button" className="btn btn-sm" onClick={() => setLimit(n => n + 50)}>{english ? 'Show more' : '显示更多'}</button>}
    </div>
  </div>
}

function DeviceCard({ plan, english, onOpen, connected, latest, now, groupErrors }: {
  plan: DevicePlan
  connected?: boolean
  now: number
} & Pick<OverviewProps, 'latest' | 'groupErrors' | 'english' | 'onOpen'>) {
  const { device } = plan
  const text = (zh: string, en: string) => english ? en : zh
  const storageKey = 'probestation.overview.points.v1.' + device.id
  const [selected, setSelected] = useState(() => {
    try { return overviewSelection(plan, JSON.parse(localStorage.getItem(storageKey) ?? 'null')) }
    catch { return overviewSelection(plan, null) }
  })
  const [editing, setEditing] = useState(false)
  const [saveFailed, setSaveFailed] = useState(false)
  const save = (keys: Set<string>) => {
    setSelected(keys)
    try { localStorage.setItem(storageKey, JSON.stringify([...keys])); setSaveFailed(false) }
    catch { setSaveFailed(true) }
  }
  const { faults, alarms, unknownRules, newest, invalidPoints, readings } = useMemo(
    () => overviewReadings(plan, selected, latest, groupErrors, now), [plan, selected, latest, groupErrors, now])
  const age = sampleAgeSeconds(newest, now)
  const slave = device.mode === 'slave'
  const address = device.transport === 'rtu' ? device.serialPath : device.ip + ':' + device.port
  const status = !device.isActive ? text('已停用', 'Disabled')
    : connected === undefined ? text('状态待核实', 'Unverified')
    : slave ? (connected ? text('从站运行中', 'Serving') : text('从站未启动', 'Stopped'))
    : connected ? text('已连接', 'Connected') : text('未连接', 'Disconnected')
  const state = !device.isActive || connected === undefined ? 'muted' : connected ? 'good' : 'warn'
  return <article className="overview-card">
    <button className="overview-open" type="button" onClick={() => onOpen(device.id)}>
      <span className="overview-line">
        <strong>{device.name}</strong>
        <span className={'overview-state ' + state}>{status}</span>
      </span>
      <span className="overview-meta">{device.transport.toUpperCase()} · {address}</span>
      <span className="overview-status">
        {device.isActive === 1 && <span>{age == null ? text('暂无采样', 'No samples') : text('最近采样 ' + age + ' 秒前', 'Last sample ' + age + ' s ago')}</span>}
        {invalidPoints > 0 && <span className="warn">{text(invalidPoints + ' 个点位过期或无效', invalidPoints + ' stale or invalid')}</span>}
        {faults.length > 0 && <span className="bad">{text('通信异常 ', 'Faults ')}{faults.length}</span>}
        {alarms.length > 0 && <span className="bad">{text('告警 ', 'Alarms ')}{alarms.length}</span>}
        {unknownRules > 0 && <span className="warn">{text('待定规则 ', 'Pending rules ')}{unknownRules}</span>}
      </span>
      {faults.length > 0 && <span className="overview-alert">{faults[0].name} · {groupErrors[faults[0].id]}</span>}
      {alarms.slice(0, 2).map((alarm, i) => <span key={i} className="overview-alert">{alarm}</span>)}
      {readings.map(row => <span className="overview-reading" key={row.point.key} title={pointDescription(row.point)}>
        <span>{row.point.name}</span>
        <strong className={row.active ? 'bad' : ''}>
          {row.value ?? '—'}{row.unit && <small> {row.unit}</small>}{row.label && <small> · {row.label}</small>}
        </strong>
      </span>)}
      {!readings.length && <span className="kv">{plan.points.length ? text('未选择关键点位', 'No key points selected') : text('尚无点位', 'No points')}</span>}
    </button>
    <div className="overview-actions">
      {plan.points.length > 0 && <button type="button" className="btn btn-sm" aria-expanded={editing} onClick={() => setEditing(v => !v)}>
        {editing ? text('完成', 'Done') : text('选择关键点位', 'Key points')} · {readings.length}
      </button>}
      <button type="button" className="btn btn-sm btn-ghost" onClick={() => onOpen(device.id)}>{text('查看设备', 'Open device')} →</button>
    </div>
    {saveFailed && <div role="alert" className="warn">{text('浏览器无法保存本次点位选择。', 'Browser could not save these points.')}</div>}
    {editing && <KeyPointPicker plan={plan} selected={selected} onChange={save} english={english} />}
  </article>
}

async function readOverview(url: string, signal: AbortSignal): Promise<OverviewMetadata> {
  const response = await fetch(url, { cache: 'no-store', signal })
  if (!response.ok) throw new Error('HTTP ' + response.status)
  const data = await response.json()
  if (![data.groups, data.registers, data.rules].every(Array.isArray)) throw new Error('Invalid overview')
  return data
}

export default function DeviceOverview({ devices, latest, connected, groupErrors, configurationReady, english, now, onOpen }: OverviewProps) {
  const [plans, setPlans] = useState<DevicePlan[] | null>(null)
  const [failed, setFailed] = useState(false)
  const [attempt, setAttempt] = useState(0)
  // Keep the overview at human reading speed, independent of the raw frame rate.
  const latestRef = useRef(latest)
  latestRef.current = latest
  const [frame, setFrame] = useState(() => ({ latest, now: Date.now() }))
  useEffect(() => {
    const timer = setInterval(() => {
      if (!document.hidden) setFrame({ latest: latestRef.current, now: Date.now() })
    }, 1000)
    return () => clearInterval(timer)
  }, [])
  useEffect(() => {
    if (!configurationReady || !devices.length) return
    const controller = new AbortController()
    setPlans(null)
    setFailed(false)
    void readConfigRequest('/api/overview', controller.signal, readOverview).then(data => {
      if (!controller.signal.aborted) setPlans(overviewPlans(devices, data))
    }).catch(() => { if (!controller.signal.aborted) setFailed(true) })
    return () => controller.abort()
  }, [devices, configurationReady, attempt])
  if (!configurationReady) return <p className="hist-empty" role="status">{english ? 'Waiting for verified device configuration' : '等待核实设备配置'}</p>
  if (!devices.length) return <p className="hist-empty">{english ? 'No devices yet' : '暂无设备'}</p>
  if (failed) return <div role="alert" className="hist-empty warn">
    {english ? 'Could not load device points and alarm rules.' : '设备点位与告警规则读取失败。'}
    <button type="button" className="btn" onClick={() => setAttempt(n => n + 1)}>{english ? 'Retry' : '重新读取'}</button>
  </div>
  if (!plans) return <p className="hist-empty" role="status">{english ? 'Loading device points…' : '正在读取点位…'}</p>
  const paused = devices.filter(device => !device.isActive).length
  const online = devices.filter(device => device.isActive && connected[device.id] === true).length
  const offline = devices.filter(device => device.isActive && connected[device.id] === false).length
  const unknown = devices.length - paused - online - offline
  return <section className="device-overview" aria-label={english ? 'Device overview' : '设备总览'}>
    <header className="overview-summary">
      <h2>{english ? 'Device overview' : '设备总览'}</h2>
      <span>{english ? 'Online' : '在线'} <strong>{online}</strong></span>
      <span>{english ? 'Offline' : '离线'} <strong>{offline}</strong></span>
      <span>{english ? 'Disabled' : '停用'} <strong>{paused}</strong></span>
      {unknown > 0 && <span>{english ? 'Unverified' : '待核实'} <strong>{unknown}</strong></span>}
    </header>
    {plans.map(plan => <DeviceCard key={plan.device.id} plan={plan} connected={connected[plan.device.id]} latest={frame.latest}
      now={now ?? frame.now} groupErrors={groupErrors} onOpen={onOpen} english={english} />)}
  </section>
}
