import { randomUUID } from 'node:crypto'
import net from 'node:net'
import { otaWriteTarget, registerWriteChannel, type PendingRegisterWrites, type BoundOtaPlan, type BoundOtaReceipt, type BoundOtaState } from '../../core/src/guarded-register-write.ts'
import type { DatabaseSync } from 'node:sqlite'
import { DATA_TYPES, decodeRegister, encodeRegister, registerWidth, baseType } from '../../core/src/codec.ts'
import { parseRegisterWriteValue } from '../../core/src/register-write-value.ts'
import { illegalWriteFunctionMessage, registerWriteSource, registerWriteSourceMatches, writeConflict, type GuardedWritePlan, type GuardedWriteResult, type GuardedWriteState, type RegisterWriteOutcomeState } from '../../core/src/guarded-register-write.ts'

// Exact terminal message emitted by the old fixed-wire receive path after a frame matched.
// The old driver could return this result only after its dedicated handle closed.
const legacyIllegalFunction = '设备返回 Modbus 异常码 1；可能已执行，请现场核实，不要自动重发。'

function recoverLegacyIllegalFunctionResults(db: DatabaseSync) {
  const receipts = db.prepare("SELECT id,channel,plan FROM register_write_operations WHERE state='unknown' AND message=?").all(legacyIllegalFunction)
  const reject = db.prepare("UPDATE register_write_operations SET state='rejected',message=? WHERE id=? AND state='unknown' AND message=?")
  const cancel = db.prepare("UPDATE register_write_operations SET state='not-sent',message='历史拒绝回执已结案，旧的未提交计划已取消。' WHERE channel=? AND state='prepared'")
  for (const receipt of receipts) {
    let plan: GuardedWritePlan
    try { plan = JSON.parse(String(receipt.plan)) }
    catch { continue }
    const device = plan?.source?.device
    if (!device || plan.version !== 1 || plan.id !== receipt.id || plan.channel !== receipt.channel ||
        (plan.functionCode !== 6 && plan.functionCode !== 16) ||
        (device.transport !== 'tcp' && device.transport !== 'rtu') ||
        typeof device.ip !== 'string' || plan.channel !== registerWriteChannel(device)) continue
    const result = reject.run(illegalWriteFunctionMessage(plan.functionCode), plan.id, legacyIllegalFunction)
    if (result.changes) cancel.run(plan.channel)
  }
}

export function installRegisterWriteSchema(db: DatabaseSync) {
  db.exec(`CREATE TABLE IF NOT EXISTS register_write_revision(singleton INTEGER PRIMARY KEY CHECK(singleton=1), revision TEXT NOT NULL);
    INSERT OR IGNORE INTO register_write_revision VALUES(1, lower(hex(randomblob(32))));
    CREATE TABLE IF NOT EXISTS register_write_operations(id TEXT PRIMARY KEY, channel TEXT NOT NULL, state TEXT NOT NULL, plan TEXT NOT NULL, message TEXT NOT NULL DEFAULT '');
    CREATE INDEX IF NOT EXISTS register_write_channel ON register_write_operations(channel,state);
    CREATE TABLE IF NOT EXISTS ota_write_operations(id TEXT PRIMARY KEY, channel TEXT NOT NULL, device_id INTEGER NOT NULL, state TEXT NOT NULL, plan TEXT NOT NULL, message TEXT NOT NULL DEFAULT '');
    CREATE INDEX IF NOT EXISTS ota_write_channel ON ota_write_operations(channel,state);
    CREATE INDEX IF NOT EXISTS ota_write_device ON ota_write_operations(device_id);`)
  recoverLegacyIllegalFunctionResults(db)
  // Database triggers include other SQLite connections and bulk/legacy import paths. Rolled-back edits do not advance it.
  for (const table of ['monitor_objects', 'register_groups', 'registers']) for (const event of ['INSERT', 'UPDATE', 'DELETE']) {
    db.exec(`CREATE TRIGGER IF NOT EXISTS write_revision_${table}_${event} AFTER ${event} ON ${table}
      BEGIN UPDATE register_write_revision SET revision=lower(hex(randomblob(32))) WHERE singleton=1; END`)
  }
}

