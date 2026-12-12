import { useEffect, useState } from 'react'
import type { DashboardDevice } from './DashboardView'
import type { DashboardGroup } from './dashboard-model'
import type { Sample } from './observation'

let loaded: typeof import('./DashboardView').default | null = null

export function DeferredDashboardView(props: {
  device: DashboardDevice
  groups: DashboardGroup[]
  latest: Record<string, Sample>
  groupErrors: Record<number, string>
  now: number
  threshold: number
  english?: boolean
}) {
  const [View, setView] = useState(() => loaded)
  const [error, setError] = useState('')
  const [attempt, setAttempt] = useState(0)
  useEffect(() => {
    if (loaded) { setView(() => loaded); return }
    let alive = true
    setError('')
    void import('./DashboardView').then(mod => {
      loaded = mod.default
      if (alive) setView(() => loaded)
    }, e => {
      if (alive) setError(e instanceof Error ? e.message : String(e))
    })
    return () => { alive = false }
  }, [attempt])
  if (View) return <View {...props} />
  if (error) return (
    <div className="hist-empty warn" role="alert">
      {error}
      <div style={{ marginTop: 10 }}>
        <button className="btn" type="button" onClick={() => setAttempt(v => v + 1)}>{props.english ? 'Retry' : '重试'}</button>
      </div>
    </div>
  )
  return <div className="hist-empty" role="status">{props.english ? 'Loading dashboard…' : '正在加载可视化看板…'}</div>
}
