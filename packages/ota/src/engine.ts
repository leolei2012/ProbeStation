import { mkdirSync, writeFileSync, readFileSync, unlinkSync } from 'node:fs'
import { join, resolve } from 'node:path'
import { closeResourceDependents, throwCleanupErrors } from '../../core/src/resource-close.ts'
import type { BoundOtaPlan, BoundOtaState } from '../../core/src/guarded-register-write.ts'
import { createNativeDeviceWire, type BoundWire } from '../../modbus/src/bound-write.ts'
import {
  crc32, buildStartPdu, buildDataPdu, buildEndPdu, buildStatusPdu,
  wrapRtu, wrapTcp, unwrapRtu, unwrapTcp, parseResponsePdu, expectLen,
  CMD_START, CMD_DATA, CMD_END, CMD_STATUS, ST_OK, ST_BAD_BLOCK,
} from './frame.ts'

export type UpgradeState = 'idle' | 'starting' | 'transferring' | 'verifying' | 'done' | 'failed' | 'aborted' | 'unknown'
export interface UpgradeRequest {
  request_id: string
  device_id: number
  firmware_id: number
  expected_device: unknown
  size: number
  crc32: number
  chunk_size?: number
}

export interface UpgradeTask {
  task_id: string
  deviceId: number
  state: UpgradeState
  currentBlock: number
  totalBlocks: number
  percent: number
  error?: string
}

/** 默认 IAP 单块数据字节数（对齐设备侧 MB_IAP_MAX_DATA=128）。 */
export const DEFAULT_CHUNK_SIZE = 128

/** 单次 START/DATA 交换超时（ms）：设备端只是收参数/存一块，秒回即可，太长反而拖慢失败收敛。 */
export const DEFAULT_EXCHANGE_TIMEOUT = 8000

/**
 * END/verifying 交换超时（ms）：
 * END 触发设备端整镜像 CRC 校验 + flash 页写，比 DATA 单块慢。
 * 实测约 100~150ms（老固件逐位 CRC）、查表 CRC 版约 15ms，叠加整段页写累积——
 * 此值取 2000ms 提供充足余量，仍能对「设备真不回/跳转」较快判失败。可按需在此调整。
 */
export const DEFAULT_END_TIMEOUT = 2000

export class OtaEngine {
  private tasks = new Map<number, UpgradeTask>()
  private busy = new Map<number, Promise<void>>()
  private aborting = new Set<number>()
  private readonly dataDir: string
  private closing = false
  private closeTask: Promise<void> | undefined
  /** Wait for accepted work; do not invent a hardware abort policy or send additional commands. */
  close(): Promise<void> {
    if (this.closeTask) return this.closeTask
    this.closing = true
    return this.closeTask = this.finishClose()
  }
  private async finishClose(): Promise<void> {
    const errors = await closeResourceDependents(this), results = await Promise.allSettled([...this.busy.values()])
    errors.push(...results.flatMap(result => result.status === 'rejected' ? [result.reason] : []))
    throwCleanupErrors(errors, 'OTA work failed during shutdown')
  }

  constructor(private ctx: any, dataDir?: string, private openWire = createNativeDeviceWire) {
    this.dataDir = resolve(dataDir ?? 'data')
  }

  /** 固件目录：固定 <dataDir>/firmware。 */
  private firmwareDir(): string {
    const dir = join(this.dataDir, 'firmware')
    mkdirSync(dir, { recursive: true })
    return dir
  }

  /** 依据落盘的相对 filePath（通常 'firmware/firmware_<id>.bin'）解析绝对路径。 */
  private resolveFirmwarePath(rec: any, id: number): string {
    return rec.filePath ? resolve(this.dataDir, rec.filePath) : join(this.firmwareDir(), 'firmware_' + id + '.bin')
  }

  /** 上传固件：落盘 + 记录 + 算 CRC32。返回 { firmware_id, size, crc32 }。 */
  uploadFirmware(name: string, version: string, content: Buffer): { firmware_id: number; size: number; crc32: number } {
    const size = content.length
    const c = crc32(content)
    const rec = this.ctx.config.createFirmware(name, version, size, c, null)
    const rel = 'firmware/firmware_' + rec.id + '.bin'
    writeFileSync(join(this.firmwareDir(), 'firmware_' + rec.id + '.bin'), content)
    this.ctx.config.setFirmwarePath(rec.id, rel)
    return { firmware_id: rec.id, size, crc32: c }
  }

  listFirmwares(): any[] { return this.ctx.config.listFirmwares() }

  /** 删除固件：落盘文件 + 数据库记录。 */
  deleteFirmware(firmwareId: number): { ok: boolean } {
    const rec = this.ctx.config.getFirmware(firmwareId)
    if (!rec) return { ok: false }
    const abs = this.resolveFirmwarePath(rec, firmwareId)
    try { unlinkSync(abs) } catch { /* 文件可能已不存在 */ }
    this.ctx.config.deleteFirmware(firmwareId)
    return { ok: true }
  }

