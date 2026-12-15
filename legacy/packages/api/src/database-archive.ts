import { createHash, randomUUID } from 'node:crypto'
import { createReadStream, existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, realpathSync, renameSync, rmSync, writeFileSync } from 'node:fs'
import { dirname, join, resolve } from 'node:path'
import { DatabaseSync, type SQLInputValue } from 'node:sqlite'
import type { DuckDBConnection } from '@duckdb/node-api'
import type { DuckDBStore } from '../../store/src/index.ts'
import { ConfigStore } from '../../config/src/index.ts'

export type BackupKind = 'history' | 'project'
type Origin = 'manual' | 'automatic' | 'rollback'
const tables = ['monitor_objects', 'register_groups', 'registers', 'alarm_rules', 'device_dashboards', 'point_versions'] as const
const sequences = ['monitor_objects', 'register_groups', 'registers', 'alarm_rules', 'point_versions']
export const historyTables = ['poll_data', 'ps_experiments', 'ps_retention'] as const
type Row = Record<string, SQLInputValue>
type Project = Record<typeof tables[number] | 'sequences', Row[]>
interface Archive {
  version: 1
  kind: BackupKind
  origin: Origin
  createdAt: string
  identity: string
  devices: number
  points: number
  rows: Record<typeof historyTables[number], number>
  files: Record<string, { bytes: number; sha256: string }>
}

