import type { FastifyInstance } from 'fastify'
import type { ConfigStore } from '../../config/src/index.ts'

export function registerGroupSettings(
  app: FastifyInstance,
  cfg: Pick<ConfigStore, 'getGroupSettings' | 'updateGroupSettings'> & Partial<Pick<ConfigStore, 'insertGroupPoint' | 'deleteGroupPoint' | 'getConfigurationReadinessStatus'>>,
) {
  const id = (raw: string) => /^[1-9]\d*$/.test(raw) && Number.isSafeInteger(Number(raw)) ? Number(raw) : 0
  const quarantined = () => {
    const state = cfg.getConfigurationReadinessStatus?.()
    return state?.version === 1 && state.phase === 'quarantined' && state.failure === 'connection-quarantined'
  }
  app.get('/api/groups/:id/settings', async (request, reply) => {
    try { return cfg.getGroupSettings(id((request.params as { id: string }).id)) }
    catch (error: any) { return reply.code([400, 404, 409].includes(error?.statusCode) ? error.statusCode : 500).send({ error: [400, 404, 409].includes(error?.statusCode) ? error.message : '分组快照读取失败，请重试或核对配置。' }) }
  })
  app.put('/api/groups/:id/settings', async (request, reply) => {
    try { return cfg.updateGroupSettings(id((request.params as { id: string }).id), request.body) }
    catch (error: any) { return reply.code([400, 404, 409].includes(error?.statusCode) ? error.statusCode : 500).send({ error: [400, 404, 409].includes(error?.statusCode) ? error.message : '保存结果待核实，请核对配置，勿自动重复保存。' }) }
  })
  if (cfg.insertGroupPoint) {
    app.post('/api/groups/:id/points/insert', async (request, reply) => {
      if (quarantined()) return reply.code(503).send({ error: '配置连接已隔离，本次保存未执行。请管理员核查并恢复，勿重复保存；之前请求结果仍须单独核实。', version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied' })
      try { return cfg.insertGroupPoint!(id((request.params as { id: string }).id), request.body) }
      catch (error: any) { return reply.code([400, 404, 409].includes(error?.statusCode) ? error.statusCode : 500).send({ error: [400, 404, 409].includes(error?.statusCode) ? error.message : '点位保存结果待核实，请核对配置，勿自动重复提交。' }) }
    })
  }
  if (cfg.deleteGroupPoint) {
    app.post('/api/groups/:id/points/delete', async (request, reply) => {
      if (quarantined()) return reply.code(503).send({ error: '配置连接已隔离，本次删除未执行。请管理员核查并恢复，先前请求结果仍须单独核实；勿自动重删。', version: 1, code: 'CONFIG_WRITE_NOT_STARTED', outcome: 'not-applied' })
      try { return cfg.deleteGroupPoint!(id((request.params as { id: string }).id), request.body) }
      catch (error: any) { return reply.code([400, 404, 409].includes(error?.statusCode) ? error.statusCode : 500).send({ error: [400, 404, 409].includes(error?.statusCode) ? error.message : '点位删除结果待核实，请核对配置，勿自动重复删除。' }) }
    })
  }
}
