import { spawn } from 'node:child_process'
import { randomUUID } from 'node:crypto'
import { existsSync } from 'node:fs'
import { join, resolve } from 'node:path'
import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify'
import type { ConfigStore } from '../../config/src/index.ts'
import { isLoopbackAddress } from '../../core/src/runtime-config.ts'
import type { DuckDBStore } from '../../store/src/index.ts'
import { backupRoot, check, createArchive, describeArchive, listArchives, lockedExperiments, readJson, saveJson, verifyArchive } from './database-archive.ts'
import { cancelRestore, queueRestore, restoreStatus } from './database-restore.ts'

type Schedule = { frequency: 'off' | 'daily' | 'weekly'; time: string; day: number }
type Plan = Schedule & { next: number | null; lastSuccess?: number; error?: string }
type Sources = {
  dataDir: string
  cfg: Pick<ConfigStore, 'getConfigurationReadinessStatus'>
  store: Pick<DuckDBStore, 'withHistorySnapshot' | 'withHistoryRead' | 'historyPath'>
  poller?: unknown
}

export function nextBackupAfter(schedule: Schedule, now: number) {
  const { frequency, time, day } = schedule
  check(['off', 'daily', 'weekly'].includes(frequency) && typeof time === 'string' &&
    /^([01]\d|2[0-3]):[0-5]\d$/.test(time) && Number.isInteger(day) && day >= 0 && day <= 6, '请选择有效的备份时间。')
  if (frequency === 'off') return null
  const [hour, minute] = time.split(':').map(Number)
  // All schedule fields are Beijing wall time, independent of host DST.
  const shift = 8 * 3600_000, when = new Date(now + shift)
  if (frequency === 'weekly') when.setUTCDate(when.getUTCDate() + (day + 7 - when.getUTCDay()) % 7)
  when.setUTCHours(hour, minute, 0, 0)
  if (+when - shift <= now) when.setUTCDate(when.getUTCDate() + (frequency === 'weekly' ? 7 : 1))
  return +when - shift
}

async function localOnly(req: FastifyRequest, reply: FastifyReply) {
  reply.header('Cache-Control', 'no-store')
  const { origin, host } = req.headers
  const localHost = /^(localhost|127\.0\.0\.1|\[::1\])(:[0-9]+)?$/i.test(host ?? '')
  if (!isLoopbackAddress(req.ip) || !localHost || (origin && origin !== 'http://' + host && origin !== 'https://' + host)
    || req.headers['x-probestation-backup'] !== '1') {
    return reply.code(403).send({ error: '请在服务器本机使用 localhost 或 127.0.0.1 管理备份。' })
  }
}

function openFolder(path: string) {
  const command = process.platform === 'win32' ? 'explorer.exe' : process.platform === 'darwin' ? 'open' : 'xdg-open'
  return new Promise<void>((resolve, reject) => {
    const processHandle = spawn(command, [path], { stdio: 'ignore', windowsHide: true, shell: false })
    processHandle.once('error', reject)
    processHandle.once('spawn', () => { processHandle.unref(); resolve() })
  })
}

