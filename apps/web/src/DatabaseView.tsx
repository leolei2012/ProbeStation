import { useCallback, useEffect, useRef, useState } from 'react'
import { PersistenceStatus } from './PersistenceStatus'
import { RetentionSummary } from './RetentionSummary'

export interface DatabaseDevice {
  id: number
  name: string
  ip: string
  port: number
  transport: string
  serialPath: string | null
}

function fmtTs(s: string | null | undefined): string {
  if (!s) return '—'
  const d = new Date(s)
  if (Number.isNaN(d.getTime())) return s
  const p = (n: number) => String(n).padStart(2, '0')
  return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())} ${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}`
}

async function getJson(url: string) {
  const res = await fetch(url)
  const text = await res.text()
  const body = text ? JSON.parse(text) : null
  if (!res.ok) throw new Error(body?.error || body?.message || `HTTP ${res.status}`)
  return body
}

export default function DatabaseView({ t, devices }: { t: (key: string) => string; devices: DatabaseDevice[] }) {
  const [scope, setScope] = useState('all')
  const device = devices.find(d => String(d.id) === scope) ?? null
  const requestId = useRef(0)
  const [stats, setStats] = useState<any>(null)
  const [loading, setLoading] = useState(false)
  const [err, setErr] = useState<string | null>(null)
  const load = useCallback(async () => {
    const id = ++requestId.current
    setLoading(true); setErr(null); setStats(null)
    try {
      const result = await getJson(device ? '/api/monitor_objects/' + device.id + '/stats' : '/api/stats')
      if (id === requestId.current) setStats(device ? result : { ...result.history, retention: result.retention })
    } catch (e: any) { if (id === requestId.current) setErr(e?.message ?? String(e)) }
    finally { if (id === requestId.current) setLoading(false) }
  }, [device])
  useEffect(() => { void load() }, [load])

  return (
    <div className="db-view">
      <div className="db-head">
        <div>
          <div className="db-title">{t('tabDatabase')}</div>
          <div className="kv" style={{ wordBreak: 'break-all' }}>{device ? device.name + ' · ' + (device.transport === 'rtu' ? device.serialPath : device.ip + ':' + device.port) : '全部设备 / All devices'}</div>
        </div>
        <div style={{ flex: 1 }} />
        <button className="btn" onClick={() => void load()} disabled={loading}>{loading ? '…' : t('dbRefresh')}</button>
      </div>
      <div className="toolbar"><label>统计范围 / Scope <select aria-label="统计范围 / Scope" className="hist-input" value={device ? scope : 'all'} onChange={e => setScope(e.target.value)}><option value="all">全部设备 / All devices</option>{devices.map(d => <option key={d.id} value={d.id}>{d.name}</option>)}</select></label></div>
      {err && <div className="write-msg error">{err}</div>}

      <PersistenceStatus objectId={device?.id ?? null} english={t('cancel') === 'Cancel'} />

      <div className="db-cards">
        <div className="db-card">
          <div className="db-card-title">{t('dbHistory')}</div>
          <div className="db-big">{stats ? Number(stats.totalRows).toLocaleString() : '—'}</div>
          <div className="kv">{t('dbTotalRows')}</div>
        </div>
        <div className="db-card">
          <div className="db-card-title">{t('dbTimeSpan')}</div>
          <div className="db-big" style={{ fontSize: 20, lineHeight: 1.4 }}>{stats ? fmtTs(stats.oldestTs) + ' → ' + fmtTs(stats.newestTs) : '—'}</div>
        </div>
      </div>

      {stats && stats.bufferPending > 0 && <div className="kv" style={{ marginBottom: 14 }}>{t('dbBufferHint').replace('{n}', String(stats.bufferPending))}</div>}

      <div className="db-section">
        <div className="db-section-title">{t('dbRetention')}</div>
        <RetentionSummary retention={stats?.retention} objectId={device?.id ?? null} english={t('cancel') === 'Cancel'} />
      </div>
    </div>
  )
}
