import { randomUUID } from 'node:crypto'
import { createReadStream, createWriteStream } from 'node:fs'
import { mkdtemp, rm, stat, unlink } from 'node:fs/promises'
import { createRequire } from 'node:module'
import { tmpdir } from 'node:os'
import { basename, dirname, join, resolve } from 'node:path'
import type { Transform } from 'node:stream'
import { pipeline } from 'node:stream/promises'
import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify'
import type { DatabaseExportJob, DatabaseExportRequest } from '../../core/src/database-export.ts'
import { HistoryExportColumnLimitError } from '../../core/src/history-export-policy.ts'
import type { Sink } from '../../sink/src/index.ts'

type Backend = Pick<Sink, 'prepareDatabaseExport' | 'exportToFile'>
type Plan = ReturnType<Backend['prepareDatabaseExport']>
const temporaryRoot = resolve(tmpdir())
const directoryPrefix = 'probestation-export-'
type Entry = {
  job: DatabaseExportJob
  directory: string
  controller: AbortController
  done: Promise<void>
  readers: number
}

function parseRequest(body: unknown): DatabaseExportRequest | null {
  const { deviceIds, startMs, endMs, timeZone, format, layout, valueMode, clean } = (body ?? {}) as DatabaseExportRequest
  if (!Array.isArray(deviceIds) || !deviceIds.length || deviceIds.some(id => !Number.isSafeInteger(id) || id < 1)
    || !Number.isSafeInteger(startMs) || !Number.isSafeInteger(endMs) || startMs >= endMs
    || !Number.isFinite(new Date(startMs).getTime()) || !Number.isFinite(new Date(endMs).getTime())
    || typeof timeZone !== 'string' || !timeZone || timeZone.length > 96
    || (format !== 'xlsx' && format !== 'csv') || (layout !== 'wide' && layout !== 'long')
    || (valueMode !== 'raw' && valueMode !== 'physical' && valueMode !== 'both')
    || (layout === 'long' && valueMode !== 'raw') || typeof clean !== 'boolean') return null
  try { new Intl.DateTimeFormat('en', { timeZone }) } catch { return null }
  return { deviceIds: [...new Set(deviceIds)], startMs, endMs, timeZone, format, layout, valueMode, clean }
}

type Zip = Transform & {
  file(path: string, metadata: { name: string }): void
  finalize(): Promise<void>
  abort(): void
}

async function pack(directory: string, files: string[], output: string, signal: AbortSignal) {
  // Reuse the streaming ZIP implementation used by ExcelJS. No paths are taken from the client.
  const archiver = createRequire(import.meta.url)('archiver')
  const zip: Zip = archiver('zip', { zlib: { level: 1 } })
  zip.on('warning', error => zip.destroy(error))
  const writing = pipeline(zip, createWriteStream(join(directory, output), { flags: 'wx' }), { signal })
  try {
    for (const name of files) zip.file(join(directory, name), { name })
    await Promise.all([writing, zip.finalize()])
  } catch (error) {
    zip.abort()
    zip.destroy()
    await writing.catch(() => {})
    throw error
  }
  for (const name of files) await unlink(join(directory, name))
}

