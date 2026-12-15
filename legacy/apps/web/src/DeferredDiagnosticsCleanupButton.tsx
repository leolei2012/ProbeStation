import { useEffect, useState } from 'react'
import type { ComponentProps } from 'react'
import type { DiagnosticsCleanupButton as RealButton } from './DiagnosticsCleanupDialog'

let loaded: typeof RealButton | null = null

export function DeferredDiagnosticsCleanupButton(props: ComponentProps<typeof RealButton>) {
  const [Button, setButton] = useState(() => loaded)
  useEffect(() => {
    if (loaded) { setButton(() => loaded); return }
    let alive = true
    void import('./DiagnosticsCleanupDialog').then(mod => {
      loaded = mod.DiagnosticsCleanupButton
      if (alive) setButton(() => loaded)
    })
    return () => { alive = false }
  }, [])
  return Button ? <Button {...props} /> : null
}
