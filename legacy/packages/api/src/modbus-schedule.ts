import { createHash } from 'node:crypto'
import type { FastifyInstance } from 'fastify'
import type { ConfigStore } from '../../config/src/index.ts'
import { effectiveFrameGapMs, rtuT35Ms, type DevicePollStats } from '../../core/src/modbus-schedule.ts'

type ScheduleConfig = Pick<ConfigStore, 'getObject' | 'getConfigurationReadinessStatus' | 'getObjectModbusSchedule' | 'updateObjectModbusSchedule'>
type SchedulePoller = { getScheduleStats?: (id: number) => DevicePollStats }

function scheduleSnapshot(cfg: ScheduleConfig, id: number) {
  const plan = cfg.getObjectModbusSchedule(id)
  const device = cfg.getObject(id)
  if (!device) throw Object.assign(new Error('设备不存在。'), { statusCode: 404 })
  const bitsPerCharacter = 1 + device.dataBits + device.stopBits + (device.parity === 'none' ? 0 : 1)
  const version = createHash('sha256').update(JSON.stringify([plan, bitsPerCharacter, device.mode])).digest('hex')
  return {
    ...plan, version, bitsPerCharacter,
    computed: {
      rtuT35Ms: rtuT35Ms(plan.baudRate),
      effectiveFrameGapMs: effectiveFrameGapMs(plan.transport, plan.baudRate, plan.timing.frameGapMs),
    },
  }
}

/** The offline preview has no poller, so it exposes only the shared GET contract. */
export function registerModbusSchedule(app: FastifyInstance, cfg: ScheduleConfig, poller?: SchedulePoller) {
  const path = '/api/monitor_objects/:id/modbus-schedule'
  app.get<{ Params: { id: string }; Querystring: { stats?: string } }>(path, async (req, reply) => {
    try {
      const id = Number(req.params.id)
      const stats = poller?.getScheduleStats?.(id) ?? null
      if (req.query.stats === '1') return { deviceId: id, stats }
      return { ...scheduleSnapshot(cfg, id), stats, readOnly: !poller }
    } catch (error: any) {
      return reply.code([400, 404].includes(error?.statusCode) ? error.statusCode : 500).send({ error: error?.message ?? '读取 Modbus 调度配置失败。' })
    }
  })
  if (!poller) return
  app.put<{ Params: { id: string }; Body: { version?: string } }>(path, async (req, reply) => {
    const state = cfg.getConfigurationReadinessStatus?.()
    if (state?.version === 1 && state.phase === 'quarantined' && state.failure === 'connection-quarantined') {
      return reply.code(503).send({ error: '配置连接已隔离，本次保存未执行。请管理员核查并恢复，勿重复保存。', version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied' })
    }
    try {
      const id = Number(req.params.id)
      if (req.body?.version !== undefined && req.body.version !== scheduleSnapshot(cfg, id).version) {
        return reply.code(409).send({ error: '设备时序或分组已有变化，请重新加载后再编辑。' })
      }
      const updated = cfg.updateObjectModbusSchedule(id, req.body)
      return { ...scheduleSnapshot(cfg, id), device: updated.device, stats: poller.getScheduleStats?.(id) ?? null }
    } catch (error: any) {
      return reply.code([400, 404, 409].includes(error?.statusCode) ? error.statusCode : 500).send({ error: error?.message ?? '保存 Modbus 调度配置失败。' })
    }
  })
}