async function generate(entry: Entry, sink: Backend, plan: Plan) {
  const { job, controller } = entry
  const { request } = job
  const { signal } = controller
  try {
    entry.directory = await mkdtemp(join(temporaryRoot, directoryPrefix))
    const files: string[] = []
    const stamp = new Date(request.startMs).toISOString().slice(0, 19).replace(/\D/g, '') + 'Z'
    for (const [index, device] of plan.devices.entries()) {
      signal.throwIfAborted()
      device.assertCurrent()
      const progress = job.devices[index]
      const label = Array.from(device.name.replace(/[^\p{L}\p{N}._#-]+/gu, '_')).slice(0, 36).join('')
      const name = 'device-' + device.deviceId + '_' + label + '_' + stamp + '.' + request.format
      const result = await sink.exportToFile({
        objectId: device.deviceId, start: plan.start, end: plan.end, endExclusive: true, filePath: join(entry.directory, name),
        format: request.format, layout: request.layout, timeZone: request.timeZone, clean: request.clean,
        valueMode: request.valueMode, signal,
        onProgress(p) {
          progress.totalRawRows = p.totalRawRows
          progress.exportedRawRows = p.exportedRawRows
          progress.exportedTimestamps = p.exportedTimestamps
        },
      })
      plan.validate()
      progress.done = true
      if (result.exportedRawRows) files.push(name)
      else await unlink(result.filePath)
    }
    signal.throwIfAborted()
    if (!files.length) {
      job.error = '所选范围已无可导出记录，请刷新预览。'
      job.status = 'error'
      return
    }
    if (job.devices.length > 1) {
      job.status = 'packing'
      job.filename = 'history_' + stamp + '.zip'
      await pack(entry.directory, files, job.filename, signal)
    } else job.filename = files[0]
    job.bytes = (await stat(join(entry.directory, job.filename))).size
    signal.throwIfAborted()
    plan.validate()
    job.status = 'done'
  } catch (error) {
    job.status = signal.aborted ? 'cancelled' : 'error'
    if (!signal.aborted) {
      if (error instanceof HistoryExportColumnLimitError) job.error = error.message
      else if ((error as NodeJS.ErrnoException)?.code === 'ENOSPC') job.error = '服务器临时目录空间不足。'
      else job.error = '导出失败，请检查工作区、点位变更及存储状态后重新预览。'
    }
  } finally {
    job.expiresAt = Date.now() + 3_600_000
    if (job.status !== 'done' && entry.directory) await dispose(entry).catch(() => {})
  }
}

async function dispose(entry: Entry) {
  if (!entry.directory) return
  const directory = resolve(entry.directory)
  if (dirname(directory) !== temporaryRoot || !basename(directory).startsWith(directoryPrefix)) throw new Error('Invalid export directory')
  await rm(directory, { recursive: true, force: true, maxRetries: 3 })
  entry.directory = ''
}

/** An opaque ID grants access only to this task. No public directory or path-based download routes. */
export function registerDatabaseExport(app: FastifyInstance, sink: Backend) {
  const base = '/api/export/batch'
  const jobs = new Map<string, Entry>()
  const active = (entry: Entry) => entry.job.status === 'running' || entry.job.status === 'packing'
  async function forget(entry: Entry) {
    if (active(entry) || entry.readers) return false
    jobs.delete(entry.job.id)
    try { await dispose(entry) }
    catch { jobs.set(entry.job.id, entry); return false }
    return true
  }
  const sweep = setInterval(() => {
    for (const entry of jobs.values()) if (entry.job.expiresAt && entry.job.expiresAt <= Date.now()) void forget(entry)
  }, 60_000)
  sweep.unref()
  app.addHook('onClose', async () => {
    clearInterval(sweep)
    await Promise.all([...jobs.values()].map(async entry => {
      entry.controller.abort()
      await entry.done
      await forget(entry)
    }))
  })

  const lookup = (req: FastifyRequest, reply: FastifyReply) => {
    reply.header('Cache-Control', 'no-store')
    const entry = jobs.get((req.params as { id: string }).id)
    if (entry && (!entry.job.expiresAt || entry.job.expiresAt > Date.now())) return entry
    reply.code(404).send({ error: '导出任务已过期或不存在。' })
  }

  app.post(base + '/preview', async (req, reply) => {
    reply.header('Cache-Control', 'no-store')
    const request = parseRequest(req.body)
    if (!request) return reply.code(400).send({ error: '请检查设备、时区和起止时间。' })
    const plan = sink.prepareDatabaseExport(request)
    const devices = []
    for (const device of plan.devices) {
      if (reply.raw.destroyed) return
      devices.push(await device.preview())
    }
    return { devices, fingerprint: plan.fingerprint }
  })

  app.post(base + '/start', async (req, reply) => {
    reply.header('Cache-Control', 'no-store')
    const request = parseRequest(req.body)
    if (!request) return reply.code(400).send({ error: '导出参数无效。' })
    if ([...jobs.values()].filter(active).length >= 2) return reply.code(429).send({ error: '后台正在导出，请稍后重试。' })
    const plan = sink.prepareDatabaseExport(request)
    if ((req.body as { fingerprint?: string }).fingerprint !== plan.fingerprint) {
      return reply.code(409).send({ error: '工作区或点位已变更，请重新预览。' })
    }
    const job: DatabaseExportJob = {
      id: randomUUID(), request, status: 'running', filename: '', expiresAt: null, error: null, bytes: 0,
      devices: plan.devices.map(({ deviceId, name }) => ({
        deviceId, name, totalRawRows: 0, exportedRawRows: 0, exportedTimestamps: 0, done: false,
      })),
    }
    const entry: Entry = { job, directory: '', controller: new AbortController(), done: Promise.resolve(), readers: 0 }
    jobs.set(job.id, entry)
    entry.done = generate(entry, sink, plan)
    return reply.code(202).send(job)
  })

  const route = base + '/jobs/:id'
  app.get(route, async (req, reply) => lookup(req, reply)?.job)
  app.post(route + '/cancel', async (req, reply) => {
    const entry = lookup(req, reply)
    if (!entry) return
    if (active(entry)) entry.controller.abort()
    return entry.job
  })
  app.delete(route, async (req, reply) => {
    const entry = lookup(req, reply)
    if (!entry) return
    if (!await forget(entry)) return reply.code(409).send({ error: '文件仍在使用，请稍后再试。' })
    return { ok: true }
  })
  app.get(route + '/download', { compress: false }, async (req, reply) => {
    const entry = lookup(req, reply)
    if (!entry) return
    const { job } = entry
    if (job.status !== 'done') return reply.code(409).send({ error: '文件尚未生成。' })
    const mime = job.filename.endsWith('.zip') ? 'application/zip'
      : job.request.format === 'csv' ? 'text/csv; charset=utf-8' : 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet'
    entry.readers++
    const file = createReadStream(join(entry.directory, job.filename))
    file.once('close', () => { entry.readers-- })
    return reply.type(mime).header('Content-Length', job.bytes)
      .header('Content-Disposition', "attachment; filename*=UTF-8''" + encodeURIComponent(job.filename)).send(file)
  })
}
