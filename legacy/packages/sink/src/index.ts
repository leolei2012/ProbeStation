import type { Context } from 'cordis'
import { once } from 'node:events'
import { createHash, randomUUID } from 'node:crypto'
import { constants, copyFileSync, createWriteStream, linkSync, mkdirSync, statSync, unlinkSync } from 'node:fs'
import { finished } from 'node:stream/promises'
import { dirname, join } from 'node:path'
import type ExcelJS from 'exceljs'
import { parsePointBook } from './pointbook.ts'

let excelModPromise: Promise<typeof ExcelJS> | null = null
async function loadExcelJS(): Promise<typeof ExcelJS> {
  if (!excelModPromise) excelModPromise = import('exceljs').then(m => ((m as any).default ?? m) as typeof ExcelJS)
  return excelModPromise
}
import { assertExportableGroupName, createSheetNameAllocator } from './sheet-names.ts'
import { historyColumnNames } from './history-columns.ts'
import { areaForFunction, formatRegisterValue, decodeHistoricalSampleAt, historyVerificationLabel, type HistoryVerification, type ModbusFunctionCode } from '@probebench/core'
import { HISTORY_EXPORT_RAW_LIMIT, HISTORY_XLSX_COLUMN_LIMIT, HistoryExportColumnLimitError, HistoryExportLimitError, historyExportReadRanges } from '../../core/src/history-export-policy.ts'
import { withRegisterSources } from '../../core/src/sample-source.ts'
import { physicalValue } from '../../core/src/physical-value.ts'
import type { HistoricalRegister } from '../../config/src/point-versions.ts'
import type { DuckDBStore, ExportSnapshot, ExportWord } from '../../store/src/index.ts'
import type { DatabaseExportRequest } from '../../core/src/database-export.ts'
import type { PointBookImportReport } from '../../config/src/index.ts'

export const name = 'sink'
export const inject = ['config', 'store']

