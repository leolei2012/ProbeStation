import { useEffect, useState } from 'react'
import type { DatabaseDevice } from './DatabaseView'

let loaded: typeof import('./DatabaseView').default | null = null

export function DeferredDatabaseView(props: { t: (key: string) => string; devices: DatabaseDevice[] }) {
  const [View, setView] = useState(() => loaded)
  const [error, setError] = useState('')
  const [attempt, setAttempt] = useState(0)
  const english = props.t('cancel') === 'Cancel'
  useEffect(() => {
    if (loaded) { setView(() => loaded); return }
    let alive = true
    setError('')
    void import('./DatabaseView').then(mod => {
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
        <button className="btn" type="button" onClick={() => setAttempt(v => v + 1)}>{english ? 'Retry' : '重试'}</button>
      </div>
    </div>
  )
  return <div className="hist-empty" role="status">{english ? 'Loading data management…' : '正在加载数据管理…'}</div>
}
