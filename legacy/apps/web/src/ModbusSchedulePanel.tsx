import React, { useEffect, useRef, useState } from 'react'
import { effectiveFrameGapMs, minimumScanMs, rtuT35Ms, type DevicePollStats, type GroupPriority, type ModbusTimingSettings, type PollMode } from '../../../packages/core/src/modbus-schedule'
import { readConfigRequest } from './config-read'
import './point-table-admin.css'
import './modbus-schedule.css'

interface ScheduleGroupRow {
  id: number
  name: string
  slaveId: number
  functionCode: number
  startAddress: number
  quantity: number
  isActive: number
  sortOrder: number
  intervalMs: number | null
  priority: GroupPriority
}

interface ScheduleResponse {
  deviceId: number
  version?: string
  readOnly?: boolean
  bitsPerCharacter?: number
  stats?: DevicePollStats | null
  transport: string
  baudRate: number
  timing: ModbusTimingSettings
  groups: Array<{
    id: number
    name: string
    slaveId: number
    functionCode: number
    startAddress: number
    quantity: number
    isActive: number
    sortOrder?: number | null
    intervalMs?: number | null
    priority?: number | null
  }>
}

function fcTag(fc: number): string {
  return `FC${String(fc).padStart(2, '0')}`
}

interface ScheduleProps {
  deviceId: number
  english?: boolean
  onSaved?: () => void
}

export function ModbusSchedulePanel(props: ScheduleProps) {
  return <DeviceSchedule key={props.deviceId} {...props} />
}

async function fetchPlan(url: string, signal: AbortSignal) {
  const res = await fetch(url, { cache: 'no-store', signal })
  const body = await res.json()
  if (!res.ok) throw new Error(body?.error || `HTTP ${res.status}`)
  return body
}

function formatMs(ms: number | null | undefined) {
  return ms == null ? '—' : (ms < 10 ? ms.toFixed(2) : ms.toFixed(1)) + ' ms'
}

