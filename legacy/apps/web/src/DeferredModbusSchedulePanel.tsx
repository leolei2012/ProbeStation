import React, { useEffect, useState } from 'react'

type PanelComp = typeof import('./ModbusSchedulePanel').ModbusSchedulePanel
let cached: PanelComp | null = null

export function DeferredModbusSchedulePanel(props: React.ComponentProps<PanelComp>) {
  const [Comp, setComp] = useState<PanelComp | null>(() => cached)
  useEffect(() => {
    if (Comp) return
    let active = true
    import('./ModbusSchedulePanel').then(mod => {
      cached = mod.ModbusSchedulePanel
      if (active) setComp(() => mod.ModbusSchedulePanel)
    }).catch(() => {})
    return () => { active = false }
  }, [Comp])
  if (!Comp) return <p className="kv" role="status">{props.english ? 'Loading Modbus schedule…' : '正在加载 Modbus 通信时序设置…'}</p>
  return <Comp {...props} />
}