const digest = (text: string) => createHash('sha256').update(text).digest('hex')
const hashPattern = /^[a-f0-9]{64}$/
export function check(condition: unknown, message: string, statusCode = 400): asserts condition {
  if (!condition) throw Object.assign(new Error(message), { statusCode })
}
export function regularFile(path: string) {
  const stat = lstatSync(path)
  check(stat.isFile() && stat.nlink === 1, '文件不存在或包含链接。')
  return stat
}
export function safeDirectory(path: string) {
  const stat = lstatSync(path)
  check(stat.isDirectory() && !stat.isSymbolicLink(), '备份目录不可使用链接。')
  return path
}
export function backupRoot(dataDir: string) {
  const path = resolve(dataDir, 'backups')
  if (!existsSync(path)) mkdirSync(path, { mode: 0o700 })
  return safeDirectory(path)
}
export function readJson(path: string, limit = 65536) {
  check(regularFile(path).size <= limit, '备份文件过大。')
  return JSON.parse(readFileSync(path, 'utf8'))
}
export function saveJson(path: string, value: unknown) {
  const temp = path + '.' + randomUUID()
  try {
    writeFileSync(temp, JSON.stringify(value), { flag: 'wx', flush: true, mode: 0o600 })
    renameSync(temp, path)
  } finally { rmSync(temp, { force: true }) }
}
export function historyFile(dir: string, name: typeof historyTables[number]) {
  const path = join(dir, name + '.parquet')
  check(!/[*?\[]/.test(path), 'DuckDB 备份路径不能包含通配符。')
  return path
}
async function fingerprint(path: string) {
  const bytes = regularFile(path).size
  const hash = createHash('sha256')
  for await (const chunk of createReadStream(path)) hash.update(chunk)
  return { bytes, sha256: hash.digest('hex') }
}

// Export data, never SQLite files or executable SQL. Credentials, firmware paths,
// logs and write/OTA ledgers belong to the destination and never travel.
function snapshot(dataDir: string) {
  const path = join(dataDir, 'config.db')
  regularFile(path)
  const db = new DatabaseSync(path, { readOnly: true })
  try {
    db.exec('BEGIN')
    const project = {} as Project
    for (const table of tables) project[table] = db.prepare('SELECT * FROM ' + table + ' ORDER BY 1').all()
    project.sequences = db.prepare('SELECT name,seq FROM sqlite_sequence ORDER BY name').all().filter(row => sequences.includes(String(row.name)))
    const devices = project.monitor_objects.map(d => [d.id, d.name, d.mode, d.ip, d.port, d.transport, d.serial_path, d.slave_id])
    const identity = digest(JSON.stringify([devices, project.point_versions]))
    const text = JSON.stringify(project)
    return { identity, text, revision: digest(text), devices: devices.length, points: project.registers.length }
  } finally { db.close() }
}

export async function createArchive(dataDir: string, store: Pick<DuckDBStore, 'withHistorySnapshot'>, kind: BackupKind, origin: Origin) {
  const root = backupRoot(dataDir), dir = mkdtempSync(join(root, '.building-'))
  let published = false
  try {
    // Bracket the DuckDB snapshot with matching SQLite snapshots. No SQLite
    // locks are held during I/O, and a concurrent config edit fails the backup.
    const initial = snapshot(dataDir)
    const manifest = await store.withHistorySnapshot(async conn => {
      const source = (await conn.runAndReadAll('SELECT path FROM duckdb_databases() WHERE database_name=current_database()')).getRows()[0]?.[0]
      check(typeof source === 'string' && realpathSync(source) === realpathSync(join(dataDir, 'poll.duckdb')),
        '时序库与当前工程目录不匹配。', 409)
      await conn.run('SELECT 1 FROM poll_data LIMIT 1')
      check(initial.revision === snapshot(dataDir).revision, '备份时配置发生变化，请重新备份。', 409)
      const archive: Archive = {
        version: 1, kind, origin, createdAt: new Date().toISOString(), identity: initial.identity,
        devices: initial.devices, points: initial.points, files: {}, rows: { poll_data: 0, ps_experiments: 0, ps_retention: 0 },
      }
      for (const table of historyTables) {
        const copied = await conn.runAndReadAll('COPY ' + table + ' TO ? (FORMAT PARQUET, COMPRESSION ZSTD)', [historyFile(dir, table)])
        archive.rows[table] = Number(copied.getRows()[0][0])
      }
      return archive
    })
    if (kind === 'project') writeFileSync(join(dir, 'project.json'), initial.text, { flag: 'wx', mode: 0o600 })
    for (const file of files(kind)) manifest.files[file] = await fingerprint(join(dir, file))
    saveJson(join(dir, 'manifest.json'), manifest)
    const id = digest(JSON.stringify(manifest))
    renameSync(dir, join(root, id))
    published = true
    return { id, ...manifest }
  } finally { if (!published) rmSync(dir, { force: true, recursive: true }) }
}

function files(kind: BackupKind) {
  const names = historyTables.map(name => name + '.parquet')
  if (kind === 'project') names.push('project.json')
  return names
}

// Content addressing binds every byte to the folder name. After copying from
// another host, compare the full ID with the source before confirming trust.
export function describeArchive(dataDir: string, id: string) {
  check(typeof id === 'string' && hashPattern.test(id), '无效的备份编号。')
  const dir = safeDirectory(join(backupRoot(dataDir), id))
  const file = join(dir, 'manifest.json')
  check(regularFile(file).size <= 65536, '备份清单过大。')
  const text = readFileSync(file, 'utf8')
  const manifest = JSON.parse(text) as Archive
  const count = (n: number) => Number.isSafeInteger(n) && n >= 0
  check(digest(text) === id && manifest.version === 1 &&
    ['project', 'history'].includes(manifest.kind) && ['manual', 'automatic', 'rollback'].includes(manifest.origin) &&
    Number.isFinite(Date.parse(manifest.createdAt)) && hashPattern.test(manifest.identity) &&
    count(manifest.devices) && count(manifest.points) && historyTables.every(name => count(manifest.rows[name])), '清单已更改或版本不支持。')
  const names = files(manifest.kind)
  check(readdirSync(dir).length === names.length + 1 && Object.keys(manifest.files).length === names.length, '备份中有缺失或多余文件。')
  let bytes = 0
  for (const name of names) {
    const file = manifest.files[name]
    check(file && hashPattern.test(file.sha256) && file.bytes === regularFile(join(dir, name)).size, '备份文件大小不符。')
    bytes += file.bytes
  }
  return { id, dir, manifest, bytes }
}
export async function verifyArchive(dataDir: string, id: string) {
  const archive = describeArchive(dataDir, id)
  const { dir, manifest } = archive
  for (const name of files(manifest.kind)) {
    check((await fingerprint(join(dir, name))).sha256 === manifest.files[name].sha256, '备份文件校验失败。')
  }
  if (manifest.kind === 'history') check(snapshot(dataDir).identity === manifest.identity,
    '当前设备或点表版本与历史库不匹配，请用同一工程的完整备份恢复。', 409)
  return archive
}

export async function lockedExperiments(conn: DuckDBConnection) {
  const rows = (await conn.runAndReadAll('SELECT id, revision FROM ps_experiments WHERE locked ORDER BY id')).getRows()
  return { count: rows.length, revision: digest(JSON.stringify(rows)) }
}
export function listArchives(dataDir: string) {
  const entries = [], invalid: string[] = []
  for (const id of readdirSync(backupRoot(dataDir)).filter(id => hashPattern.test(id))) {
    try {
      const { manifest, bytes } = describeArchive(dataDir, id)
      const { kind, origin, createdAt, devices, points, rows } = manifest
      entries.push({ id, kind, origin, createdAt, devices, points, samples: rows.poll_data, experiments: rows.ps_experiments, bytes })
    } catch { invalid.push(id) }
  }
  return { entries: entries.sort((a, b) => b.createdAt.localeCompare(a.createdAt)), invalid }
}

// Populate a *local* clone of config.db using only fixed tables and columns
// from its trusted schema. Current write receipts and local resources survive.
// Triggers recreate the current point versions first. Replace those with the
// original timeline last to preserve historical IDs and validity intervals.
export async function restoreProject(dataDir: string, clone: string, archive: ReturnType<typeof describeArchive>) {
  const project = readJson(join(archive.dir, 'project.json'), 512 * 1024 * 1024) as Project
  const source = new DatabaseSync(join(dataDir, 'config.db'))
  try { source.prepare('VACUUM INTO ?').run(clone) } finally { source.close() }
  const db = new DatabaseSync(clone)
  try {
    db.exec('BEGIN EXCLUSIVE')
    for (const table of tables) {
      db.exec('DELETE FROM ' + table)
      const columns = db.prepare('PRAGMA table_info(' + table + ')').all().map(row => String(row.name))
      const insert = db.prepare('INSERT INTO ' + table + ' VALUES (' + columns.map(() => '?').join(',') + ')')
      const records = project[table]
      check(Array.isArray(records), '项目数据格式错误。')
      for (const row of records) {
        check(row && Object.keys(row).length === columns.length && columns.every(c => Object.hasOwn(row, c)), '配置表字段不匹配。')
        insert.run(...columns.map(c => row[c]))
      }
    }
    db.exec('UPDATE monitor_objects SET is_active=0')
    for (const { name, seq } of project.sequences) {
      check(sequences.includes(String(name)) && Number.isSafeInteger(seq) && Number(seq) >= 0, '配置序列号无效。')
      db.prepare('INSERT INTO sqlite_sequence(name,seq) SELECT ?,? WHERE NOT EXISTS(SELECT 1 FROM sqlite_sequence WHERE name=?)').run(name, seq, name)
      db.prepare('UPDATE sqlite_sequence SET seq=max(seq,?) WHERE name=?').run(seq, name)
    }
    check(!db.prepare('SELECT 1 FROM point_versions WHERE NOT json_valid(definition) OR (until_ms < since_ms) LIMIT 1').get() &&
      !db.prepare('SELECT 1 FROM registers r LEFT JOIN point_versions v ON r.id=v.register_id AND v.until_ms IS NULL WHERE v.version_id IS NULL OR r.object_id!=v.object_id OR r.group_id!=v.group_id LIMIT 1').get(), '历史点位版本损坏。')
    db.exec('COMMIT')
  } finally { db.close() }
  const restored = new ConfigStore({ dbPath: clone })
  try {
    const exported = restored.exportBackup()
    check(exported.devices.length === archive.manifest.devices && exported.registers.length === archive.manifest.points, '配置记录数量不符。')
    restored.previewBackup(exported)
  } finally { await restored.close() }
  check(snapshot(dirname(clone)).identity === archive.manifest.identity, '设备或点表历史与备份不匹配。')
}

export async function importHistory(conn: DuckDBConnection, archive: ReturnType<typeof describeArchive>) {
  for (const table of historyTables) {
    const path = historyFile(archive.dir, table)
    const columns = async (sql: string, args: string[]) =>
      (await conn.runAndReadAll('DESCRIBE SELECT * FROM ' + sql, args)).getRowObjects().map(c => [c.column_name, c.column_type].join(':')).sort().join(',')
    check(await columns(table, []) === await columns('read_parquet(?)', [path]), '历史表字段与当前版本不匹配。')
    const result = await conn.runAndReadAll('INSERT INTO ' + table + ' BY NAME SELECT * FROM read_parquet(?)', [path])
    check(Number(result.getRows()[0][0]) === archive.manifest.rows[table], '历史记录数量不符。')
  }
}
