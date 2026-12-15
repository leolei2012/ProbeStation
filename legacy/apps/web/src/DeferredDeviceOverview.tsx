import { useEffect, useState } from 'react'
import type { OverviewProps } from './DeviceOverview'

let loaded: typeof import('./DeviceOverview').default | null = null

export function DeferredDeviceOverview(props: OverviewProps) {
  const [View, setView] = useState(() => loaded)
  const [failed, setFailed] = useState(false)
  const [attempt, setAttempt] = useState(0)
  useEffect(() => {
    let current = true
    if (!loaded) {
      void import('./DeviceOverview').then(module => {
        loaded = module.default
        if (current) setView(() => loaded)
      }, () => { if (current) setFailed(true) })
    } else setView(() => loaded)
    return () => { current = false }
  }, [attempt])
  if (View) return <View {...props} />
  if (failed) return <button className="btn" type="button" onClick={() => { setFailed(false); setAttempt(value => value + 1) }}>
    {props.english ? 'Retry loading overview' : '重新加载设备总览'}
  </button>
  return <div className="hist-empty" role="status">{props.english ? 'Loading overview…' : '正在加载设备总览…'}</div>
}
