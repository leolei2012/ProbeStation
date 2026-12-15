/** Millisecond bounds throughout the database view are [startMs, endMs). */
export interface DatabaseExportRange {
  deviceIds: number[]
  startMs: number
  endMs: number
}

export interface DatabaseExportRequest extends DatabaseExportRange {
  layout: 'wide' | 'long'
  format: 'csv' | 'xlsx'
  valueMode: 'raw' | 'physical' | 'both'
  clean: boolean
  timeZone: string
}

export interface DatabaseExportPreview {
  deviceId: number
  pointCount: number
  rawRows: number
  timestamps: number
  firstMs: number | null
  lastMs: number | null
  gapCount: number
  gaps: { beforeMs: number; afterMs: number }[]
}

export interface DatabaseExportJob {
  id: string
  status: 'running' | 'packing' | 'done' | 'cancelled' | 'error'
  request: DatabaseExportRequest
  devices: {
    deviceId: number
    name: string
    totalRawRows: number
    exportedRawRows: number
    exportedTimestamps: number
    done: boolean
  }[]
  filename: string
  bytes: number
  expiresAt: number | null
  error: string | null
}
