import { randomUUID } from 'node:crypto'
import { existsSync, mkdtempSync, renameSync, rmSync } from 'node:fs'
import { join } from 'node:path'
import { DatabaseSync } from 'node:sqlite'
import { DuckDBInstance, type DuckDBConnection } from '@duckdb/node-api'
import { installExperiments } from '../../store/src/experiments.ts'
import { installRetention, storedRetention } from '../../store/src/history-cleanup.ts'
import { ensurePollDataSchema } from '../../store/src/schema.ts'
import { check, createArchive, importHistory, lockedExperiments, readJson, regularFile, restoreProject, safeDirectory, saveJson, verifyArchive } from './database-archive.ts'

const files = ['poll.duckdb', 'config.db']
const queue = (dataDir: string) => join(dataDir, 'database-restore.json')
const resultPath = (dataDir: string) => join(dataDir, 'database-restore-result.json')
const workDir = (dataDir: string) => join(dataDir, '.database-switch')
export function restoreStatus(dataDir: string) {
  return {
    pending: existsSync(queue(dataDir)) ? readJson(queue(dataDir)) : null,
    last: existsSync(resultPath(dataDir)) ? readJson(resultPath(dataDir)) : null,
  }
}
export function queueRestore(dataDir: string, id: string, lockedRevision: string) {
  check(!existsSync(queue(dataDir)), '请先取消已安排的恢复。', 409)
  saveJson(queue(dataDir), { id, lockedRevision, requestedAt: new Date().toISOString() })
}
export function cancelRestore(dataDir: string, id: string) {
  check(restoreStatus(dataDir).pending?.id === id, '等待恢复的备份已改变。', 409)
  rmSync(queue(dataDir))
}

async function connection<T>(path: string, action: (conn: DuckDBConnection) => Promise<T>) {
  const db = await DuckDBInstance.create(path)
  try {
    const conn = await db.connect()
    try { return await action(conn) } finally { conn.closeSync() }
  } finally { db.closeSync() }
}

// Only the CLI, after closing the old context and before opening either DB,
// is allowed to replace files. A crash before the commit (directory rename)
// is recoverable because each moved original lives under a fixed name.
function undoSwitch(dataDir: string) {
  const dir = safeDirectory(workDir(dataDir))
  check(readJson(join(dir, 'switch.json'))?.format === 'probestation-switch-v1', '发现未识别的切换目录，已停止操作。')
  for (const name of files) {
    const original = join(dir, 'old-' + name), active = join(dataDir, name)
    if (!existsSync(original)) continue
    regularFile(original)
    if (existsSync(active)) {
      regularFile(active)
      renameSync(active, join(dir, 'unused-' + name))
    }
    renameSync(original, active)
  }
}
function retire(dataDir: string) {
  const path = join(dataDir, '.database-closed-' + randomUUID())
  renameSync(workDir(dataDir), path)
  try { rmSync(path, { recursive: true, force: true }) }
  catch (error) { console.warn('旧副本清理失败', path, error) }
}
function abortSwitch(dataDir: string, message: string) {
  // Do not delete the staging area unless both originals are back in place.
  // Reclaim temporary space before reporting errors such as a full volume.
  undoSwitch(dataDir)
  rmSync(queue(dataDir), { force: true })
  retire(dataDir)
  saveJson(resultPath(dataDir), { at: new Date().toISOString(), error: message.slice(0, 4096) })
}
function sidecarsClear(path: string) {
  for (const suffix of ['.wal', '-wal', '-shm', '-journal']) {
    check(!existsSync(path + suffix), '数据库仍有未处理的日志，请检查是否有其他程序正在使用。')
  }
}

async function restoreOffline(dataDir: string, id: string, lockedRevision: string) {
  const dir = workDir(dataDir)
  const archive = await verifyArchive(dataDir, id)
  const project = archive.manifest.kind === 'project'
  const history = join(dataDir, 'poll.duckdb')
  regularFile(history)
  regularFile(join(dataDir, 'config.db'))
  const next = join(dir, 'poll.duckdb')
  await connection(next, async conn => {
    await ensurePollDataSchema(conn)
    await installExperiments(conn)
    await installRetention(conn)
    await importHistory(conn, archive)
    await storedRetention(conn, 0)
    await conn.run('CHECKPOINT')
  })
  // Prevent changes to the local receipt ledger between cloning it and the
  // final switch. No live SQLite connection remains at rename time on Windows.
  const guard = new DatabaseSync(join(dataDir, 'config.db'))
  let rollback: string
  try {
    guard.exec('BEGIN IMMEDIATE')
    if (project) await restoreProject(dataDir, join(dir, 'config.db'), archive)
    // Recheck after reading the source. A removed/replaced package must never
    // install a different database than the one the operator approved.
    await verifyArchive(dataDir, id)
    rollback = await connection(history, async conn => {
      await conn.run('CHECKPOINT')
      await conn.run('BEGIN TRANSACTION READ ONLY')
      check((await lockedExperiments(conn)).revision === lockedRevision, '已锁定的实验发生变化，请重新校验并确认。')
      const saved = await createArchive(dataDir, { withHistorySnapshot: action => action(conn) }, 'project', 'rollback')
      await conn.run('COMMIT')
      return saved.id
    })
  } finally { guard.close() }
  for (const name of project ? files : ['poll.duckdb']) {
    const active = join(dataDir, name), replacement = join(dir, name)
    sidecarsClear(active)
    sidecarsClear(replacement)
    renameSync(active, join(dir, 'old-' + name))
    renameSync(replacement, active)
  }
  return rollback
}

export async function applyPendingDatabaseRestore(dataDir: string) {
  const dir = workDir(dataDir), pending = queue(dataDir)
  if (!existsSync(dir) && !existsSync(pending)) return
  // Contending startups cannot both consume an intent. SQLite releases this
  // lock automatically on process exit, including a forced desktop shutdown.
  const lock = new DatabaseSync(join(dataDir, '.database-switch-lock.db'))
  try {
    lock.exec('BEGIN EXCLUSIVE')
    if (existsSync(dir)) {
      abortSwitch(dataDir, '恢复中断，已保留原库。请重新校验。')
      return
    }
    if (!existsSync(pending)) return
    const temporary = mkdtempSync(join(dataDir, '.database-staging-'))
    try {
      saveJson(join(temporary, 'switch.json'), { format: 'probestation-switch-v1' })
      renameSync(temporary, dir)
    } finally { rmSync(temporary, { force: true, recursive: true }) }
    try {
      const { id, lockedRevision } = readJson(pending)
      const rollback = await restoreOffline(dataDir, id, lockedRevision)
      saveJson(resultPath(dataDir), { id, rollback, at: new Date().toISOString() })
      rmSync(pending)
      retire(dataDir)
    } catch (error) {
      // If moving an original back fails, abort startup and keep the journal.
      // Never let startup silently create an empty DB over a missing original.
      const message = error instanceof Error ? error.message : String(error)
      abortSwitch(dataDir, message)
      console.warn('[数据库恢复未执行]', message)
    }
  } finally { lock.close() }
}