  /** 读固件内容。 */
  private readFirmware(firmwareId: number): { content: Buffer; rec: any } {
    const rec = this.ctx.config.getFirmware(firmwareId)
    if (!rec) throw new Error('firmware not found')
    const abs = this.resolveFirmwarePath(rec, firmwareId)
    return { content: readFileSync(abs), rec }
  }

  /** 发起升级（异步，立即返回）。 */
  startUpgrade(request: UpgradeRequest): { task_id: string; device_id: number } {
    if (this.closing) throw new Error('OTA is closing or closed')
    const { request_id, device_id: deviceId, firmware_id: firmwareId, size, crc32: checksum } = request
    const chunk = request.chunk_size ?? DEFAULT_CHUNK_SIZE
    if (typeof request_id !== 'string' || !Number.isSafeInteger(deviceId) || deviceId < 1 || !Number.isSafeInteger(firmwareId) || firmwareId < 1 ||
        !Number.isSafeInteger(size) || size < 1 || !Number.isInteger(checksum) || checksum < 0 || checksum > 0xffffffff ||
        !Number.isInteger(chunk) || chunk < 1 || chunk > DEFAULT_CHUNK_SIZE || Math.ceil(size / chunk) > 65535) {
      throw Object.assign(new Error('固件升级参数无效。'), { statusCode: 400 })
    }
    if (!this.ctx.config.claimBoundOta || !this.ctx.poller.useBoundOtaChannel) throw Object.assign(new Error('后台未提供固定通道升级能力。'), { statusCode: 503 })
    if (this.busy.has(deviceId) && !this.ctx.config.getBoundOta(request_id)) throw Object.assign(new Error('该设备正在升级。'), { statusCode: 409 })
    const { content, rec } = this.readFirmware(firmwareId)
    if (content.length !== size || rec.size !== size || (rec.crc32 >>> 0) !== checksum || crc32(content) !== checksum) {
      throw Object.assign(new Error('固件大小或 CRC32 已变化，请重新选择。'), { statusCode: 409 })
    }
    const { claimed, receipt } = this.ctx.config.claimBoundOta(request_id, deviceId, request.expected_device, firmwareId, size, checksum, chunk)
    const result = { task_id: receipt.plan.id, device_id: deviceId }
    if (!claimed) return result
    const task: UpgradeTask = { task_id: result.task_id, deviceId, state: 'starting', currentBlock: 0, totalBlocks: 0, percent: 0 }
    this.tasks.set(deviceId, task)
    const run = this.runUpgrade(receipt.plan, content, task).finally(() => {
      this.busy.delete(deviceId)
      this.aborting.delete(deviceId)
    })
    this.busy.set(deviceId, run)
    return result
  }

  getStatus(deviceId: number, taskId?: string): UpgradeTask | { state: 'idle' } {
    const current = this.tasks.get(deviceId)
    const receipt = taskId ? this.ctx.config.getBoundOta?.(taskId) : this.ctx.config.getBoundOtaStatus?.(deviceId)
    if (taskId && receipt?.plan.device.id !== deviceId) return { state: 'idle' }
    if (current && (!receipt || current.task_id === receipt.plan.id)) return current
    if (!receipt) return { state: 'idle' }
    const foreign = receipt.plan.device.id !== deviceId
    const state = receipt.state === 'sending' ? 'unknown' : receipt.state === 'not-sent' ? 'failed' : receipt.state
    return { task_id: receipt.plan.id, deviceId, state, currentBlock: 0, totalBlocks: 0, percent: state === 'done' ? 100 : 0,
      error: foreign ? '同一通道存在升级任务，请查看设备 ' + receipt.plan.device.name + ' 的升级状态。'
        : receipt.message || (state === 'unknown' ? '存在未确认结果的升级，请核实设备及原升级记录。' : undefined) }
  }

  abort(deviceId: number): { ok: boolean } {
    const task = this.tasks.get(deviceId)
    if (task && (task.state === 'starting' || task.state === 'transferring')) this.aborting.add(deviceId)
    return { ok: true }
  }

