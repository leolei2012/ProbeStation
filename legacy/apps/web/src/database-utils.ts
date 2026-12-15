import { useEffect, useState } from 'react'
import type { DatabaseDevice } from './DatabaseView'

export type WindowRange = { objectId: number; startMs: number; endMs: number }
export type ExportSeed = { deviceIds: number[]; startMs: number; endMs: number; layout?: 'long' | 'wide' }
export type Experiment = WindowRange & {
  id: string; title: string; notes: string; locked: boolean; revision: string; deviceName: string
  connection: string; createdMs: number; originalCount: number
}
export type Coverage = WindowRange & {
  gapMs: number; count: number; firstMs: number | null; lastMs: number | null; bars: number[]
  gapCount: number; page: number; gaps: { startMs: number; endMs: number }[]
}
export const experimentsUrl = '/api/database/experiments'
export function coverageUrl({ objectId, startMs, endMs }: WindowRange, gapMs = 60_000, page = 0) {
  return `/api/database/coverage?objectId=${objectId}&startMs=${startMs}&endMs=${endMs}&gapMs=${gapMs}&page=${page}`
}
export function deviceLabel(d: DatabaseDevice) {
  return d.name + ' · #' + d.id + (d.archived ? '' : d.transport === 'rtu' ? ' · RTU ' + d.serialPath : ' · TCP ' + d.ip + ':' + d.port)
}
const OFFSET = 8 * 3600_000
export function chinaInput(ms: number) {
  return new Date(ms + OFFSET).toISOString().slice(0, 23)
}
export function parseChina(value: string) {
  return value ? Date.parse(value + '+08:00') : NaN
}
export function chinaTime(ms?: number | null, exact = false) {
  return ms == null ? '—' : chinaInput(ms).slice(0, exact ? 23 : 19).replace('T', ' ')
}
export function elapsed(ms: number, exact = false) {
  const n = Math.floor(ms / 1000)
  return [Math.floor(n / 3600), Math.floor(n / 60) % 60, n % 60].map(v => String(v).padStart(2, '0')).join(':') +
    (exact ? '.' + String(Math.floor(ms % 1000)).padStart(3, '0') : '')
}
export function bytes(n: number | null | undefined) {
  if (n == null) return '—'
  const k = Math.min(4, Math.floor(Math.log2(Math.max(1, Math.abs(n))) / 10))
  return (n / 1024 ** k).toLocaleString(undefined, { maximumFractionDigits: 2 }) + ' ' + ['B','KiB','MiB','GiB','TiB'][k]
}
export async function databaseJson<T>(url: string, method = 'GET', body?: object, signal?: AbortSignal): Promise<T> {
  const response = await fetch(url, { method, signal, cache: 'no-store',
    ...(body ? { headers: { 'Content-Type': 'application/json', 'X-ProbeStation-Config': '1' }, body: JSON.stringify(body) } : {}) })
  const json = await response.json()
  if (!response.ok) throw new Error(json.error || json.message || 'HTTP ' + response.status)
  return json
}
export function useDatabase<T>(url: string | null, revision = 0) {
  const [state, set] = useState<{ url: string; revision: number; value?: T; error?: string }>()
  useEffect(() => {
    if (!url) return
    const controller = new AbortController()
    databaseJson<T>(url, 'GET', undefined, controller.signal).then(value => {
      if (!controller.signal.aborted) set({ url, revision, value })
    }, error => {
      if (!controller.signal.aborted) set({ url, revision, error: String(error.message ?? error) })
    })
    return () => controller.abort()
  }, [url, revision])
  const match = state?.url === url && state.revision === revision
  return { loading: !!url && !match, value: match ? state.value : undefined, error: match ? state.error : undefined }
}
