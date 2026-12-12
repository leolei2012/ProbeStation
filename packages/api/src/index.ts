import { registerRecordingAttention } from './recording-attention.ts'
import { registerAlarmSettings } from './alarm-settings.ts'
import { registerPersistenceStatus } from './persistence-status.ts'
import { registerRegisterWrite } from './register-write.ts'
import { registerOtaUpgrade } from './ota-upgrade.ts'
import { registerLogCleanup } from './log-cleanup.ts'
import { validSlaveId } from '../../core/src/sample-source.ts'
import type { Context } from 'cordis'
import type {} from './events.ts'
import z from 'schemastery'
import Fastify, { type FastifyInstance } from 'fastify'
import websocket from '@fastify/websocket'
import fastifyStatic from '@fastify/static'
import compress from '@fastify/compress'
import { existsSync, statSync } from 'node:fs'
import { resolve } from 'node:path'
import { registerWidth } from '@probebench/core'
import { effectiveFrameGapMs, rtuT35Ms } from '../../core/src/modbus-schedule.ts'
import { registerSlave } from './slave.ts'
import { registerAssistant } from './assistant.ts'
import { registerCurve } from './curve.ts'
import { registerConfigBackup } from './config-backup.ts'
import { registerSerialPorts } from './serial-ports.ts'
import { registerHistoryExport } from './history-export.ts'
import { registerPointDiagnostics } from './point-diagnostics.ts'
import { registerDiagnosticsCleanup } from './diagnostics-cleanup.ts'
import { registerPointsImport } from './points-import.ts'
import { registerPointSettings } from './point-settings.ts'
import { registerDeviceSettings } from './device-settings.ts'
import { registerGroupSettings } from './group-settings.ts'
import { registerActivationSettings } from './activation-settings.ts'
import { registerReadiness } from './readiness.ts'
import { registerNetworkSettings } from './network-settings.ts'
import { DEFAULT_RUNTIME_NETWORK_CONFIG, type RuntimeNetworkConfig } from '../../core/src/runtime-config.ts'
import { registerResourceCleanup } from '../../core/src/resource-close.ts'

export const name = 'api'
export const inject = ['config', 'store', 'poller', 'sink', 'importer', 'ota']

export interface Config {
  host: string
  port: number
  staticDir?: string
  dataDir?: string
  runtimeConfig?: RuntimeNetworkConfig
  onRestartRequested?: (next: RuntimeNetworkConfig) => void
}
export const Config: z<Config> = z.object({
  host: z.string().default('0.0.0.0'),
  port: z.number().default(9090),
  staticDir: z.string(),
  dataDir: z.string().default('data'),
  runtimeConfig: z.any(),
  onRestartRequested: z.any(),
})

