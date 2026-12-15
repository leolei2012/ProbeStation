import React, { useEffect, useState } from 'react'
import type { ExportValueMode, HistoryExportRequest } from './history-export'

interface LocalExportJob {
  id: string
  status: 'running' | 'done' | 'cancelled' | 'error'
  format: 'csv' | 'xlsx'
  filePath: string
  filename: string
  clean: boolean
  totalTimestamps: number
  totalRawRows: number
  exportedTimestamps: number
  exportedRawRows: number
  bytesWritten: number
  sheets: number
  error: string | null
}

function formatBytes(n: number): string {
  if (!Number.isFinite(n) || n <= 0) return '0 B'
  if (n < 1024) return `${n} B`
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KB`
  if (n < 1024 * 1024 * 1024) return `${(n / (1024 * 1024)).toFixed(1)} MB`
  return `${(n / (1024 * 1024 * 1024)).toFixed(2)} GB`
}

export function LocalExportPanel({
  request,
  valueMode,
  defaultDir,
  dataExportsDir,
  blocked,
  english = false,
  onFallbackWeb,
  onBusyChange,
}: {
  request: HistoryExportRequest
  valueMode: ExportValueMode
  defaultDir: string
  dataExportsDir: string
  blocked: boolean
  english?: boolean
  onFallbackWeb: () => void
  onBusyChange?: (busy: boolean) => void
}) {
  const txt = (zh: string, en: string) => (english ? en : zh)
  const [outputDir, setOutputDir] = useState(defaultDir)
  const [clean, setClean] = useState(true)
  const [estimate, setEstimate] = useState<{ rawRows: number; timestamps: number } | null>(null)
  const [estimating, setEstimating] = useState(true)
  const [job, setJob] = useState<LocalExportJob | null>(null)
  const [error, setError] = useState('')
  const [starting, setStarting] = useState(false)
  const [cancelling, setCancelling] = useState(false)

  const running = starting || job?.status === 'running'
  useEffect(() => { onBusyChange?.(running) }, [running, onBusyChange])

  useEffect(() => {
    let active = true
    setEstimating(true)
    const params = new URLSearchParams({
      object_id: String(request.objectId),
      start: request.start,
      end: request.end,
      register_ids: request.registerIds.join(','),
    })
    fetch(`/api/export/local/estimate?${params}`, { cache: 'no-store' })
      .then(r => (r.ok ? r.json() : null))
      .then(body => {
        if (active && body && typeof body.timestamps === 'number') {
          setEstimate({ rawRows: Number(body.rawRows ?? 0), timestamps: Number(body.timestamps ?? 0) })
        }
      })
      .catch(() => {})
      .finally(() => { if (active) setEstimating(false) })
    return () => { active = false }
  }, [request])

  useEffect(() => {
    if (job?.status !== 'running') return
    const controller = new AbortController()
    let timer: number
    const poll = async () => {
      try {
        const response = await fetch(`/api/export/local/jobs/${encodeURIComponent(job.id)}`, { cache: 'no-store', signal: controller.signal })
        if (response.status === 404) {
          setError(txt('导出任务已失效，请检查保存目录。', 'Job expired. Check the output folder.'))
          setJob(null)
          return
        }
        if (response.ok) {
          const { job: next } = await response.json()
          if (controller.signal.aborted) return
          setJob(previous => previous?.id === job.id && previous.status === 'running' ? next : previous)
          if (next.status !== 'running') return
        }
      } catch { /* Retry transient network errors. */ }
      if (!controller.signal.aborted) timer = window.setTimeout(poll, 450)
    }
    timer = window.setTimeout(poll, 450)
    return () => { controller.abort(); window.clearTimeout(timer) }
  }, [job?.id, job?.status, english])

  const startExport = async (format: 'csv' | 'xlsx') => {
    if (running || blocked) return
    setStarting(true)
    setError('')
    setJob(null)
    try {
      const res = await fetch('/api/export/local/start', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          objectId: request.objectId,
          start: request.start,
          end: request.end,
          registerIds: [...request.registerIds],
          tzOffsetMin: request.timezoneOffsetMin,
          format,
          outputDir: outputDir.trim() || defaultDir,
          clean,
          valueMode,
        }),
      })
      const body = await res.json().catch(() => ({}))
      if (!res.ok) throw new Error(body?.error || `HTTP ${res.status}`)
      setJob(body.job)
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e))
    } finally {
      setStarting(false)
    }
  }

  const cancelJob = async () => {
    if (!job || job.status !== 'running' || cancelling) return
    setCancelling(true)
    try {
      const res = await fetch(`/api/export/local/jobs/${encodeURIComponent(job.id)}/cancel`, { method: 'POST' })
      if (!res.ok) throw new Error()
      const body = await res.json()
      setJob(previous => previous?.id === job.id ? body.job : previous)
    } catch {
      setError(txt('取消请求失败，正在继续检查任务状态。', 'Failed to stop. Checking job status.'))
    } finally { setCancelling(false) }
  }

  const revealFile = async () => {
    if (!job || job.status !== 'done') return
    try {
      const res = await fetch(`/api/export/local/jobs/${encodeURIComponent(job.id)}/reveal`, { method: 'POST' })
      if (!res.ok) {
        const body = await res.json().catch(() => ({}))
        setError(body?.error || txt('无法打开文件夹。', 'Failed to open folder.'))
      }
    } catch {
      setError(txt('无法打开文件夹。', 'Failed to open folder.'))
    }
  }

  const pct = job && job.totalTimestamps > 0
    ? Math.min(100, Math.round((job.exportedTimestamps / job.totalTimestamps) * 1000) / 10)
    : null

  return (
    <div className="local-export-box">
      <div className="local-export-badge">
        <strong>{txt('本机直出模式 · 无行数限制', 'Local Direct Export · Unlimited Rows')}</strong>
        <span className="kv">
          {estimating
            ? txt('正在统计数据量…', 'Estimating rows…')
            : estimate
              ? txt(
                  `共 ${estimate.timestamps.toLocaleString()} 个时间点（${estimate.rawRows.toLocaleString()} 条原始记录）`,
                  `${estimate.timestamps.toLocaleString()} timestamps (${estimate.rawRows.toLocaleString()} raw rows)`,
                )
              : txt('分批流式写盘，不占浏览器内存', 'Streams directly to local disk')}
        </span>
      </div>

      <div className="local-export-field">
        <label>
          <span>{txt('保存目录', 'Output folder')}</span>
          <input
            type="text"
            value={outputDir}
            disabled={running}
            onChange={e => setOutputDir(e.target.value)}
            placeholder={defaultDir}
          />
        </label>
        <div className="local-export-dir-presets">
          <button type="button" className="btn btn-sm" disabled={running} onClick={() => setOutputDir(defaultDir)}>
            {txt('下载目录', 'Downloads')}
          </button>
          {dataExportsDir !== defaultDir && (
            <button type="button" className="btn btn-sm" disabled={running} onClick={() => setOutputDir(dataExportsDir)}>
              {txt('数据目录 / exports', 'Data / exports')}
            </button>
          )}
        </div>
      </div>

      <label className="local-export-check">
        <input type="checkbox" checked={clean} disabled={running} onChange={e => setClean(e.target.checked)} />
        <span>{txt('精简表格（仅导出时间与数值列，不含内部校验列）', 'Clean table (timestamp & values only, omit audit columns)')}</span>
      </label>

      {error && <p className="hist-empty warn" role="alert">{error}</p>}

      {job && job.status === 'running' && (
        <div className="local-export-progress" role="status">
          <div className="local-export-progress-head">
            <span>
              {txt(
                `正在写入 ${job.format.toUpperCase()}：${job.exportedTimestamps.toLocaleString()}${job.totalTimestamps ? ' / ' + job.totalTimestamps.toLocaleString() : ''} 行`,
                `Writing ${job.format.toUpperCase()}: ${job.exportedTimestamps.toLocaleString()}${job.totalTimestamps ? ' / ' + job.totalTimestamps.toLocaleString() : ''} rows`,
              )}
              {pct !== null ? ` (${pct}%)` : ''}
            </span>
            <span className="kv">{formatBytes(job.bytesWritten)}</span>
          </div>
          <div className="local-export-bar">
            <div className="local-export-bar-fill" style={{ width: `${pct !== null ? Math.max(4, pct) : 35}%` }} />
          </div>
          <div className="local-export-progress-foot">
            <span className="kv">{txt('正在分批保存历史快照…', 'Saving the history snapshot…')}</span>
            <button type="button" className="btn btn-sm" disabled={cancelling} onClick={() => void cancelJob()}>
              {cancelling ? txt('正在停止…', 'Stopping…') : txt('停止导出', 'Stop')}
            </button>
          </div>
        </div>
      )}

      {job && job.status === 'done' && (
        <div className="local-export-done" role="status">
          <div>
            <strong>{txt('导出完成', 'Export complete')}</strong>
            {' · '}
            <span>
              {txt(
                `共 ${job.exportedTimestamps.toLocaleString()} 行 · ${formatBytes(job.bytesWritten)}${job.sheets > 1 ? ` · 自动分 ${job.sheets} 个工作表` : ''}`,
                `${job.exportedTimestamps.toLocaleString()} rows · ${formatBytes(job.bytesWritten)}${job.sheets > 1 ? ` · ${job.sheets} sheets` : ''}`,
              )}
            </span>
          </div>
          <code className="local-export-path">{job.filePath}</code>
          <div className="local-export-done-actions">
            <button type="button" className="btn primary btn-sm" onClick={() => void revealFile()}>
              {txt('打开所在文件夹', 'Open Folder')}
            </button>
          </div>
        </div>
      )}

      {job && job.status === 'cancelled' && (
        <p className="chart-hint" role="status">{txt('已取消导出，临时文件已自动清理。', 'Export cancelled and temporary file removed.')}</p>
      )}

      {job && job.status === 'error' && (
        <p className="hist-empty warn" role="alert">{job.error || txt('本地导出失败。', 'Local export failed.')}</p>
      )}

      <div className="export-options">
        <button type="button" className="btn primary" disabled={running || blocked} onClick={() => void startExport('csv')}>
          {txt('直出 CSV（无限制）', 'Export CSV (Unlimited)')}
        </button>
        <button type="button" className="btn primary" disabled={running || blocked} onClick={() => void startExport('xlsx')}>
          {txt('直出 XLSX（无限制）', 'Export XLSX (Unlimited)')}
        </button>
      </div>

      <div className="local-export-switch">
        <button type="button" className="link-btn" disabled={running} onClick={onFallbackWeb}>
          {txt('改用浏览器网页下载（限 20 万原始行）', 'Use browser download instead (200k raw-row cap)')}
        </button>
      </div>
    </div>
  )
}
