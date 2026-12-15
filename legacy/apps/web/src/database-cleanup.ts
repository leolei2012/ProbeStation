import { validRetentionSeconds } from '../../../packages/core/src/retention-policy'

export interface RetentionState {
  revision: string
  globalSeconds: number
  checkMs: number
  devices: { id: number; name: string; seconds: number | null }[]
}
export const retentionPresets = [3600, 86400, 604800, 2592000, 7776000, 15552000, 31536000, 0]
export const retentionChoice = (seconds: number | null) => seconds === null ? 'inherit' : retentionPresets.includes(seconds) ? String(seconds) : 'custom'
export interface RemovalRange { deviceIds: number[]; startMs: number; endMs: number }
export interface RemovalPreview extends RemovalRange {
  token: string
  expiresAt: number
  affectedRows: number
  protectedRows: number
}

const rowCount = (n: number) => Number.isSafeInteger(n) && n >= 0

export function retentionState(value: unknown) {
  const row = value as RetentionState
  if (!row || typeof row.revision !== 'string' || !row.revision || !validRetentionSeconds(row.globalSeconds)
    || !Number.isFinite(row.checkMs) || row.checkMs < 0 || !Array.isArray(row.devices)
    || row.devices.some(d => !Number.isSafeInteger(d?.id) || d.id < 1 || typeof d.name !== 'string' || (d.seconds !== null && !validRetentionSeconds(d.seconds)))
    || new Set(row.devices.map(d => d.id)).size !== row.devices.length) throw new Error('Invalid retention policy')
  return row
}
export function cleanupPreview(value: unknown, scope: RemovalRange): RemovalPreview {
  const row = value as RemovalPreview
  if (!row || row.startMs !== scope.startMs || row.endMs !== scope.endMs || !Array.isArray(row.deviceIds)
    || !scope.deviceIds.length || row.deviceIds.length !== scope.deviceIds.length || row.deviceIds.some((id, i) => id !== scope.deviceIds[i])
    || !Number.isSafeInteger(row.expiresAt) || typeof row.token !== 'string' || !row.token
    || !rowCount(row.affectedRows) || !rowCount(row.protectedRows)) throw new Error('Invalid cleanup preview')
  return row
}
export class CleanupFailure extends Error {
  constructor(readonly status: number, message: string) { super(message) }
}
export async function databaseRequest(path: string, data?: object, signal?: AbortSignal): Promise<unknown> {
  const response = await fetch('/api/database/' + path, {
    signal, cache: 'no-store',
    ...(data !== undefined ? {
      method: path === 'retention' ? 'PUT' : 'POST',
      headers: { 'Content-Type': 'application/json', 'x-probestation-config': '1' },
      body: JSON.stringify(data),
    } : {}),
  })
  const value = await response.json()
  if (!response.ok) throw new CleanupFailure(response.status, value?.error || 'HTTP ' + response.status)
  return value
}