export function registerDatabaseBackups(app: FastifyInstance, { dataDir, cfg, store }: Sources) {
  const path = '/api/database/backups'
  const options = { preHandler: localOnly }
  const planPath = join(dataDir, 'backup-schedule.json')
  let timer: NodeJS.Timeout | undefined
  let busy: Promise<unknown> | undefined
  let preview: { token: string; id: string; expires: number; locks: { count: number; revision: string } } | undefined
  let retryAfter = 0
  const sameDatabase = () => !!store?.historyPath && resolve(store.historyPath) === resolve(dataDir, 'poll.duckdb')
  function plan(): Plan {
    const off: Plan = { frequency: 'off', time: '02:00', day: 1, next: null }
    if (!existsSync(planPath)) return off
    try {
      const value = readJson(planPath)
      nextBackupAfter(value, Date.now())
      check(value.frequency === 'off' ? value.next === null : Number.isSafeInteger(value.next), '自动备份计划损坏。')
      return value
    } catch { return { ...off, error: '无法读取自动备份计划，已暂停自动备份，请重新保存计划。' } }
  }
  function ready() {
    check(sameDatabase() && typeof store?.withHistorySnapshot === 'function' && cfg?.getConfigurationReadinessStatus?.().phase === 'ready',
      '数据库尚未就绪。', 503)
    check(!busy, '正在处理另一项备份任务。', 409)
  }
  async function exclusive<T>(action: () => Promise<T>) {
    ready()
    try {
      const task = Promise.resolve().then(action)
      busy = task
      return await task
    } finally { busy = undefined }
  }
  async function runScheduled(now: number) {
    if (busy || now < retryAfter || !existsSync(planPath)) return
    const schedule = plan()
    if (!schedule.next || schedule.next > now || restoreStatus(dataDir).pending) return
    await exclusive(async () => {
      try {
        await createArchive(dataDir, store, 'project', 'automatic')
        const lastSuccess = Math.max(now, Date.now())
        saveJson(planPath, { ...schedule, lastSuccess, error: undefined, next: nextBackupAfter(schedule, lastSuccess) })
      } catch (error) {
        retryAfter = now + 60 * 60 * 1000
        saveJson(planPath, { ...schedule, error: error instanceof Error ? error.message : String(error) })
      }
    })
  }
  app.addHook('onListen', async () => {
    if (!sameDatabase() || typeof store?.withHistorySnapshot !== 'function' || typeof cfg?.getConfigurationReadinessStatus !== 'function') return
    const tick = () => { void runScheduled(Date.now()).catch(error => app.log.warn(error)) }
    timer = setInterval(tick, 60000)
    timer.unref()
    tick()
  })
  app.addHook('onClose', async () => {
    clearInterval(timer)
    await busy?.catch(() => {})
  })
  app.get(path, options, async () => {
    check(sameDatabase(), '请使用本机工程数据库。', 503)
    return { directory: backupRoot(dataDir), busy: !!busy, schedule: plan(), ...restoreStatus(dataDir), ...listArchives(dataDir) }
  })
  app.post(path + '/create', options, async req => exclusive(async () => {
    const kind = (req.body as any)?.kind
    check(kind === 'history' || kind === 'project', '请选择备份类型。')
    const { id } = await createArchive(dataDir, store, kind, 'manual')
    return { id }
  }))
  app.post(path + '/schedule', options, async req => {
    ready()
    const { frequency, time, day } = (req.body ?? {}) as Schedule
    const next = nextBackupAfter({ frequency, time, day }, Date.now())
    saveJson(planPath, { frequency, time, day, next })
    retryAfter = 0
    return { next }
  })
  app.post(path + '/open', options, async req => {
    check(sameDatabase(), '请使用本机工程数据库。', 503)
    const id = (req.body as any)?.id
    await openFolder(id == null ? backupRoot(dataDir) : describeArchive(dataDir, id).dir)
    return { opened: true }
  })
  app.post(path + '/verify', options, async req => exclusive(async () => {
    preview = undefined
    const { id } = await verifyArchive(dataDir, (req.body as any)?.id)
    const locks = await store.withHistoryRead(lockedExperiments)
    return preview = { token: randomUUID(), id, expires: Date.now() + 10 * 60 * 1000, locks }
  }))
  app.post(path + '/restore', options, async req => exclusive(async () => {
    const { token, id, confirmed, acceptLocked } = (req.body ?? {}) as Record<string, unknown>
    check(preview && preview.expires > Date.now() && preview.token === token && preview.id === id && confirmed === true,
      '请重新校验并确认恢复。', 409)
    const { locks } = preview
    check(!locks.count || acceptLocked === true, '请确认已锁定实验的保留方式。', 409)
    preview = undefined
    await verifyArchive(dataDir, id)
    check((await store.withHistoryRead(lockedExperiments)).revision === locks.revision, '已锁定的实验发生变化，请重新校验。', 409)
    queueRestore(dataDir, id, locks.revision)
    return { pending: true }
  }))
  app.post(path + '/cancel', options, async req => {
    ready()
    const id = (req.body as any)?.id
    check(typeof id === 'string', '请选择等待恢复的备份。')
    cancelRestore(dataDir, id)
    return { pending: false }
  })
  return { runScheduled }
}