/** REST + WebSocket API over Fastify, mirroring the legacy Monitor endpoints. */
export function apply(ctx: Context, config: Config): void {
  const app: FastifyInstance = Fastify()
  let disposed = false
  const cfg = (ctx as any).config
  const store = (ctx as any).store
  const poller = (ctx as any).poller
  const sink = (ctx as any).sink
  const importer = (ctx as any).importer
  const ota = (ctx as any).ota
  const dataDir = config.dataDir ?? 'data'

  const sockets = new Set<any>()
  const lastSeen = new Map<any, number>()
  const removeSocket = (socket: any): void => {
    sockets.delete(socket)
    lastSeen.delete(socket)
  }
  const safeSend = (socket: any, message: string): boolean => {
    if (socket.readyState !== 1) { removeSocket(socket); return false }
    try { socket.send(message); return true } catch { removeSocket(socket); try { socket.terminate() } catch { /* ignore */ }; return false }
  }
  const broadcast = (message: string): void => { for (const socket of [...sockets]) safeSend(socket, message) }
  const socketSweep = setInterval(() => {
    const cutoff = Date.now() - 60_000
    for (const socket of [...sockets]) {
      if ((lastSeen.get(socket) ?? 0) >= cutoff && socket.readyState === 1) continue
      removeSocket(socket)
      try { socket.terminate() } catch { /* ignore */ }
    }
  }, 15_000)
  if (typeof socketSweep.unref === 'function') socketSweep.unref()
  const closeSockets = (): void => {
    clearInterval(socketSweep)
    for (const socket of [...sockets]) { removeSocket(socket); try { socket.terminate() } catch { /* ignore */ } }
  }
  // Register before asynchronous bootstrap: failures may occur before route-level onClose exists.
  registerResourceCleanup(ctx, [cfg, store, poller], async () => { disposed = true; closeSockets(); await app.close() })

  // 压缩 + 所有路由 + WebSocket + 静态托管，都放进同一个异步 register：
  // compress 必须「await 注册完成后」再定义路由，onRoute 钩子才会对后续路由生效。
  void app.register(async (fastify: any) => {
    await fastify.register(compress, { global: true }) // gzip/brotli 压缩响应（静态资源 + API）

    fastify.get('/health', async () => ({ status: 'ok', version: '0.1.0' }))
    registerReadiness(fastify, () => !disposed && typeof store?.getSamplePersistenceStatus === 'function' ? store : undefined,
      () => !disposed && typeof cfg?.getConfigurationReadinessStatus === 'function' ? cfg : undefined)
    registerNetworkSettings(fastify, {
      dataDir,
      activeConfig: config.runtimeConfig ?? {
        ...DEFAULT_RUNTIME_NETWORK_CONFIG,
        webHost: config.host === '127.0.0.1' ? '127.0.0.1' : '0.0.0.0',
        webPort: config.port,
      },
      onRestartRequested: config.onRestartRequested,
    })
    registerRecordingAttention(fastify, () => ctx.get('mcp', false) as any)
    registerPersistenceStatus(fastify, () => typeof store?.getSamplePersistenceStatus === 'function' ? store : undefined)
    registerSerialPorts(fastify)
    registerAssistant(fastify, { cfg, store, poller }, dataDir)
    registerCurve(fastify, cfg, store)
    registerPointDiagnostics(fastify, cfg)
    registerPointSettings(fastify, cfg)
    registerAlarmSettings(fastify, cfg)
    registerGroupSettings(fastify, cfg)
    registerActivationSettings(fastify, cfg, { syncSlaves: async () => ctx.get('deviceSlaves', false)?.sync() })
    registerDeviceSettings(fastify, cfg, { reconnect: id => poller.reconnectDevice(id), syncSlaves: async () => ctx.get('deviceSlaves', false)?.sync() })
    registerConfigBackup(fastify, cfg)
    registerSlave(fastify, ctx.get('slave', false))

    // ── 固件上传（OTA，PRD 07）──────────────────────────────
    fastify.addContentTypeParser('application/octet-stream', { parseAs: 'buffer' }, (_req: any, body: any, done: any) => done(null, body))
    fastify.addContentTypeParser('application/vnd.openxmlformats-officedocument.spreadsheetml.sheet', { parseAs: 'buffer' }, (_req: any, body: any, done: any) => done(null, body))
    fastify.get('/api/firmwares', async () => ota.listFirmwares())
    fastify.delete('/api/firmwares/:id', async (req: any) => ota.deleteFirmware(Number((req.params as any).id)))
    fastify.post('/api/firmware/upload', async (req: any, reply: any) => {
      const name = String((req.query as any)?.name ?? 'firmware')
      const version = String((req.query as any)?.version ?? '')
      const content = req.body as Buffer
      if (!Buffer.isBuffer(content) || content.length === 0) return reply.code(400).send({ error: 'empty firmware body' })
      return ota.uploadFirmware(name, version, content)
    })
    fastify.get('/api/ota/status', async (req: any, reply: any) => {
      reply.header('Cache-Control', 'no-store')
      return ota.getStatus(Number(req.query.device_id), typeof req.query.task_id === 'string' ? req.query.task_id : undefined)
    })
    registerOtaUpgrade(fastify, ota)
    fastify.post('/api/ota/abort', async (req: any) => ota.abort((req.body as any).device_id))

    // ── Objects ─────────────────────────────────────────────
    fastify.get('/api/monitor_objects', async () => {
      const objects = cfg.listObjects()
      const states = new Map((poller.listConnectionStates?.() ?? []).map((s: any) => [s.objectId, s.connected]))
      return objects.map((o: any) => ({ ...o, connected: states.get(o.id) ?? false }))
    })
    fastify.post('/api/monitor_objects', async (req: any, reply: any) => {
      const state = cfg.getConfigurationReadinessStatus?.()
      if (state?.version === 1 && state.phase === 'quarantined' && state.failure === 'connection-quarantined') return reply.code(503).send({ error: '配置连接已隔离，本次保存未执行。请管理员核查并恢复，勿重复保存；之前请求结果仍须单独核实。', version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied' })
      const b = req.body as any
      const device = cfg.createObject(b.name, b.ip, b.port, b.mode ?? 'master', {
        transport: b.transport, serialPath: b.serialPath, baudRate: b.baudRate,
        parity: b.parity, stopBits: b.stopBits, dataBits: b.dataBits, flowControl: b.flowControl,
        slaveId: b.slaveId, pollIntervalMs: b.pollIntervalMs, timeoutMs: b.timeoutMs, dataRetainSeconds: b.dataRetainSeconds,
      })
      await ctx.get('deviceSlaves', false)?.sync(); return device
    })
    fastify.get('/api/monitor_objects/:id/clone-preview', async (req: any, reply: any) => {
      try { return cfg.getObjectClonePreview(Number((req.params as any).id)) }
      catch (error: any) { return reply.code([400, 404, 409].includes(error?.statusCode) ? error.statusCode : 500).send({ error: error?.message ?? '读取复制预览失败。' }) }
    })
    fastify.post('/api/monitor_objects/:id/clone', async (req: any, reply: any) => {
      const state = cfg.getConfigurationReadinessStatus?.()
      if (state?.version === 1 && state.phase === 'quarantined' && state.failure === 'connection-quarantined') return reply.code(503).send({ error: '配置连接已隔离，本次复制未执行。请管理员核查并恢复，勿重复提交；之前请求结果仍须单独核实。', version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied' })
      try {
        const result = cfg.cloneObject(Number((req.params as any).id), req.body)
        await ctx.get('deviceSlaves', false)?.sync()
        return result
      } catch (error: any) {
        return reply.code([400, 404, 409].includes(error?.statusCode) ? error.statusCode : 500).send({ error: [400, 404, 409].includes(error?.statusCode) ? error.message : '复制设备结果待核实，请核对设备列表，勿重复提交。' })
      }
    })
    fastify.get('/api/monitor_objects/:id/dashboard', async (req: any, reply: any) => {
      try { return { layout: cfg.getDashboardLayout(Number((req.params as any).id)) } }
      catch (error: any) { return reply.code([400, 404].includes(error?.statusCode) ? error.statusCode : 500).send({ error: error?.message ?? '读取看板布局失败。' }) }
    })
    fastify.put('/api/monitor_objects/:id/dashboard', async (req: any, reply: any) => {
      const state = cfg.getConfigurationReadinessStatus?.()
      if (state?.version === 1 && state.phase === 'quarantined' && state.failure === 'connection-quarantined') return reply.code(503).send({ error: '配置连接已隔离，看板保存未执行。', version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied' })
      try { return { layout: cfg.saveDashboardLayout(Number((req.params as any).id), req.body) } }
      catch (error: any) { return reply.code([400, 404].includes(error?.statusCode) ? error.statusCode : 500).send({ error: error?.message ?? '保存看板布局失败。' }) }
    })
    fastify.get('/api/monitor_objects/:id/modbus-schedule', async (req: any, reply: any) => {
      try {
        const data = cfg.getObjectModbusSchedule(Number((req.params as any).id))
        return {
          ...data,
          computed: {
            rtuT35Ms: rtuT35Ms(data.baudRate),
            effectiveFrameGapMs: effectiveFrameGapMs(data.transport, data.baudRate, data.timing.frameGapMs),
          },
        }
      } catch (error: any) {
        return reply.code([400, 404].includes(error?.statusCode) ? error.statusCode : 500).send({ error: error?.message ?? '读取 Modbus 调度配置失败。' })
      }
    })
    fastify.put('/api/monitor_objects/:id/modbus-schedule', async (req: any, reply: any) => {
      const state = cfg.getConfigurationReadinessStatus?.()
      if (state?.version === 1 && state.phase === 'quarantined' && state.failure === 'connection-quarantined') return reply.code(503).send({ error: '配置连接已隔离，本次保存未执行。请管理员核查并恢复，勿重复保存。', version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied' })
      try {
        const id = Number((req.params as any).id)
        const updated = cfg.updateObjectModbusSchedule(id, req.body)
        return {
          ...updated,
          computed: {
            rtuT35Ms: rtuT35Ms(updated.device.baudRate),
            effectiveFrameGapMs: effectiveFrameGapMs(updated.device.transport, updated.device.baudRate, updated.timing.frameGapMs),
          },
        }
      } catch (error: any) {
        return reply.code([400, 404, 409].includes(error?.statusCode) ? error.statusCode : 500).send({ error: error?.message ?? '保存 Modbus 调度配置失败。' })
      }
    })
    fastify.put('/api/monitor_objects/:id', async (req: any) => {
      const id = Number((req.params as any).id)
      const updated = cfg.updateObject(id, req.body as any)
      await poller.reconnectDevice(id)
      await ctx.get('deviceSlaves', false)?.sync()
      // 编辑参数后重建对应监听或连接
      return updated
    })
    fastify.delete('/api/monitor_objects/:id', async (req: any, reply: any) => {
      const state = cfg.getConfigurationReadinessStatus?.()
      if (state?.version === 1 && state.phase === 'quarantined' && state.failure === 'connection-quarantined') return reply.code(503).send({ error: '配置连接已隔离，本次删除未执行。请管理员核查并恢复，先前请求结果仍须单独核实；勿自动重删。', version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied' })
      cfg.deleteObject(Number((req.params as any).id)); await ctx.get('deviceSlaves', false)?.sync(); return { ok: true }
    })
    fastify.post('/api/monitor_objects/:id/toggle', async (req: any) => { const result = cfg.toggleObject(Number(req.params.id)); await ctx.get('deviceSlaves', false)?.sync(); return result })
    fastify.get('/api/monitor_objects/:id/slave', async (req: any) => {
      if (!ctx.get('deviceSlaves', false)) throw Object.assign(new Error('从站服务未启用'), { statusCode: 503 })
      await ctx.get('deviceSlaves', false).sync(); return ctx.get('deviceSlaves', false).status(Number(req.params.id))
    })

    // ── Modbus diagnostics ─────────────────────────────────
    registerDiagnosticsCleanup(fastify, poller)
    fastify.get('/api/monitor_objects/:id/diagnostics', async (req: any) =>
      poller.getDeviceDiagnostics(Number((req.params as any).id)))
    fastify.get('/api/monitor_objects/:id/frames', async (req: any) => {
      const raw = Number((req.query as any)?.limit ?? 200)
      const limit = Number.isFinite(raw) ? Math.max(0, Math.min(2000, Math.trunc(raw))) : 200
      return poller.getDeviceFrames(Number((req.params as any).id), limit)
    })
    fastify.post('/api/monitor_objects/:id/frames/clear', async (req: any) => {
      poller.clearDeviceDiagnostics(Number((req.params as any).id))
      return { ok: true }
    })

    // ── Groups ──────────────────────────────────────────────
    fastify.get('/api/monitor_objects/:id/groups', async (req: any) => cfg.listGroups(Number((req.params as any).id)))
    fastify.post('/api/monitor_objects/:id/groups', async (req: any, reply: any) => {
      const state = cfg.getConfigurationReadinessStatus?.()
      if (state?.version === 1 && state.phase === 'quarantined' && state.failure === 'connection-quarantined') return reply.code(503).send({ error: '配置连接已隔离，本次保存未执行。请管理员核查并恢复，勿重复保存；之前请求结果仍须单独核实。', version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied' })
      const oid = Number((req.params as any).id)
      const b = req.body as any
      return cfg.createGroupWithRegisters(oid, b.name, b.functionCode ?? 3, b.startAddress ?? 0, b.quantity ?? 1, b.mode ?? 'read', b.slaveId ?? 1, { isActive: b.isActive })
    })
    fastify.put('/api/groups/:id', async (req: any) => cfg.updateGroup(Number((req.params as any).id), req.body as any))
    fastify.delete('/api/groups/:id', async (req: any) => { cfg.deleteGroup(Number((req.params as any).id)); return { ok: true } })
    fastify.post('/api/groups/:id/toggle-pause', async (req: any) => cfg.toggleGroup(Number((req.params as any).id)))

    // ── Registers ───────────────────────────────────────────
    fastify.get('/api/groups/:gid/registers', async (req: any) => cfg.listRegisters(Number((req.params as any).gid)))
    fastify.post('/api/groups/:gid/registers', async (req: any) => {
      const gid = Number((req.params as any).gid)
      const g = cfg.getGroup(gid)
      const b = req.body as any
      return cfg.createRegister(gid, g.objectId, b.alias ?? null, b.functionCode ?? 3, b.startAddress, b.dataType ?? 'int16')
    })
    fastify.put('/api/registers/:id', async (req: any) => {
      const id = Number((req.params as any).id)
      const b = req.body as any
      const reg = cfg.getRegister(id)
      if (reg && typeof b.dataType === 'string') {
        const grp = cfg.getGroup(reg.groupId)
        if (grp && reg.startAddress + registerWidth(b.dataType) > grp.startAddress + grp.quantity) {
          return { code: 400, error: 'dataType spans beyond the group poll range' }
        }
      }
      return cfg.updateRegister(id, b)
    })
    fastify.delete('/api/registers/:id', async (req: any) => { cfg.deleteRegister(Number((req.params as any).id)); return { ok: true } })

    // ── 点表导入（语义批量更新） ────────────────────────────
    registerPointsImport(fastify, cfg)

    // ── 点表 xlsx（分组=sheet）导出 / 导入 ──────────────────
    fastify.get('/api/monitor_objects/:id/points/book', async (req: any, reply: any) => {
      const id = Number((req.params as any).id)
      const { buffer, filename } = await sink.exportPointSheet(id)
      reply.header('Content-Type', 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet')
      reply.header('Content-Disposition', 'attachment; filename=' + encodeURIComponent(filename))
      return buffer
    })
    fastify.post('/api/monitor_objects/:id/points/book', async (req: any, reply: any) => {
      const id = Number((req.params as any).id)
      if (!Buffer.isBuffer(req.body)) return reply.code(400).send({ error: 'expected xlsx binary body' })
      const state = cfg.getConfigurationReadinessStatus?.()
      if (state?.version === 1 && state.phase === 'quarantined' && state.failure === 'connection-quarantined') {
        const error = '配置连接已隔离，本次导入未执行。请管理员核查并恢复，先前请求结果仍须单独核实；勿重复导入。'
        return reply.code(503).send({ error, version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied', report: { groups: 0, registers: 0, errors: [error], warnings: [] } })
      }
      const res = await sink.importPointBook(id, req.body, true)
      return res
    })

    // ── Write ───────────────────────────────────────────────
    registerRegisterWrite(fastify, cfg, poller)

    // ── Import ─────────────────────────────────────────────
    fastify.post('/api/monitor_objects/:id/import', async (req: any) => {
      const id = Number((req.params as any).id)
      const b = req.body as any
      const content = Buffer.from(b.content ?? '', 'base64')
      return importer.import(id, b.filename ?? 'import.mbp', content)
    })

    // ── Logs ───────────────────────────────────────────────
    fastify.get('/api/logs', async (req: any) => cfg.listLogs(Number((req.query as any).limit ?? 100)))
    registerLogCleanup(fastify, cfg)
    fastify.post('/api/logs/clear', async () => { cfg.clearLogs(); return { ok: true } })

    // ── Alarm rules ────────────────────────────────────────
    fastify.get('/api/rules', async () => cfg.listRules())
    fastify.post('/api/rules', async (req: any) => {
      const b = req.body as any
      return cfg.createRule(b.registerId, b.operator ?? '>', b.threshold ?? 0, b.message ?? null)
    })
    fastify.delete('/api/rules/:id', async (req: any) => { cfg.deleteRule(Number((req.params as any).id)); return { ok: true } })
    fastify.put('/api/rules/:id', async (req: any) => cfg.updateRule(Number(req.params.id), { registerId: req.body?.registerId, operator: req.body?.operator, threshold: req.body?.threshold, message: req.body?.message ?? null }))

    // ── Retention ───────────────────────────────────────────
    fastify.get('/api/retention', async () => ({ retention_seconds: store.getRetentionSeconds() }))
    fastify.post('/api/retention', async (req: any) => {
      const seconds = Number((req.body as any).retention_seconds)
      if (!Number.isInteger(seconds) || seconds < 0) return { code: 400, error: 'retention_seconds must be a non-negative integer' }
      store.setRetentionSeconds(seconds)
      return { ok: true, retention_seconds: store.getRetentionSeconds() }
    })

    // ── Data stats ─────────────────────────────────────────
    const fileSize = (p: string): number | null => { try { return existsSync(p) ? statSync(p).size : null } catch { return null } }
    fastify.get('/api/stats', async () => {
      const history = await store.stats()
      const objects = cfg.listObjects()
      const nameById = new Map(objects.map((o: any) => [o.id, o.name]))
      const enriched = {
        ...history,
        byDevice: history.byDevice.map((d: any) => ({ ...d, name: nameById.get(d.objectId) ?? ('#' + d.objectId) })),
      }
      const dataRoot = resolve(dataDir)
      return {
        history: enriched,
        metadata: cfg.metadataStats(),
        retention: { retention_seconds: store.getRetentionSeconds() },
        files: {
          config_db: fileSize(resolve(dataRoot, 'config.db')),
          poll_duckdb: fileSize(resolve(dataRoot, 'poll.duckdb')),
          poll_duckdb_wal: fileSize(resolve(dataRoot, 'poll.duckdb.wal')),
        },
        workspace: dataRoot,
      }
    })

    // ── Export ─────────────────────────────────────────────
    registerHistoryExport(fastify, sink, { dataDir })

    // ── Data ────────────────────────────────────────────────
    fastify.get('/api/monitor_objects/:id/latest', async (req: any) => store.getLatestByObjectAll(Number((req.params as any).id)))
    fastify.get('/api/monitor_objects/:id/stats', async (req: any) => store.statsByObject(Number((req.params as any).id)))
    fastify.get('/api/data/query', async (req: any, reply: any) => {
      const q = req.query as any
      const area = String(q.area ?? '')
      if (!['coil', 'discrete-input', 'holding-register', 'input-register'].includes(area)) return reply.code(400).send({ error: 'area is required' })
      if (q.slave_id !== undefined && (typeof q.slave_id !== 'string' || !/^\d+$/.test(q.slave_id) || !validSlaveId(Number(q.slave_id)))) return reply.code(400).send({ error: 'slave_id 无效' })
      const limit = Number(q.limit ?? 0)
      return store.query(Number(q.object_id), Number(q.address), String(q.start), String(q.end), area, limit > 0 ? limit : undefined, q.slave_id === undefined ? undefined : Number(q.slave_id))
    })
    fastify.get('/api/data/object', async (req: any) => {
      const q = req.query as any
      const limit = Number(q.limit ?? 0)
      return store.queryObject(Number(q.object_id), String(q.start), String(q.end), limit > 0 ? limit : undefined)
    })
    // 分页版：按时间戳分页，返回 { points, total, page, pageSize, hasMore }
    fastify.get('/api/data/object/page', async (req: any) => {
      const q = req.query as any
      const page = Number(q.page ?? 0)
      const pageSize = Number(q.page_size ?? 200)
      return store.queryObjectPage(Number(q.object_id), String(q.start), String(q.end), Number.isFinite(page) ? page : 0, Number.isFinite(pageSize) ? pageSize : 200)
    })

    // ── WebSocket ───────────────────────────────────────────
    await fastify.register(websocket)
    fastify.get('/ws', { websocket: true }, (socket: any) => {
      sockets.add(socket)
      lastSeen.set(socket, Date.now())
      socket.on('message', (raw: any) => {
        lastSeen.set(socket, Date.now())
        try {
          const msg = JSON.parse(String(raw))
          if (msg?.type === 'ping') safeSend(socket, JSON.stringify({ type: 'pong', timestamp: msg.timestamp ?? Date.now() }))
        } catch { /* 忽略非法客户端消息，保持连接 */ }
      })
      socket.on('close', () => removeSocket(socket))
      socket.on('error', () => { removeSocket(socket); try { socket.terminate() } catch { /* ignore */ } })
      safeSend(socket, JSON.stringify({ type: 'latest', data: store.getLatest() }))
      safeSend(socket, JSON.stringify({ type: 'device/status', states: poller.listConnectionStates?.() ?? [] }))
      safeSend(socket, JSON.stringify({ type: 'group-errors', errors: poller.listGroupErrors?.() ?? [] }))
    })

    fastify.addHook('onClose', async () => { closeSockets() })

    // ── 前端静态托管（index.html 禁用旧缓存，带 hash 的 assets 长缓存）──
    if (config.staticDir && existsSync(config.staticDir)) {
      await fastify.register(fastifyStatic, {
        root: resolve(config.staticDir),
        cacheControl: false,
        setHeaders: (res: any, filePath: string) => {
          if (filePath.endsWith('index.html')) {
            res.setHeader('Cache-Control', 'no-store, no-cache, must-revalidate')
          } else if (filePath.includes('assets')) {
            res.setHeader('Cache-Control', 'public, max-age=31536000, immutable')
          } else {
            res.setHeader('Cache-Control', 'no-cache')
          }
        },
      })
      ctx.logger('api').info(`serving frontend from ${config.staticDir}`)
    }
  })

  app.after(async error => {
    if (error) { disposed = true; closeSockets(); throw error }
  })

  // ── 事件中继（同步注册，供 WS 广播） ──────────────────────
  ctx.on('poller/result', ({ objectId, points }) => {
    const msg = JSON.stringify({ type: 'poller/result', objectId, points })
    broadcast(msg)
  })
  ctx.on('rule/trigger', payload => {
    const msg = JSON.stringify({ type: 'rule/trigger', ...payload })
    broadcast(msg)
  })
  ctx.on('poller/group-error', payload => {
    const msg = JSON.stringify({ type: 'group-error', ...payload })
    broadcast(msg)
  })
  ctx.on('poller/group-ok', payload => {
    const msg = JSON.stringify({ type: 'group-ok', ...payload })
    broadcast(msg)
  })
  ctx.on('config/changed', (payload: any) => {
    const msg = JSON.stringify({ type: 'config/changed', ...payload })
    broadcast(msg)
  })
  ctx.on('device/status', payload => {
    const msg = JSON.stringify({ type: 'device/status', ...payload })
    broadcast(msg)
  })

  ctx.provide('api', app)
  ctx.logger('api').info(`REST+WS API registered (host=${config.host}, port=${config.port})`)
}
