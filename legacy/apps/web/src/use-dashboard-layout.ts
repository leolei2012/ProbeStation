import { useEffect, useRef, useState } from 'react'
import { loadDashboardLayout, parseDashboardImport, saveDashboardLayout, type DashboardWidget } from './dashboard-model'

type Layout = { widgets: DashboardWidget[]; updatedAt: string }
type Change = DashboardWidget[] | ((previous: DashboardWidget[]) => DashboardWidget[])
type Status = 'loading' | 'saved' | 'editing' | 'saving' | 'failed' | 'readonly' | 'conflict'
const inFlight = new Map<number, Promise<void>>()

// Local storage is a recovery draft. Only a confirmed server response advances the base revision.
export function useDashboardLayout(deviceId: number, english: boolean) {
  const [widgets, render] = useState<DashboardWidget[]>([])
  const [status, setStatus] = useState<Status>('loading')
  const [message, setMessage] = useState('')
  const [writable, setWritable] = useState(false)
  const [reload, setReload] = useState(0)
  const [editing, setEditing] = useState(false)
  const history = useRef<{ undo: DashboardWidget[][]; redo: DashboardWidget[][] }>({ undo: [], redo: [] })
  const cacheKey = 'ps-dashboard-pending-' + deviceId
  const session = useRef<{
    change: (next: DashboardWidget[]) => void
    save: () => void
    current: DashboardWidget[]
  }>()
  useEffect(() => {
    const url = '/api/monitor_objects/' + deviceId + '/dashboard'
    let active = true
    let revision: string | null = null
    let dirty = false
    let locked = true
    let timer: ReturnType<typeof setTimeout> | undefined
    let saving = false
    const controller = new AbortController()
    const show = (next: Status, detail = '') => {
      if (active) { setStatus(next); setMessage(detail) }
    }
    const state = {
      current: [] as DashboardWidget[],
      change(next: DashboardWidget[]) {
        if (locked) return
        state.current = next
        render(next)
        dirty = true
        keepDraft()
        show('editing')
        clearTimeout(timer)
        timer = setTimeout(state.save, 350)
      },
      save() {
        clearTimeout(timer)
        if (locked || saving || !dirty) return
        const sent = state.current
        saving = true
        show('saving')
        const task = (async () => {
          try {
            const res = await fetch(url, {
              method: 'PUT', headers: { 'Content-Type': 'application/json' },
              body: JSON.stringify({ widgets: sent, expectedUpdatedAt: revision }), keepalive: !active && JSON.stringify(sent).length < 16000,
            })
            const body = await res.json()
            if (!res.ok || !body.layout?.updatedAt) {
              if (res.status === 409 || res.status === 403) {
                locked = true
                if (active) setWritable(false)
                show(res.status === 409 ? 'conflict' : 'readonly', body.error)
                return
              }
              throw new Error(body.error || 'HTTP ' + res.status)
            }
            revision = body.layout.updatedAt
            saveDashboardLayout(deviceId, sent)
            dirty = state.current !== sent
            if (dirty) {
              keepDraft()
              clearTimeout(timer)
              queueMicrotask(state.save)
            } else {
              try { localStorage.removeItem(cacheKey) } catch { /* server confirmed */ }
              show('saved')
            }
          } catch (error) {
            show('failed', error instanceof Error ? error.message : String(error))
          } finally { saving = false }
        })()
        inFlight.set(deviceId, task)
        void task.finally(() => { if (inFlight.get(deviceId) === task) inFlight.delete(deviceId) })
      },
    }
    function keepDraft() {
      try { localStorage.setItem(cacheKey, JSON.stringify({ widgets: state.current, revision })) } catch { /* still in memory */ }
    }
    session.current = state
    history.current = { undo: [], redo: [] }
    show('loading')
    setWritable(false)
    const load = async () => {
      while (inFlight.has(deviceId)) await inFlight.get(deviceId)
      const options = { signal: controller.signal, cache: 'no-store' as const }
      const [res, permissions] = await Promise.all([fetch(url, options), fetch('/api/network-settings', options)])
      if (!res.ok) throw new Error('HTTP ' + res.status)
      const { layout } = await res.json() as { layout: Layout | null }
      const allowed = permissions.ok && (await permissions.json()).lanWriteUnlocked === true
      if (!active) return
      revision = layout?.updatedAt ?? null
      let pending: { widgets: DashboardWidget[]; revision: string | null } | null = null
      try { pending = JSON.parse(localStorage.getItem(cacheKey) || 'null') } catch { /* no valid draft */ }
      const saved = layout?.widgets ?? loadDashboardLayout(deviceId)?.widgets ?? []
      const recovering = Array.isArray(pending?.widgets) && JSON.stringify(pending.widgets) !== JSON.stringify(saved)
      state.current = parseDashboardImport(JSON.stringify(recovering ? pending!.widgets : saved))
      render(state.current)
      const conflict = recovering && pending!.revision !== revision
      locked = !allowed || conflict
      setWritable(!locked)
      setEditing(!locked && (recovering || !state.current.length))
      if (conflict) show('conflict')
      else if (!allowed) show('readonly')
      else if (recovering) {
        dirty = true
        show('editing')
      } else if (layout === null && saved.length) state.change(state.current)
      else show('saved')
    }
    void load().catch(error => {
      if (active) show('failed', error instanceof Error ? error.message : String(error))
    })
    return () => {
      active = false
      controller.abort()
      clearTimeout(timer)
      if (dirty && !locked) state.save()
    }
  }, [deviceId, reload])

  const change = (action: Change) => {
    const s = session.current
    if (!s || !writable) return
    const next = typeof action === 'function' ? action(s.current) : action
    if (next === s.current) return
    history.current.undo = [...history.current.undo.slice(-39), s.current]
    history.current.redo = []
    s.change(next)
  }
  const travel = (back: boolean) => {
    const { undo, redo } = history.current
    const next = (back ? undo : redo).pop()
    if (!next || !session.current) return
    const stack = back ? redo : undo
    stack.push(session.current.current)
    session.current.change(next)
  }
  const retry = () => {
    if (status === 'conflict') {
      if (!window.confirm(english ? 'Discard local draft and reload the server layout?' : '丢弃本地草稿并重新加载服务器看板？')) return
      try { localStorage.removeItem(cacheKey) } catch { return }
    }
    if (writable) session.current?.save()
    else setReload(value => value + 1)
  }
  return { widgets, change, writable, editing: editing && writable, setEditing, status, message, retry, travel,
    canUndo: !!history.current.undo.length, canRedo: !!history.current.redo.length }
}
