import type { FastifyInstance } from 'fastify'
import { deviceWriteRefusal } from '../../core/src/device-write-policy.ts'
import type { OtaEngine, UpgradeRequest } from '../../ota/src/engine.ts'

export function registerOtaUpgrade(app: FastifyInstance, ota: Pick<OtaEngine, 'startUpgrade'>) {
  app.post('/api/ota/upgrade', async (_req, reply) => reply.code(503).header('Cache-Control', 'no-store').send(deviceWriteRefusal()))
  app.post<{ Body: UpgradeRequest }>('/api/ota/upgrade/bound', async (req, reply) => {
    reply.header('Cache-Control', 'no-store')
    const origin = req.headers.origin
    if (req.headers['x-probestation-write'] !== '1' ||
        (origin && origin !== 'http://' + req.headers.host && origin !== 'https://' + req.headers.host)) {
      return reply.code(403).send({ error: '请从本服务的固件界面发起升级。' })
    }
    if (!req.body || typeof req.body.request_id !== 'string') return reply.code(400).send({ error: '缺少固件升级请求 ID。' })
    try {
      return ota.startUpgrade(req.body)
    } catch (error) {
      const failure = error as Error & { statusCode?: number; code?: string }
      return reply.code(failure.statusCode ?? 500).send({ error: failure.message, code: failure.code, ...(failure.statusCode === 503 ? { outcome: 'not-started' } : {}) })
    }
  })
}