function escapeCsv(v: string): string {
  if (/[",\r\n]/.test(v)) return '"' + v.replace(/"/g, '""') + '"'
  return v
}

/** 把 UTC ISO 时间戳按给定分钟偏移转成本地时间字面（东为正，0=UTC）。不依赖服务器本地时区。 */
function formatTsLocal(ts: string, offsetMin: number): string {
  const d = new Date(ts)
  if (Number.isNaN(d.getTime())) return ts || ''
  const shifted = new Date(d.getTime() + offsetMin * 60_000)
  const pad = (n: number) => String(n).padStart(2, '0')
  return shifted.getUTCFullYear() + '-' + pad(shifted.getUTCMonth() + 1) + '-' + pad(shifted.getUTCDate()) + ' ' + pad(shifted.getUTCHours()) + ':' + pad(shifted.getUTCMinutes()) + ':' + pad(shifted.getUTCSeconds()) + (shifted.getUTCMilliseconds() ? '.' + String(shifted.getUTCMilliseconds()).padStart(3, '0') : '')
}

/** 偏移分钟数对应的时区标签：0 → 'UTC'，东八区 → 'UTC+08:00'。 */
function tzLabel(offsetMin: number): string {
  if (offsetMin === 0) return 'UTC'
  const sign = offsetMin > 0 ? '+' : '-'
  const a = Math.abs(offsetMin)
  return 'UTC' + sign + String(Math.floor(a / 60)).padStart(2, '0') + ':' + String(a % 60).padStart(2, '0')
}

/** Include the offset on local timestamps so a daylight-saving fold stays unambiguous. */
function exportClock(timeZone: string | undefined, offsetMin: number) {
  if (!timeZone || timeZone === 'Asia/Shanghai' || timeZone === 'UTC') {
    const fixed = timeZone === 'Asia/Shanghai' ? 480 : timeZone === 'UTC' ? 0 : offsetMin
    return { label: tzLabel(fixed), format: (ms: number) => formatTsLocal(new Date(ms).toISOString(), fixed) }
  }
  const formatter = new Intl.DateTimeFormat('sv-SE', {
    timeZone, year: 'numeric', month: '2-digit', day: '2-digit',
    hour: '2-digit', minute: '2-digit', second: '2-digit', fractionalSecondDigits: 3, hourCycle: 'h23',
    timeZoneName: 'longOffset',
  })
  return {
    label: timeZone,
    format: (ms: number) => formatter.format(ms).replace(',', '.').replace('−', '-').replace(' GMT', ' UTC'),
  }
}

function preciseTime(text: string, subMsUs = 0) {
  if (!subMsUs) return text
  return text.replace(/(\d\d:\d\d:\d\d)(\.\d{3})?/, (_, time, ms) =>
    time + (ms ?? '.000') + String(subMsUs).padStart(3, '0'))
}

/** enum_json 转可读 "值=标签;..." 字符串。 */
function safeJson(v: string): string {
  try {
    const m = JSON.parse(v)
    if (m && typeof m === 'object') return Object.keys(m).map((k) => k + '=' + String(m[k])).join('; ')
    return String(v)
  } catch { return v }
}

/** 对 exceljs sheet 顶部几行做加粗（分组标题行）。 */
function boldRows(sheet: any, count: number): void {
  for (let i = 1; i <= count; i++) {
    const row = sheet.getRow(i)
    if (!row) continue
    for (let c = 1; c <= row.cellCount; c++) { const cell = row.getCell(c); if (cell) cell.font = { bold: true } }
  }
}


type ExportRegister = Partial<HistoricalRegister> & Pick<HistoricalRegister, 'id' | 'startAddress' | 'dataType'> & { functionCode: ModbusFunctionCode }
type ExportValueMode = 'raw' | 'physical' | 'both'

function exportNames(registers: ExportRegister[], offset: number) {
  const labels = registers.map(r => {
    const parts = [r.alias?.trim() ? r.alias : `reg${r.registerId ?? r.id}`]
    if (r.validFromMs != null || r.validToMs != null) parts.push(`[版本 ${r.versionId ?? r.id}]`)
    if (r.legacyBeforeMs != null) parts.push(`[${new Date(r.legacyBeforeMs).toISOString()} 之前版本未核验]`)
    return { ...r, alias: parts.join(' ') }
  })
  return historyColumnNames(labels, [`timestamp(${tzLabel(offset)})`, `timestamp (${tzLabel(offset)})`])
}

function exportLayout(registers: ExportRegister[], offset: number, format: 'csv' | 'xlsx', valueMode?: ExportValueMode, clean = false) {
  const modes: Array<'raw' | 'physical'> = valueMode === 'both' ? ['raw', 'physical'] : [valueMode ?? 'raw']
  const width = modes.length + (clean ? 0 : 2)
  if (format === 'xlsx' && 1 + registers.length * width > HISTORY_XLSX_COLUMN_LIMIT) {
    throw new HistoryExportColumnLimitError(width)
  }
  const names = exportNames(registers, offset)
  const pointColumns = registers.map((register, i) => {
    const name = names[i]
    const labels = modes.map(mode => {
      if (mode === 'physical') return `${name} [物理值${register.unit ? ' · ' + register.unit : ''}]`
      // Preserve unqualified aliases for legacy callers that omitted valueMode.
      return valueMode ? `${name} [原始值]` : name
    })
    return { register, area: areaForFunction(register.functionCode), labels, name }
  })
  const timestamp = format === 'csv' ? `timestamp(${tzLabel(offset)})` : `timestamp (${tzLabel(offset)})`
  const header = [timestamp, ...pointColumns.flatMap(({ name, labels }) =>
    clean ? labels : [...labels, name + '__batch_status', name + '__automatic_eligible'])]
  return { pointColumns, header, modes }
}

const versionColumns = ['版本ID', '生效时间 (UTC，含)', '结束时间 (UTC，不含)', '此时间之前版本未核验 (UTC)', '系数', '偏移', '物理单位', '物理小数位', '枚举(JSON)']
function versionCells(r: ExportRegister) {
  const iso = (ms?: number | null) => ms == null ? null : new Date(ms).toISOString()
  return [r.versionId ?? null, iso(r.validFromMs), iso(r.validToMs), iso(r.legacyBeforeMs), r.factor ?? 1, r.offset ?? 0, r.unit ?? '', r.decimalPlaces ?? null, r.enumJson ?? null]
}

/** A hard link makes a finished file visible in one step while refusing existing paths. */
function publishExport(part: string, target: string) {
  try {
    linkSync(part, target)
  } catch (error) {
    // FAT/exFAT and some network shares lack hard links. Still require exclusive creation.
    if (!['ENOTSUP', 'ENOSYS', 'EPERM', 'EINVAL'].includes((error as NodeJS.ErrnoException).code ?? '')) throw error
    copyFileSync(part, target, constants.COPYFILE_EXCL)
  }
}

/** 数据导出（CSV / XLSX），宽表格式：时间戳 + 每个寄存器一列（已按类型解码/格式化）。 */
export class Sink {
  constructor(private readonly ctx: any) {}

  private exportRegisters(objectId: number, start: string, end: string, registerIds?: number[]): ExportRegister[] {
    const cfg = this.ctx.config
    const ids = registerIds?.length ? [...new Set(registerIds)] : undefined
    if (typeof cfg.listHistoricalRegisters === 'function') {
      return cfg.listHistoricalRegisters(objectId, start, end, ids)
    }
    const all = withRegisterSources<ExportRegister>(cfg.listRegistersByObject(objectId), cfg.listGroups?.(objectId) ?? [], cfg.getObject?.(objectId))
    if (!ids) return all
    const selected = new Set(ids)
    return all.filter(r => selected.has(r.id))
  }

  private async collect(objectId: number, start: string, end: string, registerIds: number[] | undefined,
    format: 'csv' | 'xlsx', offset = 0, valueMode?: ExportValueMode) {
    const registers = this.exportRegisters(objectId, start, end, registerIds)
    const layout = exportLayout(registers, offset, format, valueMode)
    const points = registers.length ? await this.ctx.store.queryObjectForExport(objectId, start, end, historyExportReadRanges(registers)) : []
    if (points.length > HISTORY_EXPORT_RAW_LIMIT) throw new HistoryExportLimitError()
    const byTs = new Map<string, ExportWord[]>()
    for (const p of points) {
      const ts = p.timestampMs != null ? new Date(p.timestampMs).toISOString() : p.ts
      const list = byTs.get(ts)
      if (list) list.push(p)
      else byTs.set(ts, [p])
    }
    const tsOrder = [...byTs.keys()]
    const formatted = new Map<string, Map<number, string | null>>()
    const verification = new Map<string, Map<number, HistoryVerification>>()
    const physical = new Map<string, Map<number, string | null>>()
    for (const [ts, rows] of byTs) {
      const values = new Map<number, string | null>(), states = new Map<number, HistoryVerification>()
      const scaled = valueMode === 'physical' || valueMode === 'both' ? new Map<number, string | null>() : null
      const timestampMs = Date.parse(ts)
      for (const { register: r, area } of layout.pointColumns) {
        const sample = decodeHistoricalSampleAt(r, timestampMs, rows.filter(p => p.area === area))
        if (valueMode !== 'physical') values.set(r.id, sample?.value == null ? null : formatRegisterValue(r.dataType, sample.words))
        if (scaled) scaled.set(r.id, sample?.value == null ? null : physicalValue(sample.value, r).value)
        states.set(r.id, sample?.verification ?? 'unknown')
      }
      formatted.set(ts, values)
      verification.set(ts, states)
      if (scaled) physical.set(ts, scaled)
    }
    const cells = (ts: string) => {
      const row: Array<string | boolean | null> = [formatTsLocal(ts, offset)]
      for (const r of registers) {
        for (const mode of layout.modes) {
          const series = mode === 'raw' ? formatted : physical
          row.push(series.get(ts)!.get(r.id) ?? null)
        }
        const state = verification.get(ts)!.get(r.id)!
        row.push(historyVerificationLabel[state], state === 'verified')
      }
      return row
    }
    return { registers, tsOrder, formatted, verification, cells, ...layout }
  }

  async exportCsv(objectId: number, start: string, end: string, registerIds?: number[], tzOffsetMin = 0, valueMode?: ExportValueMode): Promise<string> {
    const { tsOrder, cells, header } = await this.collect(objectId, start, end, registerIds, 'csv', tzOffsetMin, valueMode)
    const lines = [header.map(escapeCsv).join(',')]
    for (const ts of tsOrder) lines.push(cells(ts).map(cell => escapeCsv(String(cell ?? ''))).join(','))
    return lines.join('\n')
  }

  async exportXlsx(objectId: number, start: string, end: string, registerIds?: number[], tzOffsetMin = 0, valueMode?: ExportValueMode): Promise<Buffer> {
    const { pointColumns, tsOrder, cells, header, modes } = await this.collect(objectId, start, end, registerIds, 'xlsx', tzOffsetMin, valueMode)
    const ExcelJS = await loadExcelJS()
    const wb = new ExcelJS.Workbook()
    const sheet = wb.addWorksheet('data')
    sheet.columns = header.map(label => ({ header: label, width: Math.max(24, label.length + 2) }))
    for (const ts of tsOrder) sheet.addRow(cells(ts))
    const notes = wb.addWorksheet('历史身份说明')
    notes.addRow(['批次/来源未验证的值仅供查看，不可作为自动 PASS/FAIL 依据。无法归属从站、混批、缺字或同时间重复字等未知值留空；未知不等于零或设备故障。此表按时间戳解码归组，非逐批原始记录。'])
    notes.addRow(['automatic_eligible 只表示目标从站来源明确、完整同批且质量有效，不表示测试通过；本程序未生成 PASS/FAIL。'])
    notes.addRow(['原始值按点位类型解码。物理值 = 原始值 × 系数 + 偏移。版本有效期含起点、不含终点。'])
    notes.addRow([])
    notes.addRow(['数据列', '点位ID', '分组ID', '从站', '数据区', '地址', 'dtype', '原始别名(JSON)', '数值类型', ...versionColumns])
    for (const { register: r, labels, area } of pointColumns) {
      modes.forEach((mode, i) => notes.addRow([labels[i], r.registerId ?? r.id, r.groupId ?? null, r.slaveId ?? null, area, r.startAddress, r.dataType,
        JSON.stringify(r.alias ?? null), mode === 'physical' ? '物理值' : '原始值', ...versionCells(r)]))
    }
    notes.columns = [38, 12, 12, 20, 22, 12, 18, 48, 14, 12, 30, 30, 36, 14, 14, 16, 16, 48].map(width => ({ width }))
    notes.getRow(5).font = { bold: true }
    notes.views = [{ state: 'frozen', ySplit: 5 }]
    const buf = await wb.xlsx.writeBuffer()
    return Buffer.from(buf)
  }

  /**
   * 点表导出：把一台设备的点位（寄存器带全语义）导成 xlsx，
   * **每个寄存器分组单独作为一个 sheet**（分组名即 sheet 名）。
   * sheet 布局固定、便于本文件的对称导入重建（见 importPointBook）：
   *   第1行：分组,<名>
   *   第2行：从站,<v>, 功能码,<v>, 起始地址,<v>, 数量,<v>
   *   第3行空
   *   第4行：别名 | 数据类型 | 单位 | 系数 | 偏移 | 枚举 | 功能码 | 起始地址 | 数量 | 小数位数 | 告警数量 | 点位标识
   *   第5行起：每行一条寄存器
   * 另有「设备信息」sheet 存连接参数，仅供参考，导入不修改设备连接。
   */
  async exportPointSheet(objectId: number): Promise<{ buffer: Buffer; filename: string }> {
    const obj = this.ctx.config.getObject(objectId)
    if (!obj) throw new Error('device not found: ' + objectId)
    const groups = this.ctx.config.listGroups(objectId)
    const rules = this.ctx.config.listRules()
    const allocate = createSheetNameAllocator()
    const sheets = groups.map((g: any) => {
      assertExportableGroupName(g.name)
      const regs = [...this.ctx.config.listRegisters(g.id)].sort((a: any, b: any) => a.startAddress - b.startAddress || a.id - b.id)
      return { g, regs, name: allocate(g.name) }
    })
    const ExcelJS = await loadExcelJS()
    const wb = new ExcelJS.Workbook()

    // 设备信息 sheet
    const info = wb.addWorksheet('设备信息')
    info.columns = [{ header: 'key', key: 'k', width: 20 }, { header: 'value', key: 'v', width: 44 }]
    ;[
      ['点位表版本', '2'],
      ['设备名', obj.name],
      ['连接', obj.transport === 'rtu' ? 'RTU:' + (obj.serialPath ?? '') : ((obj.ip ?? '') + ':' + obj.port)],
      ['从站', String(obj.slaveId ?? 1)],
      ['扫描间隔ms', String(obj.pollIntervalMs ?? 1000)],
      ['分组数', String(groups.length)],
    ].forEach(([k, v]) => info.addRow({ k, v }))
    boldRows(info, 1)

    const alarmSheet = wb.addWorksheet('告警规则')
    alarmSheet.addRow(['分组', '功能码', '起始地址', '告警条件', '原始值阈值', '告警提示', '点位工作表', '点位标识'])
    alarmSheet.columns = [{ width: 24 }, { width: 12 }, { width: 14 }, { width: 14 }, { width: 18 }, { width: 48 }, { width: 32 }, { width: 20 }]
    boldRows(alarmSheet, 1)
    alarmSheet.views = [{ state: 'frozen', ySplit: 1 }]
    // 每分组一个 sheet
    let pointSequence = 0
    for (const { g, regs, name } of sheets) {
      const s = wb.addWorksheet(name)
      // 第1、2行：分组头；(第3行留空)
      s.addRow(['分组', g.name])
      s.addRow(['从站', g.slaveId ?? obj.slaveId ?? 1, '功能码', g.functionCode, '起始地址', g.startAddress, '数量', g.quantity])
      s.addRow([])
      // 第4行：数据列头
      const head = ['别名', '数据类型', '单位', '系数', '偏移', '枚举', '功能码', '起始地址', '数量', '小数位数', '告警数量', '点位标识']
      s.addRow(head)
      boldRows(s, 4)
      // 第5行起：每行一条寄存器（固定列序；导出值均作字符串便于往返）
      for (const r of regs) {
        const localId = 'p' + ++pointSequence // Workbook-local only; never expose or persist database IDs.
        const alarms = rules.filter((rule: any) => rule.registerId === r.id).map(({ operator, threshold, message }: any) => ({ operator, threshold, message }))
        for (const alarm of alarms) alarmSheet.addRow([g.name, r.functionCode, r.startAddress, alarm.operator, String(alarm.threshold), alarm.message ?? '', name, localId])
        s.addRow([
          r.alias ?? '', r.dataType ?? 'int16', r.unit ?? '', String(r.factor ?? 1), String(r.offset ?? 0),
          r.enumJson ? safeJson(r.enumJson) : '', String(r.functionCode), String(r.startAddress), String(r.quantity ?? 1), r.decimalPlaces == null ? '' : String(r.decimalPlaces), alarms.length || '', localId,
        ])
      }
      s.columns = [24, 18, 12, 12, 12, 32, 12, 14, 10, 12, 12, 20].map(width => ({ width }))
      s.views = [{ state: 'frozen', ySplit: 4, xSplit: 1 }]
      s.autoFilter = { from: { row: 4, column: 1 }, to: { row: 4, column: head.length } }
      s.getColumn(11).eachCell((cell, row) => { if (row >= 5) cell.font = { color: { argb: 'FF777777' } } })
    }
    alarmSheet.autoFilter = { from: { row: 1, column: 1 }, to: { row: 1, column: 8 } }
    for (const sheet of wb.worksheets) {
      sheet.eachRow((row, index) => {
        row.height = 26
        const header = ['设备信息', '告警规则'].includes(sheet.name) ? index === 1 : index === 4
        row.eachCell(cell => {
          cell.alignment = { vertical: 'middle', wrapText: true }
          if (header) { cell.font = { bold: true, color: { argb: 'FFFFFFFF' } }; cell.fill = { type: 'pattern', pattern: 'solid', fgColor: { argb: 'FF303030' } } }
          else if (index % 2 === 0) cell.fill = { type: 'pattern', pattern: 'solid', fgColor: { argb: 'FFF4F4F4' } }
        })
      })
    }
    const buf = await wb.xlsx.writeBuffer()
    return { buffer: Buffer.from(buf), filename: `${obj.name || ('device' + objectId)}_点表_${new Date().toISOString().slice(0, 10)}.xlsx` }
  }

  /**
   * 从 exportPointSheet 产出的 xlsx 导入点位：除「设备信息」「告警规则」之外，每个 sheet = 一个分组，
   * 布局与 exportPointSheet 严格对应（见其文档注释）。
   * replace=true 在一个事务内替换全部分组/寄存器/告警；解析行错误或写入失败回滚。
   */
  async importPointBook(objectId: number, buffer: Buffer, replace = true): Promise<PointBookImportReport> {
    if (!this.ctx.config.getObject(objectId)) throw new Error('device not found: ' + objectId)
    const ExcelJS = await loadExcelJS()
    const wb = new ExcelJS.Workbook()
    await wb.xlsx.load(buffer as any)
    const cfg = this.ctx.config
    const parsed = parsePointBook(wb)
    if (parsed.errors.length) return { groups: 0, registers: 0, errors: parsed.errors, warnings: parsed.warnings }
    const result: PointBookImportReport = cfg.applyPointBookImport(objectId, replace, () => {
      let registers = 0
      for (const group of parsed.groups) {
        const g = cfg.createGroup(objectId, group.name, group.functionCode, group.startAddress, group.quantity, group.mode, group.slaveId)
        for (const point of group.points) {
          const reg = cfg.createRegister(g.id, objectId, point.alias, point.functionCode, point.startAddress, point.dataType, point)
          for (const alarm of point.alarms) cfg.createRule(reg.id, alarm.operator, alarm.threshold, alarm.message)
          registers++
        }
      }
      return { groups: parsed.groups.length, registers, errors: [] }
    })
    result.warnings = [...parsed.warnings, ...result.warnings]
    if (!result.errors.length) {
      try { cfg.log('INFO', 'sink', 'importPointBook ' + objectId + ' -> groups=' + result.groups + ' regs=' + result.registers) }
      catch { result.warnings.push('点位表已提交，但日志写入失败；请核对返回结果，勿重复导入。') }
    }
    return result
  }

  localExportDeviceName(objectId: number) {
    return String(this.ctx.config.getObject?.(objectId)?.name ?? `device-${objectId}`)
  }

  async estimateExport(objectId: number, start: string, end: string, registerIds?: number[]) {
    const registers = this.exportRegisters(objectId, start, end, registerIds)
    const deviceName = this.localExportDeviceName(objectId)
    const counts = registers.length && typeof this.ctx.store.countObjectForExport === 'function'
      ? await this.ctx.store.countObjectForExport(objectId, start, end, historyExportReadRanges(registers))
      : { rawRows: 0, timestamps: 0 }
    return { ...counts, pointCount: registers.length, deviceName }
  }

  /** Bind a multi-device job to one workspace and the definitions seen in the preview. */
  prepareDatabaseExport(request: DatabaseExportRequest) {
    const store = this.ctx.store as DuckDBStore
    const owner = store.captureExportReadHandle()
    const start = new Date(request.startMs).toISOString()
    const end = new Date(request.endMs).toISOString()
    // Point definitions change at whole milliseconds. Stored samples can also have microseconds.
    const definitionEnd = new Date(request.endMs - 1).toISOString()
    const points = (id: number) => request.layout === 'long' ? [] : this.exportRegisters(id, start, definitionEnd)
    const devices = request.deviceIds.map(deviceId => ({
      deviceId, name: this.localExportDeviceName(deviceId), registers: points(deviceId),
    }))
    // Changing CSV/XLSX, display timezone or raw/physical mode does not alter the selected rows.
    const fingerprint = createHash('sha256').update(JSON.stringify([owner.storeScope, start, end, request.layout, devices])).digest('hex')
    const validate = () => {
      if (store !== this.ctx.store) throw new Error('工作区已切换，请重新预览。')
      store.validateExportReadHandle(owner)
    }
    return {
      start, end, fingerprint, validate,
      devices: devices.map(({ deviceId, name, registers }) => ({
        deviceId, name,
        async preview() {
          validate()
          const ranges = request.layout === 'long' ? undefined : historyExportReadRanges(registers)
          const rows = await store.previewExportRows(deviceId, start, end, ranges)
          validate()
          return { deviceId, pointCount: registers.length, ...rows }
        },
        assertCurrent: () => {
          validate()
          if (this.localExportDeviceName(deviceId) !== name || JSON.stringify(points(deviceId)) !== JSON.stringify(registers)) {
            throw new Error('设备或点位已更改，请重新预览。')
          }
        },
      })),
    }
  }

  /** Stream from one history snapshot, then publish only after both the transaction and file succeed. */
  async exportToFile(options: {
    objectId: number
    start: string
    end: string
    registerIds?: number[]
    tzOffsetMin?: number
    format: 'csv' | 'xlsx'
    filePath: string
    clean?: boolean
    valueMode?: ExportValueMode
    layout?: 'wide' | 'long'
    timeZone?: string
    endExclusive?: boolean
    batchTimestamps?: number
    signal?: AbortSignal
    onProgress?: (progress: { exportedTimestamps: number; exportedRawRows: number; bytesWritten: number; totalTimestamps: number; totalRawRows: number }) => void
  }) {
    const { objectId, start, end, registerIds, tzOffsetMin = 0, format, filePath, clean = true,
      valueMode, batchTimestamps = 2000, signal, onProgress } = options
    signal?.throwIfAborted()
    const long = options.layout === 'long'
    if (long && (registerIds?.length || (valueMode && valueMode !== 'raw'))) throw new Error('原始长表仅支持全部原始字。')
    const definitionEnd = options.endExclusive ? new Date(Date.parse(end) - 1).toISOString() : end
    const registers = long ? [] : this.exportRegisters(objectId, start, definitionEnd, registerIds)
    const store = this.ctx.store
    if (typeof store.withExportSnapshot !== 'function') throw new Error('当前存储引擎不支持快照导出。')
    const ranges = long ? undefined : historyExportReadRanges(registers)
    const clock = exportClock(options.timeZone, tzOffsetMin)
    const { pointColumns, modes, header } = exportLayout(registers, tzOffsetMin, format, valueMode, clean)
    header[0] = format === 'csv' ? `timestamp(${clock.label})` : `timestamp (${clock.label})`
    if (long) header.push('timestampMs', 'objectId', 'slaveId', 'area', 'address', 'rawValue', 'quality', 'batchId')
    const batchSize = Math.max(1, Math.min(Math.trunc(batchTimestamps) || 2000, long ? 128 : Math.floor(200_000 / header.length)))
    const progress = { exportedTimestamps: 0, exportedRawRows: 0, totalTimestamps: 0, totalRawRows: 0, bytesWritten: 0 }
    let sheets = 1

    const encodeRow = (timestampMs: number, words: ExportWord[]) => {
      const cells: Array<string | boolean | null> = [preciseTime(clock.format(timestampMs), words[0]?.subMsUs)]
      const byArea = new Map<string, ExportWord[]>()
      for (const word of words) {
        const group = byArea.get(word.area)
        if (group) group.push(word)
        else byArea.set(word.area, [word])
      }
      for (const { register, area } of pointColumns) {
        const sample = decodeHistoricalSampleAt(register, timestampMs, byArea.get(area) ?? [])
        for (const mode of modes) {
          if (sample?.value == null) cells.push(null)
          else if (mode === 'physical') cells.push(physicalValue(sample.value, register).value)
          else cells.push(formatRegisterValue(register.dataType, sample.words))
        }
        if (!clean) cells.push(historyVerificationLabel[sample?.verification ?? 'unknown'], sample?.verification === 'verified')
      }
      return cells
    }

    mkdirSync(dirname(filePath), { recursive: true })
    const tmpPath = join(dirname(filePath), `.${randomUUID()}.part`)
    const stream = createWriteStream(tmpPath, { flags: 'wx', highWaterMark: 256 * 1024 })
    const streamDone = finished(stream)
    // The stream can fail while DuckDB is reading a batch, before we await completion.
    void streamDone.catch(() => {})
    const writeCsv = async (text: string) => {
      if (stream.errored) throw stream.errored
      if (!stream.write(text)) await once(stream, 'drain')
    }
    let writer: ExcelJS.stream.xlsx.WorkbookWriter | undefined
    let sheet: ExcelJS.Worksheet | undefined
    const openSheet = (workbook: ExcelJS.stream.xlsx.WorkbookWriter) => {
      const next = workbook.addWorksheet(sheets === 1 ? 'data' : `data_${sheets}`)
      next.columns = header.map(label => ({ header: label, width: Math.max(22, label.length + 2) }))
      next.getRow(1).commit()
      return next
    }
    try {
      // Admit the read immediately, so a workspace switch cannot separate definitions from the data source.
      const opened = once(stream, 'open')
      void opened.catch(() => {})
      await store.withExportSnapshot(objectId, start, end, ranges, async (snapshot: ExportSnapshot) => {
        signal?.throwIfAborted()
        progress.totalTimestamps = snapshot.timestamps
        progress.totalRawRows = snapshot.rawRows
        onProgress?.({ ...progress })
        await opened
        if (format === 'csv') {
          await writeCsv('\uFEFF' + header.map(escapeCsv).join(',') + '\n')
        } else {
          const ExcelJS = await loadExcelJS()
          writer = new ExcelJS.stream.xlsx.WorkbookWriter({ stream, useStyles: false, useSharedStrings: false })
          sheet = openSheet(writer)
        }

        let rowsInSheet = 0
        for await (const byTime of snapshot.batches(batchSize)) {
          signal?.throwIfAborted()
          if (stream.errored) throw stream.errored
          const lines: string[] = []
          const emit = (row: Array<string | boolean | number | null>) => {
            if (writer && sheet) {
              if (rowsInSheet === 1_000_000) {
                sheet.commit()
                sheets++
                sheet = openSheet(writer)
                rowsInSheet = 0
              }
              sheet.addRow(row).commit()
              rowsInSheet++
            } else {
              lines.push(row.map(cell => escapeCsv(String(cell ?? ''))).join(','))
            }
          }
          for (const [timestamp, words] of byTime) {
            progress.exportedRawRows += words.length
            if (!long) emit(encodeRow(timestamp, words))
            else {
              const stamp = preciseTime(clock.format(timestamp), words[0]?.subMsUs)
              for (const w of words) emit([stamp, timestamp, objectId, w.slaveId, w.area, w.address, w.rawValue, w.quality, w.batchId])
              if (lines.length >= 4096) {
                await writeCsv(lines.join('\n') + '\n')
                lines.length = 0
              }
            }
          }
          if (lines.length) await writeCsv(lines.join('\n') + '\n')
          progress.exportedTimestamps += byTime.size
          progress.bytesWritten = stream.bytesWritten
          onProgress?.({ ...progress })
          await new Promise<void>(resolve => setImmediate(resolve))
          signal?.throwIfAborted()
        }
        if (progress.exportedTimestamps !== snapshot.timestamps || progress.exportedRawRows !== snapshot.rawRows) {
          throw new Error('导出记录数与历史快照不一致，未生成文件。')
        }
      }, options.endExclusive)
      signal?.throwIfAborted()
      if (stream.errored) throw stream.errored
      if (writer && sheet) {
        sheet.commit()
        if (!long) {
          const meta = writer.addWorksheet('点位信息')
          meta.columns = [44, 12, 12, 10, 22, 12, 18, 16, 14, 12, 30, 30, 36, 14, 14, 16, 16, 48].map(width => ({ width }))
          meta.addRow(['数据列', '点位ID', '分组ID', '从站', '数据区', '地址', '数据类型', '列单位', '数值类型', ...versionColumns]).commit()
          for (const { register: r, labels, area } of pointColumns) {
            modes.forEach((mode, i) => {
              meta.addRow([labels[i], r.registerId ?? r.id, r.groupId ?? null, r.slaveId ?? null, area, r.startAddress, r.dataType,
                mode === 'physical' ? r.unit ?? '' : '', mode === 'physical' ? '物理值' : '原始值', ...versionCells(r)]).commit()
            })
          }
          meta.commit()
        }
        await Promise.race([writer.commit(), streamDone])
      } else {
        stream.end()
      }
      await streamDone
      signal?.throwIfAborted()
      progress.bytesWritten = statSync(tmpPath).size
      publishExport(tmpPath, filePath)
      return { filePath, exportedTimestamps: progress.exportedTimestamps, exportedRawRows: progress.exportedRawRows, bytesWritten: progress.bytesWritten, sheets }
    } finally {
      if (!stream.writableFinished) {
        ;(writer as any)?.zip?.abort?.()
        stream.destroy()
        await streamDone.catch(() => {})
      }
      try { unlinkSync(tmpPath) } catch (error) {
        if ((error as NodeJS.ErrnoException).code !== 'ENOENT') throw error
      }
    }
  }
}

export function apply(ctx: Context): void {
  ctx.provide('sink', new Sink(ctx))
}