/** Persistent one-use operations. No network call/await is permitted in the final SQLite critical section. */
export class RegisterWrites {
  // Scope alone is not ownership: only this instance can complete a claim it committed.
  private readonly claimed = new Set<string>()
  private readonly acceptanceAttempted = new Set<string>()
  private readonly otaClaims = new Set<string>()
  constructor(private database: () => DatabaseSync, private scope: () => string,
    private graph: (id: number) => { device: any; group: any; register: any; registers: any[] }, private failedRollback: (error: unknown) => void) {}
  private transaction<T>(action: (db: DatabaseSync) => T): T {
    const db = this.database()
    if (db.isTransaction) throw writeConflict('配置正在变更，请稍后重新准备。')
    db.exec('BEGIN IMMEDIATE')
    try { const result = action(db); db.exec('COMMIT'); return result }
    catch (error) {
      try { db.exec('ROLLBACK') } catch (rollback) { this.failedRollback(new AggregateError([error, rollback], '写入计划事务回滚失败')) }
      throw error
    }
  }
  private revision(db: DatabaseSync) {
    const row = db.prepare('SELECT revision FROM register_write_revision WHERE singleton=1').get()
    if (!row || typeof row.revision !== 'string' || !/^[a-f0-9]{64}$/.test(row.revision)) throw writeConflict('配置代际不可用。')
    return row.revision
  }
  private row(db: DatabaseSync, id: string): GuardedWriteResult {
    if (typeof id !== 'string' || !/^[a-f0-9-]{36}$/.test(id)) throw writeConflict('写入计划不存在。')
    const row = db.prepare('SELECT * FROM register_write_operations WHERE id=?').get(id)
    if (!row) throw writeConflict('写入计划不存在。')
    const legacyReview = row.state === 'reviewed-unknown'
    return { version: 1, id, state: (legacyReview ? 'unknown' : row.state) as GuardedWriteState, plan: JSON.parse(String(row.plan)),
      message: legacyReview ? '旧版人工核实记录不能证明原发送者已停止；原结果仍未知，保持通道阻止。' : String(row.message) }
  }
  get(id: string) {
    const db = this.database(), result = this.row(db, id)
    if (result.state === 'prepared') return this.transaction(transaction => this.refreshPrepared(transaction, id))
    // A different scope can be another live connection/process, not a stopped sender.
    // Keep its durable blocker untouched; this observation cannot establish termination.
    if (result.state === 'sending' && result.plan.scope !== this.scope()) {
      return { ...result, message: '原发送者是否已停止尚未核实；保留发送中记录与通道阻止，不自动重发或解除。' }
    }
    return result
  }
  has(id: string) { return !!this.database().prepare('SELECT id FROM register_write_operations WHERE id=?').get(id) }
  private channelHasOta(db: DatabaseSync, channel: string) {
    return !!db.prepare("SELECT id FROM ota_write_operations WHERE channel=? AND state IN ('sending','unknown') LIMIT 1").get(channel)
  }
  private otaReceipt(row: any): BoundOtaReceipt {
    return { plan: JSON.parse(String(row.plan)), state: row.state, message: String(row.message) }
  }
  getOta(id: string) {
    const row = this.database().prepare('SELECT plan,state,message FROM ota_write_operations WHERE id=?').get(id)
    return row && this.otaReceipt(row)
  }
  otaStatus(deviceId: number, channel?: string) {
    const db = this.database()
    const channelRow = channel && db.prepare("SELECT plan,state,message FROM ota_write_operations WHERE channel=? AND state IN ('sending','unknown') ORDER BY rowid DESC LIMIT 1").get(channel)
    const row = channelRow || db.prepare('SELECT plan,state,message FROM ota_write_operations WHERE device_id=? ORDER BY rowid DESC LIMIT 1').get(deviceId)
    return row && this.otaReceipt(row)
  }
  claimOta(id: string, getDevice: () => any, expected: unknown, firmwareId: number, size: number, crc32: number, chunkSize: number) {
    const result = this.transaction(db => {
      const device = getDevice()
      if (!/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/.test(id)) throw Object.assign(new Error('升级请求 ID 无效。'), { statusCode: 400 })
      const deviceTarget = device && otaWriteTarget(device)
      if (!deviceTarget || !registerWriteSourceMatches(expected, deviceTarget)) throw writeConflict('设备升级目标已变化，请重新选择设备。')
      const previous = this.getOta(id)
      if (previous) {
        if (!registerWriteSourceMatches(previous.plan.device, deviceTarget) || previous.plan.firmwareId !== firmwareId || previous.plan.size !== size || previous.plan.crc32 !== crc32 || previous.plan.chunkSize !== chunkSize) throw writeConflict('升级请求 ID 已用于其他设备、固件或分块设置。')
        return { receipt: previous, claimed: false }
      }
      if (device.mode !== 'master' || !['tcp', 'rtu'].includes(device.transport) || !Number.isInteger(device.slaveId) || device.slaveId < 1 || device.slaveId > 247) throw writeConflict('升级需要主站设备及 1–247 的从站地址。')
      if (device.transport === 'tcp' && (!net.isIP(device.ip) || !Number.isInteger(device.port) || device.port < 1 || device.port > 65535)) throw writeConflict('TCP 升级需要明确的 IP 地址和端口。')
      if (device.transport === 'rtu' && (!device.serialPath || device.dataBits !== 8 || !Number.isInteger(device.baudRate) || device.baudRate < 300 || device.baudRate > 4000000 || !['none', 'even', 'odd'].includes(device.parity) || ![1, 2].includes(device.stopBits) || !['none', 'rtscts', 'xonxoff'].includes(device.flowControl))) throw writeConflict('RTU 升级串口参数无效。')
      const channel = registerWriteChannel(deviceTarget)
      if (this.channelHasOta(db, channel) || db.prepare("SELECT id FROM register_write_operations WHERE channel=? AND state IN ('sending','unknown','reviewed-unknown') LIMIT 1").get(channel)) throw writeConflict('该通道已有未完成写入或升级，请查看原结果。')
      const plan: BoundOtaPlan = { id, scope: this.scope(), revision: this.revision(db), channel, device: deviceTarget, firmwareId, size, crc32, chunkSize }
      db.prepare("INSERT INTO ota_write_operations(id,channel,device_id,state,plan) VALUES(?,?,?,'sending',?)").run(id, channel, deviceTarget.id, JSON.stringify(plan))
      return { receipt: { plan, state: 'sending' as const, message: '' }, claimed: true }
    })
    if (result.claimed) this.otaClaims.add(id)
    return result
  }
  sendOta(plan: BoundOtaPlan, device: () => any, send: () => void) {
    this.transaction(db => {
      const row = this.getOta(plan.id)
      if (plan.scope !== this.scope() || !this.otaClaims.has(plan.id) || row?.state !== 'sending' || JSON.stringify(row.plan) !== JSON.stringify(plan)) throw writeConflict('升级操作已失去发送所有权。')
      const current = device()
      if (!current || this.revision(db) !== plan.revision || !registerWriteSourceMatches(plan.device, otaWriteTarget(current))) throw writeConflict('配置在升级期间变化，已停止继续发送。')
      send()
    })
  }
  finishOta(plan: BoundOtaPlan, state: Exclude<BoundOtaState, 'sending'>, message: string) {
    if (plan.scope !== this.scope() || !this.otaClaims.has(plan.id)) throw writeConflict('升级操作已失去结果记录权限。')
    this.transaction(db => {
      db.prepare("UPDATE ota_write_operations SET state=?,message=? WHERE id=? AND state='sending'").run(state, message, plan.id)
    })
    this.otaClaims.delete(plan.id)
  }
  pending(device: any, registerId?: number): PendingRegisterWrites {
    if (!device) throw Object.assign(new Error('设备或点位不存在。'), { statusCode: 404 })
    const channel = registerWriteChannel(device)
    const rows = this.database().prepare("SELECT id FROM register_write_operations WHERE channel=? AND state IN ('sending','unknown','reviewed-unknown') ORDER BY rowid").all(channel)
    const operations = rows.map(row => this.get(String(row.id))).filter(row => row.state === 'sending' || row.state === 'unknown')
    return { version: 1, deviceId: device.id, ...(registerId === undefined ? {} : { registerId }), channel, operations }
  }
  prepare(id: number, value: unknown, expected: unknown, method?: unknown, requestId?: string): GuardedWriteResult {
    return this.transaction(db => {
      const { device, group, register: r, registers } = this.graph(id)
      if (!device || !group || !r || group.objectId !== device.id || r.objectId !== device.id || r.groupId !== group.id || group.functionCode !== r.functionCode) throw writeConflict('点位、分组与设备关系无效。')
      const source = registerWriteSource(device, group, r)
      // Canonical projection, plus strict shape, prevents clients dropping source fields.
      if (!registerWriteSourceMatches(expected, source)) throw writeConflict('页面与后台的设备、从站或点位配置不一致，本次未发送。请关闭写入框并刷新页面后重试。')
      if (method !== undefined && method !== 'single' && method !== 'multiple') throw Object.assign(new Error('写入方式无效，请选择 FC06 或 FC16。'), { statusCode: 400 })
      if (device.mode !== 'master' || !['tcp', 'rtu'].includes(device.transport) || r.functionCode !== 3) throw writeConflict('当前支持主站保持寄存器 FC06/FC16 写入；该点位不支持。')
      if (!Number.isInteger(group.slaveId) || group.slaveId < 1 || group.slaveId > 247) throw writeConflict('从站地址必须为 1–247，不使用广播写入。')
      if (device.transport === 'tcp' && (!net.isIP(device.ip) || !Number.isInteger(device.port) || device.port < 1 || device.port > 65535)) throw writeConflict('条件写入需要明确的 IP 地址和端口，不能使用动态域名。')
      if (device.transport === 'rtu' && (!device.serialPath || device.dataBits !== 8 || !Number.isInteger(device.baudRate) || device.baudRate < 300 || device.baudRate > 4000000 || !['none', 'even', 'odd'].includes(device.parity) || ![1, 2].includes(device.stopBits) || !['none', 'rtscts', 'xonxoff'].includes(device.flowControl))) throw writeConflict('请核对 RTU 串口参数，数据位须为 8。')
      if (!(DATA_TYPES as readonly string[]).includes(r.dataType)) throw writeConflict('点位类型不受支持。')
      const width = registerWidth(r.dataType)
      if (method === 'single' && width > 1) throw Object.assign(new Error('此类型占用多个寄存器，请选择 FC16 写多个寄存器。'), { statusCode: 400 })
      if (!Number.isInteger(r.startAddress) || r.startAddress < 0 || !Number.isInteger(group.startAddress) || !Number.isInteger(group.quantity) || r.startAddress < group.startAddress || r.startAddress + width > group.startAddress + group.quantity || r.startAddress + width > 65536) throw writeConflict('点位字宽超出分组范围。')
      let covered = -1
      for (const item of [...registers].sort((a, b) => a.startAddress - b.startAddress || a.id - b.id)) {
        if (item.id === r.id && item.startAddress < covered) throw writeConflict('该地址已被前一个多字点位覆盖，请选择实际点位。')
        if (item.startAddress >= covered) covered = item.startAddress + registerWidth(item.dataType)
      }
      const parsed = parseRegisterWriteValue(r.dataType, value), type = baseType(r.dataType)
      if (/^(u?int)(16|32|64)$/.test(type)) {
        const n = BigInt(parsed), bits = BigInt(width * 16), unsigned = type.startsWith('u')
        if (typeof parsed === 'number' && !Number.isSafeInteger(parsed) || n < (unsigned ? 0n : -(1n << (bits - 1n))) || n > (unsigned ? (1n << bits) - 1n : (1n << (bits - 1n)) - 1n)) throw Object.assign(new Error('写入整数超出点位类型范围。'), { statusCode: 400 })
      }
      const words = encodeRegister(r.dataType, parsed)
      const decoded = decodeRegister(r.dataType, words)
      if (typeof decoded === 'number' && !Number.isFinite(decoded)) throw Object.assign(new Error('编码后数值无效。'), { statusCode: 400 })
      if (requestId !== undefined) {
        if (!/^[a-f0-9]{8}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{12}$/i.test(requestId)) throw Object.assign(new Error('request_id 必须为 UUID。'), { statusCode: 400 })
        requestId = requestId.toLowerCase()
        if (db.prepare('SELECT id FROM register_write_operations WHERE id=?').get(requestId)) {
          const previous = this.row(db, requestId)
          if (!registerWriteSourceMatches(source, previous.plan.source) || JSON.stringify(words) !== JSON.stringify(previous.plan.words) || previous.plan.functionCode !== (method === 'multiple' || words.length > 1 ? 16 : 6)) throw writeConflict('request_id 已用于其他指令，不能更换目标、值或写入方式。')
          return previous
        }
      }
      const channel = device.transport === 'tcp' ? `tcp:${device.ip.toLowerCase()}:${device.port}` : `rtu:${String(device.serialPath).toLowerCase().replace(/^\\\\\.\\/, '')}`
      if (this.channelHasOta(db, channel)) throw writeConflict('该通道有进行中或结果未知的固件升级，请查看固件页。')
      if (db.prepare("SELECT id FROM register_write_operations WHERE channel=? AND state IN ('sending','unknown','reviewed-unknown')").get(channel)) throw Object.assign(writeConflict('此通道有执行中或结果未知的写入，请查看上次记录；无法证明原发送者已停止时保持阻止。'), { code: 'REGISTER_WRITE_BLOCKED' })
      const plan: GuardedWritePlan = { version: 1, id: requestId ?? randomUUID(), scope: this.scope(), revision: this.revision(db), channel, source,
        value: String(parsed), words, functionCode: method === 'multiple' || words.length > 1 ? 16 : 6, timeoutMs: Math.max(100, Math.min(60000, device.timeoutMs || 3000)), expiresAt: Date.now() + 120000 }
      db.prepare("INSERT INTO register_write_operations(id,channel,state,plan) VALUES(?,?,'prepared',?)").run(plan.id, channel, JSON.stringify(plan))
      return this.row(db, plan.id)
    })
  }
  claim(id: string) {
    const result = this.transaction(db => {
      const operation = this.refreshPrepared(db, id)
      if (operation.state !== 'prepared') return { operation, claimed: false }
      this.assertPlan(db, operation.plan)
      if (this.channelHasOta(db, operation.plan.channel) || db.prepare("SELECT id FROM register_write_operations WHERE channel=? AND state IN ('sending','unknown','reviewed-unknown')").get(operation.plan.channel)) {
        db.prepare("UPDATE register_write_operations SET state='not-sent',message='通道已有未完成的操作，本次未发送；请查看并处理上次操作。' WHERE id=? AND state='prepared'").run(id)
        return { operation: this.row(db, id), claimed: false }
      }
      db.prepare("UPDATE register_write_operations SET state='sending',message='正在发送，请勿重复操作。' WHERE id=?").run(id)
      return { operation: this.row(db, id), claimed: true }
    })
    if (result.claimed) this.claimed.add(id)
    return result
  }
  private assertOwnership(operation: GuardedWriteResult) {
    if (operation.plan.scope !== this.scope() || !this.claimed.has(operation.id)) {
      throw this.ownershipConflict('当前配置连接没有该操作的发送所有权；保持阻止，不能替原发送者记账或重新发送。')
    }
  }
  private ownershipConflict(message: string) {
    return Object.assign(new Error(message), { statusCode: 409, code: 'REGISTER_WRITE_OWNER_UNVERIFIED' })
  }
  private assertPlan(db: DatabaseSync, plan: GuardedWritePlan) {
    if (plan.scope !== this.scope()) throw writeConflict('程序或工作区已重启，旧写入尚未发送，已取消；可以重新写入。')
    if (Date.now() > plan.expiresAt) throw writeConflict('旧写入已过期且尚未发送，已取消；可以重新写入。')
    if (this.revision(db) !== plan.revision) throw writeConflict('配置已更新，旧写入尚未发送，已取消；请核对后重新写入。')
    const graph = this.graph(plan.source.register.id)
    if (!graph.device || !graph.group || !graph.register || !registerWriteSourceMatches(plan.source, registerWriteSource(graph.device, graph.group, graph.register))) throw writeConflict('写入目标已变化，本次未发送，请刷新页面后重新写入。')
  }
  private refreshPrepared(db: DatabaseSync, id: string): GuardedWriteResult {
    const operation = this.row(db, id)
    if (operation.state !== 'prepared') return operation
    try { this.assertPlan(db, operation.plan) }
    catch (error) {
      if ((error as any)?.code !== 'WRITE_SOURCE_CHANGED') throw error
      // Only unclaimed plans are retired. An accepted/sending/unknown command is never labelled not-sent.
      db.prepare("UPDATE register_write_operations SET state='not-sent',message=? WHERE id=? AND state='prepared'").run((error as Error).message, id)
    }
    return this.row(db, id)
  }
  send(plan: GuardedWritePlan, accept: () => void) {
    // This lock excludes other SQLite writers until bytes have been handed to the fixed native handle.
    // No SDK queue or reconnect callback can choose another target after this boundary.
    return this.transaction(db => {
      const operation = this.row(db, plan.id)
      this.assertOwnership(operation)
      this.assertPlan(db, plan)
      if (operation.state !== 'sending' || JSON.stringify(operation.plan) !== JSON.stringify(plan)) throw writeConflict('计划已执行或不匹配。')
      if (this.acceptanceAttempted.has(plan.id)) throw this.ownershipConflict('该操作已尝试提交，不能再次进入发送；结果不明确时保持阻止。')
      // Consume before the callback. A thrown callback or failed commit is not proof of no submission.
      this.acceptanceAttempted.add(plan.id)
      accept()
    })
  }
  finish(id: string, state: RegisterWriteOutcomeState, message: string) {
    const result = this.transaction(db => {
      const operation = this.row(db, id)
      this.assertOwnership(operation)
      db.prepare("UPDATE register_write_operations SET state=?,message=? WHERE id=? AND state='sending'").run(state, message, id)
      return this.row(db, id)
    })
    this.claimed.delete(id); this.acceptanceAttempted.delete(id)
    return result
  }
  cancelPrepared(id: string) {
    return this.transaction(db => {
      this.row(db, id)
      // Serializes with claim: a late execute sees not-sent; an already claimed operation is untouched.
      db.prepare("UPDATE register_write_operations SET state='not-sent',message='已取消尚未提交的写入。' WHERE id=? AND state='prepared'").run(id)
      return this.row(db, id)
    })
  }
  reviewUnknown(id: string) {
    const operation = this.get(id)
    if (operation.state !== 'unknown') throw writeConflict('只能核实结果未知的操作；发送中记录保持阻止。')
    throw this.ownershipConflict('该操作仍缺少明确的设备拒绝回执，通道继续保留阻止。')
  }
}
