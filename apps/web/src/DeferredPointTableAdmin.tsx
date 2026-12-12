import { useEffect, useState } from 'react'
import type { DraftRegistration } from './draft-navigation'
import type { Sample } from './observation'
import type { AdminDevice, AdminGroup } from './PointTableAdminView'

let loaded: typeof import('./PointTableAdminView').default | null = null

export function DeferredPointTableAdmin(props: {
  device: AdminDevice
  groups: AdminGroup[]
  latest: Record<string, Sample>
  groupErrors: Record<number, string>
  now: number
  threshold: number
  configurationReady: boolean
  draftScope?: DraftRegistration
  t: (key: string) => string
  onRefresh: () => void
}) {
  const [View, setView] = useState(() => loaded)
  const [error, setError] = useState('')
  const [attempt, setAttempt] = useState(0)
  const english = props.t('cancel') === 'Cancel'
  useEffect(() => {
    if (loaded) { setView(() => loaded); return }
    let alive = true
    setError('')
    void import('./PointTableAdminView').then(mod => {
      loaded = mod.default
      if (alive) setView(() => loaded)
    }, e => {
      if (alive) setError(e instanceof Error ? e.message : String(e))
    })
    return () => { alive = false }
  }, [attempt])
  if (View) return <View {...props} />
  if (error) {
    return (
      <div className="hist-empty warn" role="alert">
        {error}
        <div style={{ marginTop: 10 }}>
          <button className="btn" type="button" onClick={() => setAttempt(v => v + 1)}>{english ? 'Retry' : '重试'}</button>
        </div>
      </div>
    )
  }
  return <div className="hist-empty" role="status">{english ? 'Loading point table editor…' : '正在加载点位与分组编辑器…'}</div>
}
