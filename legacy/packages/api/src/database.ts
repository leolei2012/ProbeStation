import type { FastifyInstance } from 'fastify'
import { databaseWrite } from './database-cleanup.ts'
import type { ConfigStore } from '@probebench/config'
import type { DuckDBStore } from '@probebench/store'
import { storageOverview, historyCoverage, sampleStorage } from '../../store/src/database-metrics.ts'
import { experiments, saveExperiment, changeExperiment } from '../../store/src/experiments.ts'

type Fields = Record<string, unknown>
function historyRange(q: Fields) {
  const objectId = Number(q.objectId), startMs = Number(q.startMs), endMs = Number(q.endMs)
  if (![q.objectId, q.startMs, q.endMs].every(v => typeof v === 'number' || (typeof v === 'string' && /^\d+$/.test(v))) ||
    ![objectId, startMs, endMs].every(Number.isSafeInteger) || objectId < 1 || startMs < 0 ||
    endMs <= startMs || endMs > 253402300800000) return null
  return { objectId, startMs, endMs }
}
function details(q: Fields) {
  const title = typeof q.title === 'string' ? q.title.trim() : ''
  const notes = q.notes ?? '', locked = q.locked ?? true
  if (!title || title.length > 160 || typeof notes !== 'string' || notes.length > 16000 || typeof locked !== 'boolean') return null
  return { title, notes, locked }
}

export function registerDatabase(app: FastifyInstance, cfg: ConfigStore, store: DuckDBStore) {
  let timer: ReturnType<typeof setInterval> | undefined
  const measure = () => sampleStorage(store).catch(e => app.log.warn(e, 'Failed to sample history size'))
  app.addHook('onReady', async () => {
    if (!store?.historyPath || store.historyPath === ':memory:') return
    await measure()
    timer = setInterval(measure, 3_600_000)
    timer.unref()
  })
  app.addHook('onClose', async () => { clearInterval(timer) })
  app.get('/api/database/overview', async () => {
    const overview = await storageOverview(store)
    const active = new Map(cfg.listObjects().map(d => [d.id, d]))
    return { ...overview, devices: overview.devices.map(item => {
      const d = active.get(item.id)
      active.delete(item.id)
      return { ...item, retainSeconds: d?.dataRetainSeconds ?? null, archived: !d }
    }).concat([...active.values()].map(d => ({
      id: d.id, retainSeconds: d.dataRetainSeconds, archived: false, count: 0, recent: 0, firstMs: 0, lastMs: 0,
    }))) }
  })
  app.get<{ Querystring: Fields }>('/api/database/coverage', async (req, reply) => {
    const range = historyRange(req.query), page = Number(req.query.page ?? 0)
    const gap = Number(req.query.gapMs ?? 60_000)
    if (!range || !Number.isSafeInteger(gap) || gap < 1 || !Number.isSafeInteger(page) || page < 0 || page > 1e9)
      return reply.code(400).send({ error: '设备、时间范围、间隔阈值或页码无效' })
    return historyCoverage(store, range, gap, page)
  })

  const path = '/api/database/experiments'
  app.get(path, async () => experiments(store))
  app.post<{ Body: Fields }>(path, { preHandler: databaseWrite }, async (req, reply) => {
    const range = historyRange(req.body ?? {}), draft = details(req.body ?? {})
    if (!range || range.endMs > Date.now() + 1 || !draft)
      return reply.code(400).send({ error: '请填写实验名称，选择已结束的时间段' })
    const device = cfg.getObject(range.objectId)
    const connection = !device ? '' : device.transport === 'rtu' ? 'RTU · ' + device.serialPath : 'TCP · ' + device.ip + ':' + device.port
    const saved = await saveExperiment(store, range, draft, device?.name ?? '#' + range.objectId, connection)
    if (!saved) return reply.code(422).send({ error: '该设备在所选时段没有已保存的数据' })
    return reply.code(201).send(saved)
  })
  type ById = { Params: { id: string }; Body: Fields }
  for (const method of ['PUT', 'DELETE'] as const) {
    app.route<ById>({ method, url: path + '/:id', preHandler: databaseWrite, handler: async (req, reply) => {
      const revision = req.body?.revision
      const patch = method === 'PUT' ? details(req.body ?? {}) : null
      if (typeof revision !== 'string' || (method === 'PUT' && !patch))
        return reply.code(400).send({ error: '请检查名称、备注和记录版本' })
      const item = await changeExperiment(store, req.params.id, revision, patch)
      if (!item) return reply.code(409).send({ error: '实验已更改或移除，请刷新。删除前请先解锁。' })
      return item
    } })
  }

  app.get<{ Params: { id: string }; Querystring: { version?: string } }>(path + '/:id/series', async (req, reply) => {
    const [item] = await experiments(store, req.params.id)
    if (!item) return reply.code(404).send({ error: '实验不存在' })
    const start = new Date(item.startMs).toISOString(), end = new Date(item.endMs - 1).toISOString()
    const points = cfg.listHistoricalRegisters(item.objectId, start, end)
    if (!req.query.version) return { points }
    const point = points.find(p => p.versionId === Number(req.query.version))
    if (!point) return reply.code(404).send({ error: '此实验时段内没有该版本的点位' })
    const controller = new AbortController()
    const close = () => { if (!reply.raw.writableEnded) controller.abort() }
    reply.raw.on('close', close)
    try {
      const result = await store.queryRegisterCurve(item.objectId, start, new Date(item.endMs).toISOString(), [point], 1800, controller.signal, true)
      return { point, ...result }
    } finally { reply.raw.off('close', close) }
  })
}
