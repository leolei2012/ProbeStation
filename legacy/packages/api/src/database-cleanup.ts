import { createHash } from 'node:crypto'
import type { FastifyInstance, FastifyRequest } from 'fastify'
import type { ConfigStore } from '../../config/src/index.ts'
import { validRetentionSeconds } from '../../core/src/retention-policy.ts'
import type { DuckDBStore } from '../../store/src/index.ts'

type Store = Pick<DuckDBStore,
  'withHistoryRead' | 'historyScope' | 'retentionCheckMs' | 'getRetentionSeconds' | 'setRetentionSeconds' |
  'setDeviceRetentionSeconds' | 'previewHistoryCleanup' | 'confirmHistoryCleanup' | 'checkpointHistory'>
type Devices = Pick<ConfigStore, 'listObjects'>

function check(ok: unknown, message: string, statusCode = 400): asserts ok {
  if (!ok) throw Object.assign(new Error(message), { statusCode })
}
function input(req: FastifyRequest, fields: string[]) {
  const data = req.body
  check(data && typeof data === 'object' && !Array.isArray(data)
    && Object.keys(data).length === fields.length && fields.every(key => Object.hasOwn(data, key)), '请检查请求字段。')
  return data as Record<string, unknown>
}
export async function databaseWrite(req: FastifyRequest) {
  let valid = req.headers['x-probestation-config'] === '1'
  const origin = req.headers.origin
  if (origin !== undefined) {
    try { valid = valid && new URL(origin).host === req.headers.host } catch { valid = false }
  }
  check(valid, '请从数据库管理页面确认操作。', 403)
}

export function registerDatabaseCleanup(app: FastifyInstance, cfg: Devices, store: Store) {
  const current = () => {
    const globalSeconds = store.getRetentionSeconds()
    const devices = cfg.listObjects().map(d => ({ id: d.id, name: d.name, seconds: d.dataRetainSeconds ?? null }))
      .sort((a, b) => a.id - b.id)
    const revision = createHash('sha256').update(JSON.stringify([store.historyScope, globalSeconds, devices])).digest('hex')
    return { revision, globalSeconds, devices, checkMs: store.retentionCheckMs }
  }
  const verify = (revision: unknown) => {
    const state = current()
    check(revision === state.revision, '设备或保留策略已变化，请刷新后重新确认。', 409)
    return state
  }
  const options = { bodyLimit: 65536, preHandler: databaseWrite }
  app.get('/api/database/retention', async (_request, reply) => {
    reply.header('Cache-Control', 'no-store')
    return store.withHistoryRead(async () => current())
  })
  app.put('/api/database/retention', options, async req => {
    const { revision, deviceId, seconds, confirmed } = input(req, ['revision', 'deviceId', 'seconds', 'confirmed'])
    check(confirmed === true, '请核对并确认保留策略。')
    const ensure = () => { verify(revision) }
    if (deviceId === null) {
      check(validRetentionSeconds(seconds), '全局保留时长必须为非负整数秒。')
      await store.setRetentionSeconds(seconds, ensure)
    } else {
      check(typeof deviceId === 'number' && Number.isSafeInteger(deviceId) && deviceId > 0, '设备编号无效。')
      check(seconds === null || validRetentionSeconds(seconds), '设备保留时长无效。')
      await store.setDeviceRetentionSeconds(deviceId, seconds, ensure)
    }
    return current()
  })

  app.post('/api/database/cleanup/preview', options, async req => {
    const { revision, deviceIds, startMs, endMs } = input(req, ['revision', 'deviceIds', 'startMs', 'endMs'])
    verify(revision)
    // Historical device IDs can outlive the configuration. The store validates all IDs,
    // and only issues a usable token if the selected history actually exists.
    check(Array.isArray(deviceIds) && deviceIds.length, '请选择需要清理的设备。')
    check(typeof startMs === 'number' && typeof endMs === 'number', '请填写有效时间范围。')
    return store.previewHistoryCleanup({ deviceIds, startMs, endMs })
  })
  app.post('/api/database/cleanup/execute', options, async req => {
    const { revision, token, confirmedRows, confirmed } = input(req, ['revision', 'token', 'confirmedRows', 'confirmed'])
    verify(revision)
    check(confirmed === true && typeof token === 'string' && token && typeof confirmedRows === 'number' && Number.isSafeInteger(confirmedRows) && confirmedRows > 0, '请先预览并确认删除行数。')
    return store.confirmHistoryCleanup(token, confirmedRows)
  })
  app.post('/api/database/checkpoint', options, async req => {
    const { revision } = input(req, ['revision'])
    verify(revision)
    return store.checkpointHistory()
  })
}
