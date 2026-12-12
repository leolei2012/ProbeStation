import { useEffect, useState } from 'react'
import type { FirmwareDevice } from './FirmwareView'

let loaded: typeof import('./FirmwareView').default | null = null

export function DeferredFirmwareView(props: { t: (key: string) => string; device: FirmwareDevice }) {
  const [View, setView] = useState(() => loaded)
  const [error, setError] = useState('')
  const [attempt, setAttempt] = useState(0)
  useEffect(() => {
    if (loaded) { setView(() => loaded); return }
    let alive = true
    setError('')
    void import('./FirmwareView').then(mod => {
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
      {props.t('loadFailed')}: {error}
      <div style={{ marginTop: 10 }}>
        <button className="btn" type="button" onClick={() => setAttempt(v => v + 1)}>{props.t('refresh')}</button>
      </div>
    </div>
  )
  return <div className="hist-empty" role="status">{props.t('working')}</div>
}
