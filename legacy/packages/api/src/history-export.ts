import { spawn } from 'node:child_process'
import { randomUUID } from 'node:crypto'
import { existsSync } from 'node:fs'
import { homedir } from 'node:os'
import { join, resolve } from 'node:path'
import type { FastifyInstance } from 'fastify'
import type { Sink } from '../../sink/src/index.ts'
import { HistoryExportColumnLimitError, HistoryExportLimitError } from '../../core/src/history-export-policy.ts'
import { isLoopbackAddress } from '../../core/src/runtime-config.ts'
import { registerDatabaseExport } from './database-export.ts'

export interface LocalExportJobSnapshot {
  id: string
  status: 'running' | 'done' | 'cancelled' | 'error'
  format: 'csv' | 'xlsx'
  filePath: string
  filename: string
  clean: boolean
  valueMode: 'raw' | 'physical' | 'both'
  totalTimestamps: number
  totalRawRows: number
  exportedTimestamps: number
  exportedRawRows: number
  bytesWritten: number
  sheets: number
  startedAt: string
  finishedAt: string | null
  error: string | null
}

function sanitizeFileSegment(raw: string): string {
  const cleaned = raw.replace(/[<>:"/\\|?*\x00-\x1f]+/g, '_').trim().replace(/\.+$/, '')
  return (cleaned || 'ProbeStation').slice(0, 48)
}

function defaultExportDirs(dataDir?: string): { defaultDir: string; dataExportsDir: string } {
  const dataExportsDir = resolve(dataDir ?? 'data', 'exports')
  const home = homedir()
  const downloads = home ? join(home, 'Downloads') : ''
  const defaultDir = downloads && existsSync(downloads) ? join(downloads, 'ProbeStation') : dataExportsDir
  return { defaultDir, dataExportsDir }
}

function formatStamp(): string {
  const d = new Date()
  const p = (n: number) => String(n).padStart(2, '0')
  return `${d.getFullYear()}${p(d.getMonth() + 1)}${p(d.getDate())}-${p(d.getHours())}${p(d.getMinutes())}${p(d.getSeconds())}`
}

/** Shared by the production API and isolated edition; never sends attachments on failure. */
export function registerHistoryExport(
  app: FastifyInstance,
  sink: Pick<Sink, 'exportCsv' | 'exportXlsx'> & Partial<Pick<Sink, 'estimateExport' | 'exportToFile' | 'localExportDeviceName' | 'prepareDatabaseExport'>>,
  options?: { dataDir?: string },
) {
  if (sink.prepareDatabaseExport && sink.exportToFile) registerDatabaseExport(app, {
    prepareDatabaseExport: sink.prepareDatabaseExport.bind(sink),
    exportToFile: sink.exportToFile.bind(sink),
  })
  // ── Web browser download endpoints (safe 200,000 raw-row cap) ──
  for (const format of ['csv', 'xlsx'] as const) app.get('/api/export/' + format, async (req, reply) => {
    const q = req.query as Record<string, string>, tz = Number(q.tz ?? 0)
    const ids = q.register_ids ? q.register_ids.split(',').map(s => Number(s.trim())).filter(n => Number.isFinite(n) && n > 0) : undefined
    reply.header('Cache-Control', 'no-store')
    const valueMode = q.value_mode
    if (valueMode !== undefined && valueMode !== 'raw' && valueMode !== 'physical' && valueMode !== 'both') {
      return reply.code(400).send({ error: '导出数值类型无效。' })
    }
    try {
      const result = await (format === 'csv' ? sink.exportCsv.bind(sink) : sink.exportXlsx.bind(sink))(Number(q.object_id), String(q.start), String(q.end), ids, Number.isFinite(tz) ? tz : 0, valueMode)
      reply.type(format === 'csv' ? 'text/csv; charset=utf-8' : 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet')
      reply.header('Content-Disposition', `attachment; filename="export.${format}"`)
      return result
    } catch (error) {
      if (error instanceof HistoryExportColumnLimitError) return reply.code(413).send({ code: error.code, limit: error.limit, pointLimit: error.pointLimit, error: error.message })
      if (!(error instanceof HistoryExportLimitError)) throw error
      return reply.code(413).send({ code: error.code, limit: error.limit, error: `所选点位超过 ${error.limit} 条所需原始行，导出会被截断，已停止生成文件。请减少点位或缩小时间范围后重试。` })
    }
  })

  // ── Local-machine unlimited direct-to-disk export (loopback only) ──
  const jobs = new Map<string, { snapshot: LocalExportJobSnapshot; controller: AbortController; done: Promise<void> }>()
  const pruneOldJobs = () => {
    if (jobs.size <= 30) return
    for (const [id, entry] of jobs) {
      if (entry.snapshot.status !== 'running') {
        jobs.delete(id)
        if (jobs.size <= 20) break
      }
    }
  }

  const requireLocal = (req: any, reply: any): boolean => {
    if (isLoopbackAddress(req.ip) || isLoopbackAddress(req.socket?.remoteAddress)) return true
    reply.code(403).send({ error: '无限制本地直出仅限本机桌面端使用；局域网浏览器请使用网页下载导出。' })
    return false
  }

  app.get('/api/export/local/info', async (req, reply) => {
    reply.header('Cache-Control', 'no-store')
    const clientIsLocal = isLoopbackAddress(req.ip) || isLoopbackAddress(req.socket?.remoteAddress)
    const supported = typeof sink.exportToFile === 'function'
    if (!clientIsLocal) return { supported: false, clientIsLocal: false, defaultDir: null, dataExportsDir: null }
    const dirs = defaultExportDirs(options?.dataDir)
    return { supported, clientIsLocal: true, ...dirs }
  })

  app.get('/api/export/local/estimate', async (req, reply) => {
    reply.header('Cache-Control', 'no-store')
    if (!requireLocal(req, reply)) return
    if (typeof sink.estimateExport !== 'function') return reply.code(501).send({ error: '当前环境不支持本地估算。' })
    const q = req.query as Record<string, string>
    const objectId = Number(q.object_id)
    if (!Number.isSafeInteger(objectId) || objectId < 1) return reply.code(400).send({ error: '无效的设备 ID。' })
    const ids = q.register_ids ? q.register_ids.split(',').map(s => Number(s.trim())).filter(n => Number.isFinite(n) && n > 0) : undefined
    return await sink.estimateExport(objectId, String(q.start), String(q.end), ids)
  })

  app.post('/api/export/local/start', async (req, reply) => {
    reply.header('Cache-Control', 'no-store')
    if (!requireLocal(req, reply)) return
    if (typeof sink.exportToFile !== 'function') return reply.code(501).send({ error: '当前环境不支持本地直出导出。' })

    const body = (req.body ?? {}) as Record<string, unknown>
    const objectId = Number(body.objectId)
    const format = body.format === 'xlsx' ? 'xlsx' : body.format === 'csv' ? 'csv' : null
    const start = typeof body.start === 'string' ? body.start : ''
    const end = typeof body.end === 'string' ? body.end : ''
    const tzOffsetMin = Number.isFinite(Number(body.tzOffsetMin)) ? Math.trunc(Number(body.tzOffsetMin)) : 0
    const clean = body.clean !== false
    const valueMode = body.valueMode
    if (valueMode !== undefined && valueMode !== 'raw' && valueMode !== 'physical' && valueMode !== 'both') {
      return reply.code(400).send({ error: '导出数值类型无效。' })
    }
    const registerIds = Array.isArray(body.registerIds)
      ? body.registerIds.map(Number).filter(n => Number.isSafeInteger(n) && n > 0)
      : undefined
    if (!Number.isSafeInteger(objectId) || objectId < 1 || !format || !(Date.parse(start) <= Date.parse(end))
        || (body.registerIds !== undefined && (!Array.isArray(body.registerIds) || registerIds?.length !== body.registerIds.length))) {
      return reply.code(400).send({ error: '导出参数无效。' })
    }

    const dirs = defaultExportDirs(options?.dataDir)
    const requestedDir = typeof body.outputDir === 'string' && body.outputDir.trim() ? resolve(body.outputDir.trim()) : dirs.defaultDir
    // Snapshot counts arrive with the first progress update. Avoid a second scan at job creation.
    const deviceName = sink.localExportDeviceName?.(objectId) ?? `device-${objectId}`
    const jobId = randomUUID()
    const filename = `${sanitizeFileSegment(deviceName)}_${formatStamp()}_${jobId}.${format}`
    const filePath = join(requestedDir, filename)
    const controller = new AbortController()
    const snapshot: LocalExportJobSnapshot = {
      id: jobId,
      status: 'running',
      format,
      filePath,
      filename,
      clean,
      valueMode: valueMode ?? 'raw',
      totalTimestamps: 0,
      totalRawRows: 0,
      exportedTimestamps: 0,
      exportedRawRows: 0,
      bytesWritten: 0,
      sheets: 1,
      startedAt: new Date().toISOString(),
      finishedAt: null,
      error: null,
    }
    pruneOldJobs()
    const done = sink.exportToFile({
      objectId,
      start,
      end,
      registerIds,
      tzOffsetMin,
      format,
      filePath,
      clean,
      valueMode,
      signal: controller.signal,
      onProgress: p => {
        snapshot.totalTimestamps = p.totalTimestamps
        snapshot.totalRawRows = p.totalRawRows
        snapshot.exportedTimestamps = p.exportedTimestamps
        snapshot.exportedRawRows = p.exportedRawRows
        snapshot.bytesWritten = p.bytesWritten
      },
    }).then(done => {
      snapshot.exportedTimestamps = done.exportedTimestamps
      snapshot.exportedRawRows = done.exportedRawRows
      snapshot.bytesWritten = done.bytesWritten
      snapshot.sheets = done.sheets
      snapshot.status = 'done'
      snapshot.finishedAt = new Date().toISOString()
    }).catch(err => {
      if (controller.signal.aborted) {
        snapshot.status = 'cancelled'
        snapshot.error = null
      } else {
        snapshot.status = 'error'
        snapshot.error = err instanceof Error ? err.message : String(err)
      }
      snapshot.finishedAt = new Date().toISOString()
    })

    jobs.set(jobId, { snapshot, controller, done })
    return reply.code(202).send({ job: snapshot })
  })

  app.get('/api/export/local/jobs/:id', async (req, reply) => {
    reply.header('Cache-Control', 'no-store')
    if (!requireLocal(req, reply)) return
    const id = String((req.params as { id: string }).id)
    const entry = jobs.get(id)
    if (!entry) return reply.code(404).send({ error: '导出任务不存在或已过期。' })
    return { job: entry.snapshot }
  })

  app.post('/api/export/local/jobs/:id/cancel', async (req, reply) => {
    reply.header('Cache-Control', 'no-store')
    if (!requireLocal(req, reply)) return
    const id = String((req.params as { id: string }).id)
    const entry = jobs.get(id)
    if (!entry) return reply.code(404).send({ error: '导出任务不存在或已过期。' })
    if (entry.snapshot.status === 'running') {
      entry.controller.abort()
      await entry.done
    }
    return { job: entry.snapshot }
  })

  app.post('/api/export/local/jobs/:id/reveal', async (req, reply) => {
    reply.header('Cache-Control', 'no-store')
    if (!requireLocal(req, reply)) return
    const id = String((req.params as { id: string }).id)
    const entry = jobs.get(id)
    if (!entry || entry.snapshot.status !== 'done') return reply.code(404).send({ error: '文件尚未导出完成。' })
    if (!existsSync(entry.snapshot.filePath)) return reply.code(404).send({ error: '导出文件已被移动或删除。' })
    if (process.platform === 'win32') {
      spawn('explorer.exe', [`/select,${entry.snapshot.filePath}`], { detached: true, stdio: 'ignore' }).unref()
    }
    return { ok: true, filePath: entry.snapshot.filePath }
  })
}
