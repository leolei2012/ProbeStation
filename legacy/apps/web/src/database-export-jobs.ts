import { useEffect, useRef, useState } from 'react'
import { databaseJson } from './database-utils'
import type { DatabaseExportJob, DatabaseExportRequest } from '../../../packages/core/src/database-export'

export const batchEndpoint = '/api/export/batch'
const sessionKey = 'probestation.database.export-jobs'
const jobPath = (id: string) => batchEndpoint + '/jobs/' + encodeURIComponent(id)

export function exportApi<T>(path: string, body: object, signal?: AbortSignal): Promise<T> {
  return databaseJson<T>(batchEndpoint + path, 'POST', body, signal)
}

export function exportBusy(job: DatabaseExportJob) {
  return job.status === 'running' || job.status === 'packing'
}

export const downloadJobUrl = (job: DatabaseExportJob) => jobPath(job.id) + '/download'

function remember(ids: string[]) {
  try { sessionStorage.setItem(sessionKey, JSON.stringify(ids)) } catch { /* private browser */ }
}

function sessionJobs(): string[] {
  try {
    const ids = JSON.parse(sessionStorage.getItem(sessionKey) ?? '[]')
    if (Array.isArray(ids)) return ids.filter(id => typeof id === 'string' && /^[\da-f-]{36}$/i.test(id))
  } catch { /* storage unavailable */ }
  return []
}

/** Only opaque job IDs survive a refresh. A disconnected poll must not turn a running export into a failure. */
export function useExportJobs(english: boolean, onNotify?: (message: string, ok: boolean) => void) {
  const [jobs, setJobs] = useState<DatabaseExportJob[]>([])
  const [ids, setIds] = useState(sessionJobs)
  const [starting, setStarting] = useState(false)
  const [error, setError] = useState('')
  const [retrying, setRetrying] = useState(false)
  const callbacks = useRef({ english, onNotify })
  callbacks.current = { english, onNotify }
  const records = useRef(new Map<string, DatabaseExportJob>())
  const running = jobs.some(exportBusy)

  useEffect(() => {
    remember(ids)
    if (!ids.length) { setJobs([]); setRetrying(false); return }
    const controller = new AbortController()
    const { signal } = controller
    let timer: number
    const poll = async () => {
      let retry = false
      const expired: string[] = []
      const current = records.current
      for (const id of ids) {
        const previous = current.get(id)
        if (previous && !exportBusy(previous)) {
          if (previous.expiresAt && previous.expiresAt <= Date.now()) expired.push(id)
          continue
        }
        try {
          const response = await fetch(jobPath(id), { signal, cache: 'no-store' })
          if (response.status === 404) { expired.push(id); continue }
          if (!response.ok) throw new Error()
          const next: DatabaseExportJob = await response.json()
          if (signal.aborted) return
          current.set(id, next)
          if (previous && !exportBusy(next)) {
            const { english: en, onNotify: notify } = callbacks.current
            if (next.status === 'done') notify?.(en ? 'Export complete. Download from Data management → Export.' : '导出完成，可在「数据管理 → 数据导出」下载。', true)
            if (next.status === 'error') notify?.(next.error || (en ? 'Export failed' : '导出失败'), false)
          }
        } catch { retry = true }
        if (signal.aborted) return
      }
      if (signal.aborted) return
      for (const id of expired) current.delete(id)
      const rows = ids.flatMap(id => current.get(id) ?? [])
      setJobs(rows)
      setRetrying(retry)
      if (expired.length) setIds(list => list.filter(id => !expired.includes(id)))
      else timer = window.setTimeout(poll, retry ? 3000 : rows.some(exportBusy) ? 750 : 30_000)
    }
    void poll()
    return () => { controller.abort(); window.clearTimeout(timer) }
  }, [ids])

  async function start(request: DatabaseExportRequest, fingerprint: string) {
    if (starting || running) return
    setError('')
    setStarting(true)
    try {
      const job = await exportApi<DatabaseExportJob>('/start', { ...request, fingerprint })
      records.current.set(job.id, job)
      remember([job.id, ...ids])
      setJobs(rows => [job, ...rows])
      setIds(list => [job.id, ...list])
    } catch (e) { setError((e as Error).message) }
    finally { setStarting(false) }
  }

  async function act(job: DatabaseExportJob) {
    const cancel = exportBusy(job)
    setError('')
    try {
      const response = await fetch(jobPath(job.id) + (cancel ? '/cancel' : ''), { method: cancel ? 'POST' : 'DELETE' })
      if (!response.ok && response.status !== 404) throw new Error((await response.json()).error || 'HTTP ' + response.status)
      if (!cancel || response.status === 404) {
        records.current.delete(job.id)
        setIds(rows => rows.filter(id => id !== job.id))
        setJobs(rows => rows.filter(row => row.id !== job.id))
      }
    } catch (e) { setError((e as Error).message) }
  }
  return { jobs, start, act, starting, running, error, retrying }
}
