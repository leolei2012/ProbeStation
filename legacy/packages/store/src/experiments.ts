import type { DuckDBConnection } from '@duckdb/node-api'

/** Experiment ranges are half-open UTC milliseconds. Locks share the history transaction. */
export async function installExperiments(conn: DuckDBConnection) {
  await conn.run(`CREATE TABLE IF NOT EXISTS ps_experiments (
    id VARCHAR PRIMARY KEY,
    object_id INTEGER NOT NULL,
    start_ms BIGINT NOT NULL,
    end_ms BIGINT NOT NULL CHECK (end_ms > start_ms),
    locked BOOLEAN NOT NULL,
    title VARCHAR NOT NULL,
    notes VARCHAR NOT NULL,
    device_name VARCHAR NOT NULL,
    connection_label VARCHAR NOT NULL,
    created_ms BIGINT NOT NULL,
    revision VARCHAR NOT NULL,
    original_count BIGINT NOT NULL
  )`)
  await conn.run(`CREATE TABLE IF NOT EXISTS ps_storage_samples (
    measured_ms BIGINT PRIMARY KEY, bytes BIGINT NOT NULL
  )`)
}


import { randomUUID } from 'node:crypto'
import type { DuckDBStore } from './index.ts'
import type { HistoryWindow } from './database-metrics.ts'

type Details = { title: string; notes: string; locked: boolean }
function record(row: Record<string, unknown>) {
  return {
    id: String(row.id), revision: String(row.revision), title: String(row.title), notes: String(row.notes),
    locked: Boolean(row.locked), deviceName: String(row.device_name), connection: String(row.connection_label),
    objectId: Number(row.object_id), startMs: Number(row.start_ms), endMs: Number(row.end_ms),
    createdMs: Number(row.created_ms), originalCount: Number(row.original_count),
  }
}

export function experiments(store: DuckDBStore, id?: string) {
  return store.withHistoryRead(async conn => {
    const rows = (await conn.runAndReadAll('SELECT * FROM ps_experiments' + (id ? ' WHERE id = ?' : '') +
      ' ORDER BY created_ms DESC, id', id ? [id] : [])).getRowObjects()
    return rows.map(record)
  })
}

export async function saveExperiment(store: DuckDBStore, range: HistoryWindow, details: Details, deviceName: string, connection: string) {
  const path = store.historyPath
  await store.flush()
  if (path !== store.historyPath) throw new Error('历史库已切换，请刷新后再保存')
  return store.withHistoryWrite(async conn => {
    const { objectId, startMs, endMs } = range
    const [row] = (await conn.runAndReadAll(`SELECT count(*) AS n FROM poll_data
      WHERE object_id = ? AND ts >= epoch_ms(CAST(? AS BIGINT)) AND ts < epoch_ms(CAST(? AS BIGINT))`,
      [objectId, startMs, endMs])).getRowObjects()
    const originalCount = Number(row.n)
    if (!originalCount) return null
    const id = randomUUID(), revision = randomUUID(), createdMs = Date.now()
    await conn.run(`INSERT INTO ps_experiments (id, object_id, start_ms, end_ms, locked, title, notes,
      device_name, connection_label, created_ms, revision, original_count) VALUES (?,?,?,?,?,?,?,?,?,?,?,?)`,
      [id, objectId, startMs, endMs, details.locked, details.title, details.notes, deviceName, connection, createdMs, revision, originalCount])
    return { id, revision, createdMs, originalCount, ...range, ...details, deviceName, connection }
  })
}

export function changeExperiment(store: DuckDBStore, id: string, revision: string, changes: Details | null) {
  return store.withHistoryWrite(async conn => {
    const rows = changes
      ? await conn.runAndReadAll('UPDATE ps_experiments SET title=?, notes=?, locked=?, revision=? WHERE id=? AND revision=? RETURNING *',
        [changes.title, changes.notes, changes.locked, randomUUID(), id, revision])
      : await conn.runAndReadAll('DELETE FROM ps_experiments WHERE id=? AND revision=? AND NOT locked RETURNING *', [id, revision])
    const row = rows.getRowObjects()[0]
    return row ? record(row) : null
  })
}