function DeviceSchedule({ deviceId, english = false, onSaved }: ScheduleProps) {
  const txt = (zh: string, en: string) => (english ? en : zh)
  const url = `/api/monitor_objects/${deviceId}/modbus-schedule`
  const active = useRef(false)
  const [revision, setRevision] = useState<string>()
  const [readOnly, setReadOnly] = useState(false)
  const [reload, setReload] = useState(0)
  const [loadError, setLoadError] = useState('')
  const [conflict, setConflict] = useState(false)
  const [stats, setStats] = useState<DevicePollStats | null>(null)
  const [bitsPerCharacter, setBitsPerCharacter] = useState(11)
  const [loading, setLoading] = useState(true)
  const [saving, setSaving] = useState(false)
  const [error, setError] = useState('')
  const [notice, setNotice] = useState('')
  const [transport, setTransport] = useState('tcp')
  const [baudRate, setBaudRate] = useState(9600)

  const [pollMode, setPollMode] = useState<PollMode>('cycle')
  const [pollIntervalMs, setPollIntervalMs] = useState('1000')
  const [timeoutMs, setTimeoutMs] = useState('3000')
  const [frameGapMs, setFrameGapMs] = useState('')
  const [readRetries, setReadRetries] = useState('0')
  const [retryDelayMs, setRetryDelayMs] = useState('50')
  const [connectRetryMs, setConnectRetryMs] = useState('')
  const [autoResetFailThreshold, setAutoResetFailThreshold] = useState('')
  const [autoResetCooldownMs, setAutoResetCooldownMs] = useState('')
  const [readbackAfterWrite, setReadbackAfterWrite] = useState(true)
  const [groups, setGroups] = useState<ScheduleGroupRow[]>([])

  const hydrate = (data: ScheduleResponse) => {
    if (data.deviceId !== deviceId || !data.timing || !Array.isArray(data.groups)) throw new Error(txt('设备调度信息不匹配。', 'Unexpected device schedule.'))
    setRevision(data.version)
    setReadOnly(!!data.readOnly)
    setBitsPerCharacter(data.bitsPerCharacter ?? 11)
    setStats(data.stats ?? null)
    setTransport(data.transport)
    setBaudRate(data.baudRate)
    const tm = data.timing
    setPollMode(tm.pollMode)
    setPollIntervalMs(String(tm.pollIntervalMs))
    setTimeoutMs(String(tm.timeoutMs))
    setFrameGapMs(tm.frameGapMs == null ? '' : String(tm.frameGapMs))
    setReadRetries(String(tm.readRetries))
    setRetryDelayMs(String(tm.retryDelayMs))
    setConnectRetryMs(tm.connectRetryMs == null ? '' : String(tm.connectRetryMs))
    setAutoResetFailThreshold(tm.autoResetFailThreshold == null ? '' : String(tm.autoResetFailThreshold))
    setAutoResetCooldownMs(tm.autoResetCooldownMs == null ? '' : String(tm.autoResetCooldownMs))
    setReadbackAfterWrite(tm.readbackAfterWrite)
    setGroups(
      data.groups.map((g, idx) => ({
        id: g.id,
        name: g.name,
        slaveId: g.slaveId,
        functionCode: g.functionCode,
        startAddress: g.startAddress,
        quantity: g.quantity,
        isActive: g.isActive,
        sortOrder: typeof g.sortOrder === 'number' ? g.sortOrder : idx,
        intervalMs: typeof g.intervalMs === 'number' ? g.intervalMs : null,
        priority: (g.priority === 1 || g.priority === 3 ? g.priority : 2) as GroupPriority,
      })),
    )
  }

  useEffect(() => {
    const controller = new AbortController()
    active.current = true
    setLoading(true)
    setLoadError('')
    setError('')
    setConflict(false)
    setNotice('')
    void readConfigRequest(url, controller.signal, fetchPlan)
      .then(body => { if (!controller.signal.aborted) hydrate(body) })
      .catch(error => { if (!controller.signal.aborted) setLoadError(String(error)) })
      .finally(() => { if (!controller.signal.aborted) setLoading(false) })
    return () => {
      active.current = false
      controller.abort()
    }
  }, [url, reload])

  // Refresh only counters. A background read must never hydrate unsaved form fields.
  useEffect(() => {
    if (loading || loadError || saving || readOnly || !revision) return
    const controller = new AbortController()
    const refresh = async () => {
      try {
        if (document.visibilityState === 'hidden') return
        const result = await readConfigRequest(url + '?stats=1', controller.signal, fetchPlan)
        if (!controller.signal.aborted && result.deviceId === deviceId) setStats(result.stats ?? null)
      } catch {
        if (!controller.signal.aborted) setStats(null)
      } finally {
        if (!controller.signal.aborted) timer = window.setTimeout(refresh, 3000)
      }
    }
    let timer = window.setTimeout(refresh, 3000)
    return () => { controller.abort(); window.clearTimeout(timer) }
  }, [url, deviceId, revision, loading, loadError, saving, readOnly])

  const moveGroup = (index: number, delta: -1 | 1) => {
    const target = index + delta
    if (target < 0 || target >= groups.length) return
    const next = [...groups]
    const [item] = next.splice(index, 1)
    next.splice(target, 0, item)
    setGroups(next.map((g, i) => ({ ...g, sortOrder: i })))
  }

  const updateGroup = (id: number, patch: Partial<Pick<ScheduleGroupRow, 'priority' | 'intervalMs'>>) => {
    setGroups(prev => prev.map(g => (g.id === id ? { ...g, ...patch } : g)))
  }

  const resetRecommended = () => {
    setPollMode('cycle')
    setPollIntervalMs('1000')
    setTimeoutMs('3000')
    setFrameGapMs('')
    setReadRetries(transport === 'rtu' ? '1' : '0')
    setRetryDelayMs('50')
    setConnectRetryMs('')
    setAutoResetFailThreshold('')
    setAutoResetCooldownMs('')
    setReadbackAfterWrite(true)
    setGroups(prev => prev.map((g, idx) => ({ ...g, sortOrder: idx, intervalMs: null, priority: 2 })))
    setNotice(txt('已填入推荐参数，点击「保存并立即生效」即可应用。', 'Recommended defaults populated. Click Save to apply.'))
  }

  const save = async () => {
    if (saving || loading || loadError || conflict || readOnly) return
    setSaving(true)
    setError('')
    setNotice('')
    try {
      const payload = {
        version: revision,
        timing: {
          pollMode,
          pollIntervalMs: Number(pollIntervalMs),
          timeoutMs: Number(timeoutMs),
          frameGapMs: frameGapMs.trim() === '' ? null : Number(frameGapMs),
          readRetries: Number(readRetries),
          retryDelayMs: Number(retryDelayMs),
          connectRetryMs: connectRetryMs.trim() === '' ? null : Number(connectRetryMs),
          autoResetFailThreshold: autoResetFailThreshold.trim() === '' ? null : Number(autoResetFailThreshold),
          autoResetCooldownMs: autoResetCooldownMs.trim() === '' ? null : Number(autoResetCooldownMs),
          readbackAfterWrite,
        },
        groups: groups.map((g, idx) => ({
          id: g.id,
          sortOrder: idx,
          intervalMs: g.intervalMs,
          priority: g.priority,
        })),
      }
      const res = await fetch(url, {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(payload),
      })
      const body = await res.json().catch(() => ({}))
      if (!active.current) return
      if (res.status === 409) setConflict(true)
      if (!res.ok) throw new Error(body?.error || `HTTP ${res.status}`)
      hydrate(body)
      setNotice(txt('Modbus 通信时序与分组轮询规划已保存并立即生效。', 'Modbus timing & group polling schedule saved and active.'))
      onSaved?.()
    } catch (e) {
      if (active.current) setError(e instanceof Error ? e.message : String(e))
    } finally {
      if (active.current) setSaving(false)
    }
  }

  const t35 = rtuT35Ms(baudRate)
  const parsedGap = frameGapMs.trim() === '' ? null : Number(frameGapMs)
  const effGap = effectiveFrameGapMs(transport, baudRate, Number.isFinite(parsedGap) ? parsedGap : null)
  const defaultIntervalNum = Number(pollIntervalMs) || 1000
  const scanMs = minimumScanMs(groups, pollMode === 'step' ? Math.max(effGap, defaultIntervalNum) : effGap, bitsPerCharacter, transport === 'rtu' ? baudRate : undefined)

  if (loading) return <div className="pta-wrap"><p className="kv" role="status">{txt('正在读取 Modbus 时序与轮询配置…', 'Loading Modbus timing & schedule…')}</p></div>
  if (loadError) return <div className="net-card">
    <div className="kv" role="alert">{loadError}</div>
    <button type="button" className="btn" onClick={() => setReload(n => n + 1)}>{txt('重新读取', 'Reload')}</button>
  </div>

  return (
    <fieldset disabled={saving || readOnly} className="modbus-sched-wrap">
      {error && <div className="hist-empty warn" role="alert">{error}</div>}
      {conflict && <button type="button" className="btn" onClick={() => setReload(n => n + 1)}>{txt('放弃本地改动并重新读取', 'Discard edits and reload')}</button>}
      {notice && <div className="local-export-done" role="status">{notice}</div>}

      <section className="net-card">
        <div className="net-card-head">
          <h4>{txt('轮询实测', 'Polling performance')}</h4>
          <span className="kv">{txt('本设备读取负载', 'Device read load')} <strong>{stats?.readLoadPercent == null ? '—' : stats.readLoadPercent.toFixed(1) + '%'}</strong></span>
          <span className="kv">{txt('连续整轮理论下限', 'Minimum continuous scan')} <strong>{scanMs == null ? '—' : scanMs + ' ms'}</strong></span>
        </div>
        <div className="kv">{txt('自当前配置启用起统计，负载为请求等待时间占比。理论下限按表单中的传输时间和帧间隔估算，未计设备处理和网络延迟。', 'Measured since the current plan started. Load is the share of time awaiting reads. The draft estimate includes wire time and gaps, excluding device and network latency.')}</div>
        {!!groups.length && <div className="pta-table-wrap">
          <table className="pta-table sched-stats">
            <thead><tr>
              <th>{txt('分组', 'Group')}</th>
              <th>{txt('平均周期', 'Mean interval')}</th>
              <th>{txt('轮询成功率', 'Success rate')}</th>
              <th>{txt('平均响应', 'Mean response')}</th>
              <th>{txt('重试次数', 'Retries')}</th>
            </tr></thead>
            <tbody>{groups.map(group => {
              const stat = stats?.groups[group.id]
              return <tr key={group.id}>
                <td>{group.name}</td>
                <td>{formatMs(stat?.meanPeriodMs)}</td>
                <td>{stat?.polls ? `${(100 * stat.successes / stat.polls).toFixed(1)}% (${stat.successes}/${stat.polls})` : '—'}</td>
                <td>{formatMs(stat?.meanResponseMs)}</td>
                <td>{stat?.retries ?? '—'}</td>
              </tr>
            })}</tbody>
          </table>
        </div>}
      </section>

      <section className="net-card">
        <div className="net-card-head">
          <h4>{txt('通信时序与容错策略', 'Modbus Timing & Fault Recovery')}</h4>
          <span className="kv">
            {transport === 'rtu'
              ? txt(`RTU ${baudRate} bps · 强制帧间静默 T3.5 ≥ ${t35} ms · 实际帧间距 ${effGap} ms`, `RTU ${baudRate} bps · Mandatory T3.5 ≥ ${t35} ms · Effective gap ${effGap} ms`)
              : txt(`Modbus TCP · 实际帧间距 ${effGap} ms`, `Modbus TCP · Effective frame gap ${effGap} ms`)}
          </span>
        </div>

        <div className="net-form-grid">
          <label className="net-field">
            <span>{txt('轮询调度模式', 'Polling Mode')}</span>
            <select value={pollMode} onChange={e => setPollMode(e.target.value as PollMode)}>
              <option value="cycle">{txt('整轮扫描（推荐：按帧间隔快速扫完各组，支持分组独立周期）', 'Full-cycle (Recommended: fast inter-frame scan + per-group intervals)')}</option>
              <option value="step">{txt('逐组步进（兼容模式：每过一个周期只读 1 个分组）', 'Group-step (Legacy: 1 group per poll interval)')}</option>
            </select>
          </label>

          <label className="net-field">
            <span>{txt('默认轮询周期 (ms)', 'Default Poll Interval (ms)')}</span>
            <input type="number" min={1} max={3600000} value={pollIntervalMs} onChange={e => setPollIntervalMs(e.target.value)} />
          </label>

          <label className="net-field">
            <span>{txt('单次请求超时 (ms)', 'Request Timeout (ms)')}</span>
            <input type="number" min={50} max={60000} value={timeoutMs} onChange={e => setTimeoutMs(e.target.value)} />
          </label>

          <label className="net-field">
            <span>{txt('帧间最小间隔 (ms，留空=自动)', 'Min Frame Gap (ms, blank=auto)')}</span>
            <input
              type="number"
              min={0}
              max={5000}
              value={frameGapMs}
              onChange={e => setFrameGapMs(e.target.value)}
              placeholder={transport === 'rtu' ? `自动 (${Math.max(20, t35)} ms，不低于 T3.5=${t35}ms)` : '自动 (0 ms)'}
            />
          </label>

          <label className="net-field">
            <span>{txt('读失败轻量重试次数 (0–5)', 'Transient Read Retries (0–5)')}</span>
            <input type="number" min={0} max={5} value={readRetries} onChange={e => setReadRetries(e.target.value)} />
          </label>

          <label className="net-field">
            <span>{txt('重试前等待间隔 (ms)', 'Retry Delay (ms)')}</span>
            <input type="number" min={0} max={5000} value={retryDelayMs} onChange={e => setRetryDelayMs(e.target.value)} />
          </label>

          <label className="net-field">
            <span>{txt('连接失败重连冷却 (ms，留空=5000)', 'Connect Retry Cooldown (ms, blank=5000)')}</span>
            <input type="number" min={500} max={60000} value={connectRetryMs} onChange={e => setConnectRetryMs(e.target.value)} placeholder="5000" />
          </label>

          <label className="net-field">
            <span>{txt('连续失败自动重建阈值 (0=关闭，留空=3)', 'Auto-Reset Failure Threshold (0=off, blank=3)')}</span>
            <input type="number" min={0} max={50} value={autoResetFailThreshold} onChange={e => setAutoResetFailThreshold(e.target.value)} placeholder="3" />
          </label>

          <label className="net-field">
            <span>{txt('自动重建冷却 (ms，留空=5000)', 'Auto-Reset Cooldown (ms, blank=5000)')}</span>
            <input type="number" min={500} max={60000} value={autoResetCooldownMs} onChange={e => setAutoResetCooldownMs(e.target.value)} placeholder="5000" />
          </label>
        </div>

        <label className="local-export-check" style={{ marginTop: 4 }}>
          <input type="checkbox" checked={readbackAfterWrite} onChange={e => setReadbackAfterWrite(e.target.checked)} />
          <span>{txt('写入寄存器成功后，下一帧立即优先回读该分组（界面即时刷新写入结果）', 'Immediately read back written group after acknowledged write')}</span>
        </label>
      </section>

      <section className="net-card">
        <div className="net-card-head">
          <h4>{txt('分组轮询顺序与高低频分层', 'Group Polling Order, Priority & Per-Group Interval')}</h4>
          <span className="kv">{pollMode === 'step'
            ? txt('按优先级和列表顺序逐组轮转，独立周期仅用于整轮扫描。', 'Round-robin by priority and order. Group intervals apply in cycle mode.')
            : txt('先读最早到期的分组，同时到期时按优先级和列表顺序读取。', 'Oldest deadline first, then priority and list order for ties.')}</span>
        </div>

        {groups.length === 0 ? (
          <p className="kv">{txt('该设备暂无分组，请先在「点位与分组」中新建分组。', 'No register groups configured yet.')}</p>
        ) : (
          <div className="pta-table-wrap">
            <table className="pta-table">
              <thead>
                <tr>
                  <th style={{ width: 82 }}>{txt('顺序', 'Order')}</th>
                  <th>{txt('分组名称', 'Group')}</th>
                  <th>{txt('区域 / 地址', 'Area / Range')}</th>
                  <th style={{ width: 130 }}>{txt('优先级', 'Priority')}</th>
                  <th style={{ width: 170 }}>{txt('独立周期 (ms)', 'Group Interval (ms)')}</th>
                  <th style={{ width: 120 }}>{txt('计划间隔', 'Planned interval')}</th>
                </tr>
              </thead>
              <tbody>
                {groups.map((g, index) => (
                  <tr key={g.id} style={g.isActive ? undefined : { opacity: 0.55 }}>
                    <td>
                      <div className="net-inline-row" style={{ gap: 4 }}>
                        <button type="button" className="btn btn-sm" disabled={index === 0} onClick={() => moveGroup(index, -1)} title={txt('上移', 'Move up')}>↑</button>
                        <button type="button" className="btn btn-sm" disabled={index === groups.length - 1} onClick={() => moveGroup(index, 1)} title={txt('下移', 'Move down')}>↓</button>
                      </div>
                    </td>
                    <td>
                      <strong>{g.name}</strong>
                      {!g.isActive && <span className="kv" style={{ marginLeft: 6 }}>({txt('已暂停', 'Paused')})</span>}
                    </td>
                    <td className="kv">
                      ID {g.slaveId} · {fcTag(g.functionCode)} · {g.startAddress}..{g.startAddress + g.quantity - 1} ({g.quantity})
                    </td>
                    <td>
                      <select
                        value={g.priority}
                        onChange={e => updateGroup(g.id, { priority: Number(e.target.value) as GroupPriority })}
                        style={{ width: '100%', height: 30 }}
                      >
                        <option value={1}>{txt('高优先', 'High')}</option>
                        <option value={2}>{txt('普通', 'Normal')}</option>
                        <option value={3}>{txt('低优先', 'Low')}</option>
                      </select>
                    </td>
                    <td>
                      <input
                        type="number"
                        min={10}
                        max={3600000}
                        disabled={pollMode === 'step'}
                        value={g.intervalMs == null ? '' : String(g.intervalMs)}
                        placeholder={txt(`跟随 (${defaultIntervalNum})`, `Inherit (${defaultIntervalNum})`)}
                        onChange={e => {
                          const v = e.target.value.trim()
                          updateGroup(g.id, { intervalMs: v === '' ? null : Number(v) })
                        }}
                        style={{ width: '100%', height: 30 }}
                      />
                    </td>
                    <td className="kv">
                      {pollMode === 'step'
                        ? txt(`步进 (${defaultIntervalNum} ms)`, `Step (${defaultIntervalNum} ms)`)
                        : `${g.intervalMs ?? defaultIntervalNum} ms`}
                    </td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        )}

        <div className="net-actions" style={{ marginTop: 12 }}>
          <button type="button" className="btn" disabled={saving} onClick={resetRecommended}>{txt('填入推荐配置', 'Recommended Defaults')}</button>
          <button type="button" className="btn primary" disabled={saving || conflict} onClick={() => void save()}>{saving ? txt('保存中…', 'Saving…') : txt('保存并立即生效', 'Save & Apply')}</button>
        </div>
      </section>
    </fieldset>
  )
}
