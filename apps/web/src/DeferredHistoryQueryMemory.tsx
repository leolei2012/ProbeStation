import { useEffect, useState } from 'react'
import type { ComponentProps } from 'react'
import type { HistoryQueryMemoryPanel } from './HistoryQueryMemory'

let loaded: typeof HistoryQueryMemoryPanel | null = null

export function DeferredHistoryQueryMemoryPanel(props: ComponentProps<typeof HistoryQueryMemoryPanel>) {
  const [Panel, setPanel] = useState(() => loaded)
  useEffect(() => {
    if (loaded) { setPanel(() => loaded); return }
    let alive = true
    void import('./HistoryQueryMemory').then(mod => {
      loaded = mod.HistoryQueryMemoryPanel
      if (alive) setPanel(() => loaded)
    })
    return () => { alive = false }
  }, [])
  return Panel ? <Panel {...props} /> : null
}
