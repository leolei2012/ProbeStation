import type { DatabaseSync } from 'node:sqlite'
import type { RegisterRecord } from './index.ts'

export interface HistoricalRegister extends RegisterRecord {
  registerId: number
  versionId: number
  slaveId: number
  validFromMs: number | null
  validToMs: number | null
  legacyBeforeMs: number | null
  sourceAmbiguous: boolean
}

// SQLite's 'now' is stable across all triggers within one statement. The interval
// is half open so the same raw word can never belong to two revisions of a point.
const clock = "CAST(round(unixepoch('subsec') * 1000) AS INTEGER)"
const columns = 'object_id, register_id, group_id, slave_id, definition, since_ms, legacy_before_ms'
const definition = `r.object_id, r.id, r.group_id,
  CASE WHEN d.mode='slave' THEN d.slave_id ELSE g.slave_id END,
  json_object('objectId',r.object_id,'groupId',r.group_id,'alias',r.alias,
    'functionCode',r.function_code,'startAddress',r.start_address,'quantity',r.quantity,
    'dataType',r.data_type,'unit',r.unit,'factor',r.factor,'offset',r.offset,
    'enumJson',r.enum_json,'decimalPlaces',r.decimal_places)`
const sources = `FROM registers r JOIN register_groups g ON g.id=r.group_id
  JOIN monitor_objects d ON d.id=r.object_id`

export function installPointVersions(db: DatabaseSync) {
  db.exec(`
    CREATE TABLE IF NOT EXISTS point_versions (
      version_id INTEGER PRIMARY KEY AUTOINCREMENT,
      object_id INTEGER NOT NULL, register_id INTEGER NOT NULL, group_id INTEGER NOT NULL,
      slave_id INTEGER NOT NULL, definition TEXT NOT NULL,
      since_ms INTEGER, until_ms INTEGER, legacy_before_ms INTEGER
    );
    CREATE UNIQUE INDEX IF NOT EXISTS point_current ON point_versions(register_id) WHERE until_ms IS NULL;
    CREATE INDEX IF NOT EXISTS point_timeline ON point_versions(object_id,until_ms);
    CREATE INDEX IF NOT EXISTS point_history_group ON point_versions(group_id,until_ms);
    INSERT INTO point_versions (${columns})
      SELECT ${definition}, NULL, ${clock} ${sources}
      WHERE NOT EXISTS (SELECT 1 FROM point_versions v WHERE v.register_id=r.id AND v.until_ms IS NULL);
    CREATE TRIGGER IF NOT EXISTS point_version_create AFTER INSERT ON registers BEGIN
      INSERT INTO point_versions (${columns}) SELECT ${definition},
        CASE WHEN EXISTS (SELECT 1 FROM point_versions WHERE object_id=NEW.object_id AND until_ms IS NOT NULL)
          THEN ${clock} END, NULL ${sources} WHERE r.id=NEW.id;
    END;
    CREATE TRIGGER IF NOT EXISTS point_version_delete AFTER DELETE ON registers BEGIN
      UPDATE point_versions SET until_ms=${clock} WHERE register_id=OLD.id AND until_ms IS NULL;
    END;
  `)
  const fields = ['group_id','alias','function_code','start_address','quantity','data_type',
    'unit','factor','offset','enum_json','decimal_places']
  function track(name: string, table: string, condition: string, filter: string, selection: string) {
    db.exec(`CREATE TRIGGER IF NOT EXISTS point_version_${name} AFTER UPDATE ON ${table}
      WHEN ${condition} BEGIN
        UPDATE point_versions SET until_ms=${clock} WHERE ${filter} AND until_ms IS NULL;
        INSERT INTO point_versions (${columns}) SELECT ${definition}, ${clock}, NULL ${sources} WHERE ${selection};
      END;`)
  }
  track('change', 'registers', fields.map(f => `OLD.${f} IS NOT NEW.${f}`).join(' OR '),
    'register_id=OLD.id', 'r.id=NEW.id')
  track('group', 'register_groups', "OLD.slave_id IS NOT NEW.slave_id AND (SELECT mode FROM monitor_objects WHERE id=NEW.object_id)!='slave'",
    'group_id=OLD.id', 'r.group_id=NEW.id')
  track('device', 'monitor_objects', "OLD.mode IS NOT NEW.mode OR (NEW.mode='slave' AND OLD.slave_id IS NOT NEW.slave_id)",
    'object_id=OLD.id', 'r.object_id=NEW.id')
}

export function historicalRegisters(db: DatabaseSync, objectId: number, start: string, end: string, ids?: readonly number[]): HistoricalRegister[] {
  const from = Date.parse(start), to = Date.parse(end)
  if (!Number.isFinite(from) || !Number.isFinite(to) || from > to) throw Object.assign(new Error('历史时间范围无效'), { statusCode: 400 })
  const filter = ids?.length ? new Set(ids) : null
  const rows = db.prepare(`SELECT register_id,version_id,slave_id,since_ms,until_ms,legacy_before_ms,definition
    FROM point_versions WHERE object_id=? AND (until_ms IS NULL OR until_ms>?)
    AND (since_ms IS NULL OR since_ms<=?) AND (since_ms IS NULL OR until_ms IS NULL OR since_ms<until_ms)
    ORDER BY register_id,version_id DESC`).all(objectId, from, to)
  const seen = new Set<number>()
  const output: HistoricalRegister[] = []
  for (const row of rows) {
    const registerId = Number(row.register_id)
    if (filter && !filter.has(registerId)) continue
    const versionId = Number(row.version_id)
    const def = JSON.parse(String(row.definition)) as RegisterRecord
    output.push({ ...def, registerId, id: seen.has(registerId) ? -versionId : registerId,
      versionId, slaveId: Number(row.slave_id), validFromMs: row.since_ms as number | null,
      validToMs: row.until_ms as number | null, legacyBeforeMs: row.legacy_before_ms as number | null,
      sourceAmbiguous: false })
    seen.add(registerId)
  }
  return output
}