  /** 实际升级：START → DATA（支持断点续传）→ END。 */
  private async runUpgrade(plan: BoundOtaPlan, content: Buffer, task: UpgradeTask): Promise<void> {
    let accepted = false
    let state: Exclude<BoundOtaState, 'sending'> = 'not-sent'
    let message = ''
    try {
      await this.ctx.poller.useBoundOtaChannel(plan, async (valid: () => boolean) => {
        const transport = plan.device.transport === 'rtu' ? 'rtu' : 'tcp'
        const slaveId = plan.device.slaveId
        const wire = this.openWire(plan.device, Math.max(100, Math.min(60000, plan.device.timeoutMs || 3000)))
        const send = (frame: Buffer) => this.ctx.config.sendBoundOta(plan, () => {
          if (!valid() || !wire.ready() || this.aborting.has(plan.device.id)) throw new Error('升级已中止或通道已失效。')
          accepted = true
          wire.write(frame)
        })
        try {
          await wire.open()
          await this.transfer(content, plan.chunkSize, plan.crc32, task, async (pdu, cmd, txId, timeoutMs) => {
            const frame = transport === 'rtu' ? wrapRtu(pdu, slaveId) : wrapTcp(pdu, slaveId, txId)
            const reply = await rawExchange(wire, () => send(frame), expectLen(transport, cmd), timeoutMs)
            if (transport === 'rtu' ? reply[0] !== slaveId : reply[6] !== slaveId || reply.readUInt16BE(0) !== txId || reply.readUInt16BE(2) !== 0 || reply.readUInt16BE(4) !== reply.length - 6) throw new Error('固件升级回执的从站或事务不匹配。')
            const response = parseResponsePdu(transport === 'rtu' ? unwrapRtu(reply) : unwrapTcp(reply))
            if (response.cmd !== cmd) throw new Error('固件升级回执的命令不匹配。')
            return response
          })
        } finally { await wire.close() }
      })
      state = 'done'
    } catch (error) {
      state = accepted ? 'unknown' : 'not-sent'
      message = (error instanceof Error ? error.message : String(error)) + (accepted ? ' 已发送部分升级指令，结果待核实。' : ' 尚未发送升级指令。')
    }
    try {
      this.ctx.config.finishBoundOta(plan, state, message)
    } catch (error) {
      state = 'unknown'
      message = '升级结果无法保存，请核实设备。' + String(error)
    }
    task.state = state === 'not-sent' ? (this.aborting.has(plan.device.id) ? 'aborted' : 'failed') : state
    if (state === 'done') task.percent = 100
    else task.error = message
  }
  private async transfer(content: Buffer, chunkSize: number, checksum: number, task: UpgradeTask,
    exchangePdu: (pdu: Buffer, cmd: number, txId: number, timeoutMs: number) => Promise<ReturnType<typeof parseResponsePdu>>) {
    const totalBlocks = Math.ceil(content.length / chunkSize)
    task.totalBlocks = totalBlocks
    let txId = 1
    const exchange = (pdu: Buffer, cmd: number, timeoutMs = DEFAULT_EXCHANGE_TIMEOUT) => exchangePdu(pdu, cmd, txId++ & 0xffff, timeoutMs)
    const start = await exchange(buildStartPdu(content.length, checksum), CMD_START)
    if (start.status !== ST_OK) throw new Error('START failed status=' + start.status)

    task.state = 'transferring'
    let block = 0
    let retriedBlock = -1
    while (block < totalBlocks) {
      const off = block * chunkSize
      const data = content.subarray(off, off + chunkSize)
      const response = await exchange(buildDataPdu(block, data), CMD_DATA)
      if (response.status === ST_OK) {
        block++
      } else if (response.status === ST_BAD_BLOCK) {
        const status = await exchange(buildStatusPdu(), CMD_STATUS)
        if (status.status !== ST_OK || status.nextBlock === undefined || status.nextBlock < block || status.nextBlock > block + 1) throw new Error('设备返回的固件续传位置无效。')
        if (status.nextBlock === block && retriedBlock === block) throw new Error('设备重复拒绝同一个固件数据块。')
        retriedBlock = block
        block = status.nextBlock
      } else {
        throw new Error('DATA block ' + block + ' failed status=' + response.status)
      }
      task.currentBlock = block
      task.percent = Math.floor((block / totalBlocks) * 100)
    }

    task.state = 'verifying'
    const end = await exchange(buildEndPdu(totalBlocks), CMD_END, DEFAULT_END_TIMEOUT)
    if (end.status !== ST_OK) throw new Error('END failed status=' + end.status)
  }
}

/** 原始字节收发：发 frame，读恰好 expectLen 字节（带超时）。 */
function rawExchange(wire: BoundWire, send: () => void, expectLen: number, timeoutMs: number): Promise<Buffer> {
  return new Promise((resolve, reject) => {
    let buf = Buffer.alloc(0)
    let done = false
    const finish = (fn: () => void) => {
      if (done) return
      done = true
      clearTimeout(timer)
      wire.events.off('data', onData)
      wire.events.off('error', onError)
      wire.events.off('close', onClose)
      fn()
    }
    const timer = setTimeout(() => finish(() => reject(new Error('OTA response timeout'))), timeoutMs)
    const onData = (chunk: Buffer) => {
      if (done) return
      buf = Buffer.concat([buf, chunk])
      if (buf.length > expectLen) finish(() => reject(new Error('固件升级回执长度不匹配。')))
      if (buf.length === expectLen) finish(() => resolve(buf))
    }
    const onError = (error: Error) => finish(() => reject(error))
    const onClose = () => onError(new Error('升级通道已关闭。'))
    wire.events.on('data', onData)
    wire.events.once('error', onError)
    wire.events.once('close', onClose)
    try { send() } catch (error) { finish(() => reject(error)) }
  })
}
