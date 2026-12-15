import type { Context } from 'cordis'
import { closeResourceDependents, registerResourceCleanup, throwCleanupErrors } from '../../core/src/resource-close.ts'
import z from 'schemastery'
import { areaForFunction, planReadChunks, type ModbusArea, type ModbusFunctionCode } from '@probebench/core'
import { randomUUID } from 'node:crypto'
import { captureAcquisitionOrigin } from '../../core/src/acquisition-origin.ts'
import { diagnosticsCleanupTarget } from '../../core/src/diagnostics-cleanup.ts'
import { DiagnosticsCleanup } from './diagnostics-cleanup.ts'
import type { BoundOtaPlan, GuardedWritePlan } from '../../core/src/guarded-register-write.ts'
import type { BoundWriteOutcome } from '../../modbus/src/bound-write.ts'
import { effectiveFrameGapMs, extractModbusTiming, isRetryableModbusReadError, readChunkCount, sortGroupsForPolling } from '../../core/src/modbus-schedule.ts'
import { PollingMetrics, type ReadMeasurements } from './polling-metrics.ts'

export const name = 'poller'
export const inject = ['config', 'modbus', 'store']

export interface RegisterGroup { id: number; functionCode: number; startAddress: number; quantity: number; slaveId?: number }
export interface Device { id: number; host: string; port: number; groups: RegisterGroup[] }
type ReadWord = { address: number; rawValue: number; timestamp: string; batchId: string; slaveId: number }
class StaleAcquisition extends Error { constructor() { super('采集来源或生命周期已变化，本次结果已丢弃。') } }
const assertCurrent = (valid: () => boolean) => { if (!valid()) throw new StaleAcquisition() }

export interface Config { pollIntervalMs: number; connectRetryMs: number; watchdogTimeoutMs: number; autoResetFailThreshold: number; autoResetCooldownMs: number }
export const Config: z<Config> = z.object({
  pollIntervalMs: z.number().default(1000),
  connectRetryMs: z.number().default(5000),
  watchdogTimeoutMs: z.number().default(30000),
  // 连续读失败达阈值即强制重建该通道驱动（重开串口/新建 ModbusRTUClient），
  // 用于设备侧 TX/RX 断线重接后 jsmodbus 失步无法自愈的场景（0 = 关闭自动重建）。
  autoResetFailThreshold: z.number().default(3),
  autoResetCooldownMs: z.number().default(5000),
})

/**
 * 轮询引擎：
 * - 整轮模式按分组到期时间调度，逐组步进模式按设备周期轮转。
 * - 内存缓存设备/分组配置 + 到期队列调度，避免每 tick 查 SQLite，支持 <10ms 采样。
 * - 写操作走独立通道：写期间暂停该通道（设备/串口）的读取，避免半双工总线冲突。
 */
class PollingEngine {
  private boundWrites = new Map<string, Promise<unknown>>()
  private boundEpoch = new Map<string, symbol>()
  private boundChannel(obj: any): string { return obj.transport === 'rtu' ? 'rtu:' + String(obj.serialPath).toLowerCase().replace(/^\\\\\.\\/, '') : `tcp:${String(obj.ip).toLowerCase()}:${obj.port}` }
  canWriteBoundRegisters() { return !this.closing && typeof this.ctx.modbus.executeBoundWrite === 'function' }
  writeBoundRegisters(plan: GuardedWritePlan, accept: (send: () => void) => void): Promise<BoundWriteOutcome> {
    if (!this.canWriteBoundRegisters()) return Promise.resolve({ state: 'not-sent', message: '写入通道不可用，未发送。' })
    let accepted = false
    return this.useBoundChannel<BoundWriteOutcome>(plan.channel, plan.source.device, plan.timeoutMs, valid =>
      this.ctx.modbus.executeBoundWrite(plan, (send: () => void) => accept(() => { accepted = true; send() }), valid)
    ).then(outcome => {
      if (outcome.state === 'acknowledged') {
        this.schedulePriorityReadback(plan.source.device.id, [plan.source.group.id])
      }
      return outcome
    }).catch(error => ({ state: accepted ? 'unknown' : 'not-sent', message: (accepted ? '通道异常，无法确认写入结果：' : '发送前通道处理失败，本次未发送：') + String(error) }))
  }
  useBoundOtaChannel(plan: BoundOtaPlan, exchange: (valid: () => boolean) => Promise<void>) {
    return this.useBoundChannel(plan.channel, plan.device, Math.max(100, Math.min(60000, plan.device.timeoutMs || 3000)), exchange)
  }
  private useBoundChannel<T>(channel: string, device: GuardedWritePlan['source']['device'], timeoutMs: number, action: (valid: () => boolean) => Promise<T>): Promise<T> {
    if (this.closing || this.boundWrites.has(channel)) return Promise.reject(new Error('通道不可用或正在执行其他操作。'))
    const lifecycle = this.lifecycle, epoch = Symbol(); this.boundEpoch.set(channel, epoch)
    const valid = () => !this.closing && lifecycle === this.lifecycle && this.boundEpoch.get(channel) === epoch
    const objects = this.ctx.config.listObjects().filter((o: any) => this.boundChannel(o) === channel)
    const keys = [...new Set<string>(objects.map((o: any) => this.driverKey(o)))]
    if (keys.some(key => this.writeLocks.has(key))) return Promise.reject(new Error('通道已有写入。'))
    for (const key of keys) this.writeLocks.add(key)
    const run = async (): Promise<T> => {
      try {
        const deadline = Date.now() + timeoutMs
        while (keys.some(key => (this.inflight.get(key) ?? 0) > 0)) {
          if (!valid() || Date.now() > deadline) throw new Error('等待在途读取结束超时或来源失效。')
          await new Promise(resolve => setTimeout(resolve, 2))
        }
        if (!valid()) throw new Error('通道生命周期已变化。')
        const execute = async () => {
          if (!valid()) throw new Error('等待串口期间来源已失效。')
          // Release polling connections first, including single-client TCP devices and endpoint aliases.
          for (const key of keys) {
            const driver = this.drivers.get(key)
            this.drivers.delete(key); this.driverSlots.delete(key)
            if (driver) await driver.disconnect()
          }
          if (device.transport === 'rtu') {
            // At least 3.5 characters of silence; timeout of a previous read is already awaited above.
            await new Promise(resolve => setTimeout(resolve, Math.max(4, Math.ceil(38500 / device.baudRate))))
          }
          if (!valid()) throw new Error('通道在发送前已失效。')
          try {
            return await action(valid)
          } finally {
            if (device.transport === 'rtu' && device.serialPath) this.rtuLastBusEndAt.set(device.serialPath, Date.now())
          }
        }
        return device.transport === 'rtu' ? await this.enqueueRtu(device.serialPath!, execute) : await execute()
      } finally { for (const key of keys) this.writeLocks.delete(key); this.boundWrites.delete(channel); if (this.running) this.schedule() }
    }
    // Begin after publishing ownership; even a synchronous failure cannot delete a newer operation.
    const task = Promise.resolve().then(run); this.boundWrites.set(channel, task)
    return task
  }
  private readonly diagnosticsCleanup = new DiagnosticsCleanup(id => {
    const object = this.ctx.config.getObject(id), scope = this.ctx.config.getRecordingIntervalScope?.()
    if (!object || typeof scope !== 'symbol') return null
    const driver = this.drivers.get(this.driverKey(object))
    if (!driver || typeof driver.getDiagnostics !== 'function' || typeof driver.clearDiagnostics !== 'function') return null
    if (this.driverBindings.get(driver) !== this.connectionSignature(object)) return null
    let target
    try { target = diagnosticsCleanupTarget(object) } catch { return null }
    return { target, identity: this.connectionSignature(object), configurationScope: scope, driver }
  })
  previewDiagnosticsCleanup(id: number) { return this.diagnosticsCleanup.preview(id) }
  clearReviewedDiagnostics(id: number, token: string) { return this.diagnosticsCleanup.confirm(id, token) }
  private drivers = new Map<string, any>()
  private rtuLocks = new Map<string, Promise<void>>()
  private paused = new Set<number>()
  private timer: NodeJS.Timeout | undefined
  private watchdogTimer: NodeJS.Timeout | undefined
  private running = false
  private closing = false
  private groupErrors = new Map<number, string>()
  private connectCooldown = new Map<string, number>() // driverKey -> 最近一次连接失败时间戳（冷却期内不重连）
  private lastOutcomeAt = new Map<number, number>() // objectId -> 最近一次有结果/错误的时间戳（看门狗用）
  private deviceConnected = new Map<number, boolean>() // objectId -> 最近一次连接状态（变更时发 device/status）
  private readFailCount = new Map<string, number>() // driverKey -> 连续读失败次数（累计用于自动重建）
  private lastAutoResetAt = new Map<string, number>() // driverKey -> 最近一次自动重建时间戳（冷却期内不重复重建）

  // 内存缓存 + 到期队列 + 分组优先级/独立周期调度
  private devices: any[] = []
  private groupsByDevice = new Map<number, any[]>()
  private cursor = new Map<number, number>() // deviceId -> 步进模式游标
  private nextAt = new Map<number, number>() // deviceId -> 下次允许发帧的最早时间（epoch ms）
  private groupNextAt = new Map<number, number>() // groupId -> 分组下次到期时间（epoch ms）
  private readonly groupCompletedAt = new Map<number, number>()
  private readonly metrics = new Map<number, PollingMetrics>()
  private priorityReadback = new Set<number>() // groupId -> 写成功后优先立即回读
  private rtuLastBusEndAt = new Map<string, number>() // serialPath -> 最近一帧结束时间戳（用于强制 T3.5 静默）
  private writeLocks = new Set<string>() // driverKey 正在写（写时停读）
  private inflight = new Map<string, number>() // driverKey -> 在途读计数
  private lifecycle = Symbol()
  private driverSlots = new Map<string, symbol>()
  private driverBindings = new WeakMap<object, string>()
  private pollJobs = new Map<number, symbol>()

  constructor(private readonly ctx: any, private readonly config: Config) {
    // 配置变更时刷新内存缓存（避免每 tick 查 SQLite）
    this.ctx.on('config/changed', () => this.refreshSchedule())
  }

  /** 一次性轮询（测试/手动）：忽略扫描间隔，读所有组。 */
  async pollOnce(device: Device): Promise<void> {
    if (this.closing) throw new Error('Poller is closing or closed')
    const existing = this.ctx.config.getObject(device.id)
    if (existing && this.boundWrites.has(this.boundChannel(existing))) throw new Error('该通道正在执行确认写入')
    const lifecycle = this.lifecycle, scope = this.ctx.config.getRecordingIntervalScope()
    const row = this.ctx.config.getObject(device.id)
    const readOrigin = row ? this.ctx.config.captureRecordingSource(device.id) : undefined
    const snapshot = row && { ...row, mode: 'master', transport: 'tcp', ip: device.host, port: device.port }
    const valid = () => {
      try { return lifecycle === this.lifecycle && (readOrigin ? this.ctx.config.recordingSourceMatches(readOrigin, snapshot) : scope === this.ctx.config.getRecordingIntervalScope() && !this.ctx.config.getObject(device.id)) } catch { return false }
    }
    assertCurrent(valid)
    const driver = this.ctx.modbus.createDriver()
    try {
      await driver.connect({ ip: device.host, port: device.port }); assertCurrent(valid)
      const points: Array<Record<string, unknown>> = []
      for (const g of device.groups) {
        const gapMs = (device as any).pollIntervalMs ?? 0
        const values = await this.readGroup(driver, g, gapMs, (device as any).timeoutMs, valid)
        const area = areaForFunction(g.functionCode as ModbusFunctionCode)
        for (const word of values) points.push({ objectId: device.id, area, ...word, quality: 'good' })
      }
      assertCurrent(valid)
      this.ctx.emit('poller/result', { objectId: device.id, points, readOrigin: captureAcquisitionOrigin(device.id, valid) })
      assertCurrent(valid)
      this.ctx.store.write(points)
      await this.ctx.store.flush()
    } finally { await driver.disconnect() }
  }

  startAll(): void {
    if (this.closing) throw new Error('Poller is closing or closed')
    if (this.running) return // 幂等
    this.running = true
    this.refreshSchedule()
    // 看门狗独立定时器：即使某设备读卡死（到期队列停摆），也能按固定节奏兜底
    const cadence = Math.max(100, Math.min(1000, this.config.watchdogTimeoutMs / 2))
    this.watchdogTimer = setInterval(() => {
      if (!this.running) return
      this.runWatchdog()
      this.releaseUnusedRtuDrivers()
    }, cadence)
    this.ctx.logger('poller').info('started polling loop (cycle/step deadline queue)')
  }

  /** Stop scheduling and invalidate late frames while accepted users may still need the channel. */
  quiesce(): void {
    this.running = false
    this.lifecycle = Symbol(); this.driverSlots.clear()
    this.nextAt.clear(); this.groupNextAt.clear(); this.priorityReadback.clear(); this.pollJobs.clear()
    this.metrics.clear()
    this.groupCompletedAt.clear()
    this.lastOutcomeAt.clear()
    if (this.timer) { clearTimeout(this.timer); this.timer = undefined }
    if (this.watchdogTimer) { clearInterval(this.watchdogTimer); this.watchdogTimer = undefined }
  }
  beginShutdown(): void { this.closing = true; this.quiesce() }
  async stopAll(): Promise<void> {
    this.quiesce()
    await Promise.allSettled(this.boundWrites.values())
    const drivers = [...this.drivers.values()]
    this.drivers.clear()
    const results = await Promise.allSettled(drivers.map(d => Promise.resolve().then(() => d.disconnect())))
    throwCleanupErrors(results.flatMap(result => result.status === 'rejected' ? [result.reason] : []), 'Driver shutdown failed')
  }

  isRunning(): boolean { return this.running }

  getScheduleStats(objectId: number) {
    return this.metrics.get(objectId)?.snapshot() ?? { groups: {}, readLoadPercent: null }
  }

  private groupInterval(device: any, group: any): number {
    return Math.max(1, group.intervalMs ?? device.pollIntervalMs ?? this.config.pollIntervalMs)
  }

  private deviceGap(device: any): number {
    const gap = effectiveFrameGapMs(device.transport, device.baudRate, device.frameGapMs)
    return device.pollMode === 'step' ? Math.max(gap, device.pollIntervalMs ?? this.config.pollIntervalMs, 1) : gap
  }

  /** 从配置重载设备/分组到内存缓存（配置变更时调用）。 */
  private refreshSchedule(): void {
    const objs = this.ctx.config.listObjects().filter((o: any) => o.mode !== 'slave')
    for (const groupId of [...this.groupErrors.keys()]) {
      const group = this.ctx.config.getGroup(groupId)
      if (!group) this.groupErrors.delete(groupId)
      else if (this.ctx.config.getObject(group.objectId)?.mode === 'slave') {
        this.groupErrors.delete(groupId)
        this.ctx.emit('poller/group-ok', { objectId: group.objectId, groupId })
      }
    }
    const previousDevices = new Map(this.devices.map(d => [d.id, d]))
    for (const before of this.devices) if (!objs.some((o: any) => o.id === before.id)) this.markDisconnected(before.id)
    this.devices = objs
    const next = new Map<number, any[]>()
    const activeGroupIds = new Set<number>()
    for (const o of objs) {
      const sorted = sortGroupsForPolling(this.ctx.config.listGroups(o.id).filter((g: any) => g.isActive))
      next.set(o.id, sorted)
      for (const g of sorted) activeGroupIds.add(g.id)
    }
    this.groupsByDevice = next
    const now = Date.now()
    for (const id of [...this.nextAt.keys()]) if (!next.has(id)) this.nextAt.delete(id)
    for (const id of [...this.cursor.keys()]) if (!next.has(id)) this.cursor.delete(id)
    for (const id of this.metrics.keys()) if (!next.has(id)) this.metrics.delete(id)
    for (const gid of [...this.groupNextAt.keys()]) if (!activeGroupIds.has(gid)) this.groupNextAt.delete(gid)
    for (const gid of this.groupCompletedAt.keys()) if (!activeGroupIds.has(gid)) this.groupCompletedAt.delete(gid)
    for (const gid of [...this.priorityReadback]) if (!activeGroupIds.has(gid)) this.priorityReadback.delete(gid)
    for (const o of objs) {
      const before = previousDevices.get(o.id)
      const restart = !before || before.isActive !== o.isActive || this.connectionSignature(before) !== this.connectionSignature(o)
      const groups = next.get(o.id)!
      for (const g of groups) {
        if (restart || before.pollMode !== o.pollMode) this.groupCompletedAt.delete(g.id)
        const completed = this.groupCompletedAt.get(g.id)
        // Preserve the previous completion time, even if the old deadline already passed.
        this.groupNextAt.set(g.id, completed == null ? now : completed + this.groupInterval(o, g))
      }
      const gate = this.nextAt.get(o.id)
      if (gate !== Infinity) {
        if (restart || gate == null) this.nextAt.set(o.id, now)
        else if (gate > now) this.nextAt.set(o.id, gate - this.deviceGap(before) + this.deviceGap(o))
      }
      const planKey = JSON.stringify([this.connectionSignature(o), extractModbusTiming(o), groups.map(g =>
        [g.id, g.slaveId, g.functionCode, g.startAddress, g.quantity, g.priority, g.intervalMs])])
      if (o.isActive !== 1 || !groups.length) this.metrics.delete(o.id)
      else if (this.metrics.get(o.id)?.planKey !== planKey) {
        this.metrics.set(o.id, new PollingMetrics(planKey))
        this.lastOutcomeAt.delete(o.id)
      }
      if (this.cursor.get(o.id) == null) this.cursor.set(o.id, 0)
      if (o.isActive !== 1) this.markDisconnected(o.id) // 停用：标记断开 + 释放 TCP 连接
    }
    this.releaseUnusedRtuDrivers() // 停用/删除后立即释放不再使用的串口
    if (this.running) this.schedule()
  }

  /** 写成功后把目标分组推入最高优先回读队列，立即刷新界面读数。 */
  private schedulePriorityReadback(objectId: number, groupIds: number[]): void {
    const fresh = this.ctx.config.getObject?.(objectId)
    if (!fresh || fresh.mode === 'slave' || fresh.isActive !== 1) return
    if (fresh.readbackAfterWrite === 0 || fresh.readbackAfterWrite === false) return
    let queued = false
    for (const gid of groupIds) {
      if (!Number.isInteger(gid) || gid < 1) continue
      this.priorityReadback.add(gid)
      this.groupNextAt.set(gid, 0)
      queued = true
    }
    if (queued) {
      if (this.nextAt.get(objectId) !== Infinity) this.nextAt.set(objectId, 0)
      if (this.running) this.schedule()
    }
  }

  private deviceNextDueAt(d: any, gs: any[], now: number): number {
    const failedAt = this.connectCooldown.get(this.driverKey(d))
    const retryAt = failedAt == null ? 0 : failedAt + (d.connectRetryMs ?? this.config.connectRetryMs)
    const deviceGate = Math.max(this.nextAt.get(d.id) ?? now, retryAt)
    if (deviceGate === Infinity) return Infinity
    if (gs.some(g => this.priorityReadback.has(g.id))) return Math.max(deviceGate, 0)
    const mode = d.pollMode === 'step' ? 'step' : 'cycle'
    if (mode === 'step') return deviceGate
    let earliestGroup = Infinity
    for (const g of gs) {
      const gat = this.groupNextAt.get(g.id) ?? now
      if (gat < earliestGroup) earliestGroup = gat
    }
    return Math.max(deviceGate, earliestGroup)
  }

  private pickNextGroup(d: any, gs: any[], now: number): any {
    // 1) 写后优先回读永远最高优先（按分组优先级/顺序排列）
    for (const g of gs) {
      if (this.priorityReadback.has(g.id)) {
        this.priorityReadback.delete(g.id)
        return g
      }
    }
    const mode = d.pollMode === 'step' ? 'step' : 'cycle'
    if (mode === 'cycle') {
      // Process the oldest deadline first. Equal deadlines keep priority and list order.
      // A short interval can never displace another group that was already due.
      let chosen: any = null
      let earliest = Infinity
      for (const g of gs) {
        const dueAt = this.groupNextAt.get(g.id) ?? 0
        if (dueAt <= now && dueAt < earliest) {
          chosen = g
          earliest = dueAt
        }
      }
      if (chosen) return chosen
    }
    const idx = this.cursor.get(d.id) ?? 0
    this.cursor.set(d.id, (idx + 1) % gs.length)
    return gs[idx % gs.length]
  }

  /** 到期队列：只在最早到期的设备需要读时唤醒。 */
  private schedule(): void {
    if (!this.running) return
    if (this.timer) { clearTimeout(this.timer); this.timer = undefined }
    const now = Date.now()
    let next = Infinity
    for (const d of this.devices) {
      if (d.isActive !== 1 || this.paused.has(d.id)) continue
      if (this.writeLocks.has(this.driverKey(d)) || this.boundWrites.has(this.boundChannel(d))) continue
      const gs = this.groupsByDevice.get(d.id)
      if (!gs || gs.length === 0) continue
      const at = this.deviceNextDueAt(d, gs, now)
      if (at < next) next = at
    }
    const delay = next === Infinity ? 1000 : Math.max(0, next - now)
    this.timer = setTimeout(() => { this.timer = undefined; this.tick() }, delay)
  }

  /** 到期后：挑最早到期且未在途/未锁/未冷却的设备，读它的下一个分组。 */
  private tick(): void {
    if (!this.running) return
    const now = Date.now()
    let due: any = null
    let dueAt = Infinity
    for (const d of this.devices) {
      if (d.isActive !== 1 || this.paused.has(d.id)) continue
      if (this.writeLocks.has(this.driverKey(d)) || this.boundWrites.has(this.boundChannel(d))) continue
      const gs = this.groupsByDevice.get(d.id)
      if (!gs || gs.length === 0) continue
      const at = this.deviceNextDueAt(d, gs, now)
      if (at <= now && at < dueAt) { due = d; dueAt = at }
    }
    if (due) void this.pollNextGroup(due).catch((e) => this.logPollError(due, e))
    for (const d of this.devices) this.updateDeviceStatus(d)
    this.schedule()
  }

  /** 读该设备的下一个分组（支持整轮周期/独立分组频率/写后优先回读/RTU T3.5 保护），完成后重排到期队列。 */
  private async pollNextGroup(d: any): Promise<void> {
    const gs = this.groupsByDevice.get(d.id)
    if (!gs || gs.length === 0) return
    const g = this.pickNextGroup(d, gs, Date.now())
    const lifecycle = this.lifecycle
    const deferInvalid = () => {
      if (lifecycle === this.lifecycle && this.nextAt.get(d.id) !== Infinity) this.nextAt.set(d.id, Date.now() + Math.max(1, d.pollIntervalMs ?? this.config.pollIntervalMs))
    }
    let readOrigin: any
    try { readOrigin = this.ctx.config.captureRecordingSource(d.id) } catch { deferInvalid(); return }
    const sourceCurrent = () => {
      try { return lifecycle === this.lifecycle && this.ctx.config.recordingSourceMatches(readOrigin, d) && this.ctx.config.getObject(d.id)?.isActive === 1 && d.mode !== 'slave' } catch { return false }
    }
    if (!sourceCurrent()) { deferInvalid(); return }
    const job = Symbol(); this.pollJobs.set(d.id, job)
    this.nextAt.set(d.id, Infinity) // 在途标记：Infinity 会被 schedule() 自然跳过
    const key = this.driverKey(d)
    this.inflight.set(key, (this.inflight.get(key) ?? 0) + 1)

    const timing = extractModbusTiming(d)
    const minFrameGap = effectiveFrameGapMs(d.transport, d.baudRate, timing.frameGapMs)
    const chunkGapMs = this.deviceGap(d)
    const metrics = this.metrics.get(d.id)
    const measurements: ReadMeasurements = { retries: 0, responses: 0, responseMs: 0, busyMs: 0 }

    const run = async () => {
      if (!sourceCurrent()) return
      if (d.transport === 'rtu' && d.serialPath) {
        const lastEnd = this.rtuLastBusEndAt.get(d.serialPath)
        if (lastEnd != null) {
          const waitMs = lastEnd + minFrameGap - Date.now()
          if (waitMs > 0) await new Promise(resolve => setTimeout(resolve, waitMs))
        }
        if (!sourceCurrent()) return
      }
      const startedAt = performance.now()
      let driver: any
      try {
        driver = await this.getDriver(d, sourceCurrent)
        assertCurrent(sourceCurrent)
        this.connectCooldown.delete(key)
      } catch (e) {
        if (e instanceof StaleAcquisition || !sourceCurrent()) return
        this.connectCooldown.set(key, Date.now())
        metrics?.record(g.id, startedAt, false, measurements)
        this.setGroupError(d.id, g.id, this.errMsg(e))
        return
      }
      let readSucceeded = false
      try {
        const current = () => sourceCurrent() && this.drivers.get(key) === driver
        const values = await this.readGroup(driver, g, chunkGapMs, d.timeoutMs, current, {
          retries: timing.readRetries,
          retryDelayMs: Math.max(minFrameGap, timing.retryDelayMs),
          measurements,
        })
        assertCurrent(current)
        readSucceeded = true
        metrics?.record(g.id, startedAt, true, measurements)
        const area = areaForFunction(g.functionCode as ModbusFunctionCode)
        this.clearGroupError(d.id, g.id)
        this.readFailCount.delete(key) // 一次成功说明串口链路当前可用，清零该串口的连续失败
        const points: Array<Record<string, unknown>> = []
        for (const word of values) points.push({ objectId: d.id, area, ...word, quality: 'good' })
        if (points.length > 0) {
          assertCurrent(current)
          this.ctx.emit('poller/result', { objectId: d.id, points, readOrigin: captureAcquisitionOrigin(d.id, current) })
          assertCurrent(current)
          this.ctx.store.write(points)
          this.lastOutcomeAt.set(d.id, Date.now())
        }
      } catch (e) {
        if (e instanceof StaleAcquisition || !sourceCurrent() || this.drivers.get(key) !== driver) return
        if (!readSucceeded) metrics?.record(g.id, startedAt, false, measurements)
        this.setGroupError(d.id, g.id, this.errMsg(e))
        this.autoResetOnRepeatedFailures(key, d)
      } finally {
        if (d.transport === 'rtu' && d.serialPath) {
          this.rtuLastBusEndAt.set(d.serialPath, Date.now())
        }
      }
    }

    try {
      if (d.transport === 'rtu' && d.serialPath) await this.enqueueRtu(d.serialPath, run)
      else await run()
    } finally {
      this.inflight.set(key, (this.inflight.get(key) ?? 1) - 1)
      if ((this.inflight.get(key) ?? 0) <= 0) this.inflight.delete(key)
      if (lifecycle === this.lifecycle && this.pollJobs.get(d.id) === job) {
        this.pollJobs.delete(d.id)
        const fresh = this.ctx.config.getObject(d.id)
        if (fresh && fresh.mode !== 'slave') {
          const nowDone = Date.now()
          const freshGroup = this.groupsByDevice.get(d.id)?.find(group => group.id === g.id)
          if (freshGroup) {
            this.groupCompletedAt.set(g.id, nowDone)
            this.groupNextAt.set(g.id, nowDone + this.groupInterval(fresh, freshGroup))
          }
          this.nextAt.set(d.id, nowDone + this.deviceGap(fresh))
        }
        if (this.running) this.schedule()
      }
    }
  }

  /** 某设备当前是否有已建立（未断开）的 Modbus 连接。 */
  isDeviceConnected(objectId: number): boolean {
    if (this.ctx.config.getObject(objectId)?.mode === 'slave') return !!(this.ctx.get ? this.ctx.get('deviceSlaves', false) : this.ctx.deviceSlaves)?.connected(objectId)
    const obj = this.ctx.config.getObject(objectId)
    if (!obj) return false
    const d = this.drivers.get(this.driverKey(obj))
    if (!d || this.driverBindings.get(d) !== this.connectionSignature(obj)) return false
    const connected = d.isConnected(), current = this.ctx.config.getObject(objectId)
    return !!connected && !!current && this.drivers.get(this.driverKey(current)) === d && this.driverBindings.get(d) === this.connectionSignature(current)
  }

  listConnectionStates(): Array<{ objectId: number; connected: boolean }> {
    return this.ctx.config.listObjects()
      .map((o: any) => ({ objectId: o.id, connected: o.isActive === 1 && this.isDeviceConnected(o.id) }))
  }

  listGroupErrors(): Array<{ objectId: number; groupId: number; error: string }> {
    const out: Array<{ objectId: number; groupId: number; error: string }> = []
    for (const [groupId, error] of this.groupErrors) {
      const g = this.ctx.config.getGroup(groupId)
      if (g && this.ctx.config.getObject(g.objectId)?.mode !== 'slave') out.push({ objectId: g.objectId, groupId, error })
    }
    const slaveDevices = this.ctx.get ? this.ctx.get('deviceSlaves', false) : this.ctx.deviceSlaves
    return [...out, ...(slaveDevices?.listGroupErrors() ?? [])]
  }

  /** 连接状态变化时发 device/status（仅在状态翻转时发，避免刷屏）。 */
  private updateDeviceStatus(d: any): void {
    const driver = this.drivers.get(this.driverKey(d))
    const connected = d.isActive === 1 && !!driver && this.driverBindings.get(driver) === this.connectionSignature(d) && driver.isConnected()
    const prev = this.deviceConnected.get(d.id)
    if (prev === connected) return
    this.deviceConnected.set(d.id, connected)
    this.ctx.emit('device/status', { objectId: d.id, connected })
  }

  getDeviceDiagnostics(objectId: number): Record<string, unknown> {
    const obj = this.ctx.config.getObject(objectId)
    if (!obj) throw new Error('object ' + objectId + ' not found')
    const driver = this.drivers.get(this.driverKey(obj))
    if (driver) assertCurrent(() => this.driverBindings.get(driver) === this.connectionSignature(obj))
    const connected = !!driver && driver.isConnected(), metrics = driver?.getDiagnostics?.() ?? null
    const current = this.ctx.config.getObject(objectId)
    assertCurrent(() => !!current && this.connectionSignature(current) === this.connectionSignature(obj) && this.drivers.get(this.driverKey(current)) === driver && (!driver || this.driverBindings.get(driver) === this.connectionSignature(current)))
    return {
      objectId,
      connected,
      scope: obj.transport === 'rtu' ? 'channel' : 'device',
      channelKey: this.driverKey(obj),
      metrics,
    }
  }

  getDeviceFrames(objectId: number, limit = 200): any[] {
    const obj = this.ctx.config.getObject(objectId)
    if (!obj) throw new Error('object ' + objectId + ' not found')
    const driver = this.drivers.get(this.driverKey(obj))
    if (!driver?.getFrames) return []
    // The driver key can survive a same-ID endpoint/settings change until the next poll.
    assertCurrent(() => this.driverBindings.get(driver) === this.connectionSignature(obj))
    const safeLimit = Math.max(0, Math.min(2000, Math.trunc(limit)))
    const frames = driver.getFrames(obj.transport === 'rtu' ? 2000 : safeLimit)
    const current = this.ctx.config.getObject(objectId)
    assertCurrent(() => !!current && this.drivers.get(this.driverKey(current)) === driver && this.driverBindings.get(driver) === this.connectionSignature(current))
    if (obj.transport !== 'rtu') return frames
    const slaveIds = new Set(this.ctx.config.listGroups(objectId).map((g: any) => g.slaveId ?? obj.slaveId ?? 1))
    if (slaveIds.size === 0) slaveIds.add(obj.slaveId ?? 1)
    return frames.filter((frame: any) => slaveIds.has(frame.slaveId)).slice(-safeLimit)
  }

  clearDeviceDiagnostics(objectId: number): void {
    const obj = this.ctx.config.getObject(objectId)
    if (!obj) throw new Error('object ' + objectId + ' not found')
    this.drivers.get(this.driverKey(obj))?.clearDiagnostics?.()
  }

  pauseObject(objectId: number): void { this.paused.add(objectId) }
  resumeObject(objectId: number): void {
    this.paused.delete(objectId)
    this.lastOutcomeAt.delete(objectId)
  }
  isPaused(objectId: number): boolean { return this.paused.has(objectId) }

  async getRawSocket(objectId: number): Promise<any> {
    const obj = this.ctx.config.getObject(objectId)
    if (!obj) throw new Error('object ' + objectId + ' not found')
    if (this.boundWrites.has(this.boundChannel(obj))) throw new Error('该通道正在执行确认写入')
    const driver = await this.getDriver(obj)
    return await driver.getRawSocket(obj.slaveId ?? 1)
  }

  /** 写寄存器（FC06/FC16）。写期间暂停该通道读取，避免半双工总线冲突。 */
  async write(objectId: number, address: number, values: number[], method: 'single' | 'multiple' = 'multiple', slaveId = 1, area: ModbusArea = 'holding-register'): Promise<void> {
    const obj = this.ctx.config.getObject(objectId)
    if (!obj) throw new Error('object ' + objectId + ' not found')
    if (this.boundWrites.has(this.boundChannel(obj))) throw new Error('该通道正在执行确认写入')
    if (obj.mode === 'slave') {
      const service = (this.ctx.get ? this.ctx.get('deviceSlaves', false) : this.ctx.deviceSlaves)
      if (!service) throw new Error('从站服务未启用')
      await service.write(objectId, area, address, values)
      return
    }
    const key = this.driverKey(obj)
    this.writeLocks.add(key) // 写时停读（该设备/串口）
    try {
      await this.waitInflight(key) // 等当前在途的读完成
      const doWrite = async () => {
        const driver = await this.getDriver(obj)
        const timeoutMs = obj.timeoutMs
        if (area === 'coil') {
          const bits = values.map((v) => v !== 0)
          if (bits.length === 1) await driver.writeCoil(address, bits[0], slaveId, timeoutMs)
          else await driver.writeCoils(address, bits, slaveId, timeoutMs)
        } else if (method === 'single') {
          await driver.writeRegister(address, values[0] ?? 0, slaveId, timeoutMs)
        } else {
          await driver.writeRegisters(address, values, slaveId, timeoutMs)
        }
      }
      if (obj.transport === 'rtu' && obj.serialPath) {
        await this.enqueueRtu(obj.serialPath, async () => {
          try { await doWrite() }
          finally { this.rtuLastBusEndAt.set(obj.serialPath, Date.now()) }
        })
      } else await doWrite()
      const endAddr = address + Math.max(1, values.length) - 1
      const matchingGroups = (this.groupsByDevice.get(objectId) ?? [])
        .filter((g: any) => (g.slaveId ?? 1) === slaveId && areaForFunction(g.functionCode as ModbusFunctionCode) === area && g.startAddress <= endAddr && (g.startAddress + g.quantity - 1) >= address)
        .map((g: any) => g.id)
      if (matchingGroups.length) this.schedulePriorityReadback(objectId, matchingGroups)
    } finally {
      this.writeLocks.delete(key)
      if (this.running) this.schedule()
    }
  }

  /** 等待某通道的在途读清零（写前调用）。 */
  private async waitInflight(key: string): Promise<void> {
    while ((this.inflight.get(key) ?? 0) > 0) {
      await new Promise((r) => setTimeout(r, 2))
    }
  }

  /**
   * 读一个分组。当 quantity 超过该 FC 的 Modbus 单请求上限时自动分批读再拼接：
   *   FC01/02（位）→ 每批 ≤2000；FC03/04（寄存器）→ 每批 ≤125。
   * 相邻两批按整轮模式的帧间距或步进模式的扫描间隔发出。
   * 点位不跨响应拆分；每个响应保留独立 batchId 和统一时间戳。
   */
  private async readGroup(
    driver: any,
    group: any,
    gapMs = 0,
    timeoutMs?: number,
    current: () => boolean = () => true,
    retryOpts?: { retries?: number; retryDelayMs?: number; measurements?: ReadMeasurements },
  ): Promise<ReadWord[]> {
    const slaveId = group.slaveId ?? 1
    const fc = group.functionCode
    const perChunk = (fc === 1 || fc === 2) ? 2000 : (fc === 3 || fc === 4 ? 125 : 1)
    const single = async (start: number, want: number): Promise<Array<number | boolean>> => {
      switch (fc) {
        case 1: return driver.readCoils(start, want, slaveId, timeoutMs)
        case 2: return driver.readDiscreteInputs(start, want, slaveId, timeoutMs)
        case 4: return driver.readInputRegisters(start, want, slaveId, timeoutMs)
        default: return driver.readHoldingRegisters(start, want, slaveId, timeoutMs)
      }
    }
    const maxRetries = Math.max(0, Math.min(5, Math.trunc(retryOpts?.retries ?? 0)))
    const measurements = retryOpts?.measurements
    const retryDelayMs = Math.max(0, Math.trunc(retryOpts?.retryDelayMs ?? 50))
    const registers = group.quantity > perChunk && (fc === 3 || fc === 4) ? this.ctx.config.listRegisters?.(group.id) ?? [] : []
    const chunks = planReadChunks(group.startAddress, group.quantity, perChunk, registers)
    const sleep = (ms: number) => new Promise<void>((r) => setTimeout(r, Math.max(0, ms)))
    const out: ReadWord[] = []
    for (const chunk of chunks) {
      assertCurrent(current)
      // 除第一批外，每批前等待帧间静默/步进间隔
      if (out.length > 0 && gapMs > 0) await sleep(gapMs)
      assertCurrent(current)
      let part!: Array<number | boolean>
      for (let attempt = 0; ; attempt++) {
        if (measurements && attempt > 0) measurements.retries++
        const requestStart = performance.now()
        try {
          part = await single(chunk.start, chunk.quantity)
          if (part.length !== chunk.quantity) throw new Error('Incomplete Modbus response')
          if (measurements) {
            const durationMs = performance.now() - requestStart
            measurements.responses++
            measurements.responseMs += durationMs
            measurements.busyMs += durationMs
          }
          break
        } catch (err) {
          if (measurements) measurements.busyMs += performance.now() - requestStart
          if (err instanceof StaleAcquisition || !current() || attempt >= maxRetries || !isRetryableModbusReadError(err)) {
            throw err
          }
          if (retryDelayMs > 0) await sleep(retryDelayMs)
          assertCurrent(current)
        }
      }
      assertCurrent(current)
      const timestamp = new Date().toISOString(), batchId = randomUUID()
      out.push(...part.map((rawValue, index) => ({ address: chunk.start + index, rawValue: Number(rawValue), timestamp, batchId, slaveId })))
    }
    return out
  }

  private errMsg(e: any): string {
    if (!e) return 'Unknown error'
    if (typeof e === 'string') return e
    if (typeof e.message === 'string' && e.message) return e.message
    if (typeof e.err === 'string') return e.err
    try { return JSON.stringify(e) } catch { return String(e) }
  }

  private setGroupError(objectId: number, groupId: number, msg: string): void {
    if (this.ctx.config.getObject(objectId)?.mode === 'slave') return
    this.lastOutcomeAt.set(objectId, Date.now())
    if (this.groupErrors.get(groupId) !== msg) {
      this.groupErrors.set(groupId, msg)
      this.ctx.emit('poller/group-error', { objectId, groupId, error: msg })
    }
  }

  private clearGroupError(objectId: number, groupId: number): void {
    if (this.ctx.config.getObject(objectId)?.mode === 'slave') return
    if (this.groupErrors.has(groupId)) {
      this.groupErrors.delete(groupId)
      this.ctx.emit('poller/group-ok', { groupId })
      this.lastOutcomeAt.set(objectId, Date.now())
    }
  }

  /** 看门狗兜底：启用且分组存在、但长时间既无结果也无错误上报时，标记故障。 */
  private runWatchdog(): void {
    const now = Date.now()
    for (const obj of this.devices) {
      if (this.paused.has(obj.id) || !obj.isActive) continue
      const groups = this.groupsByDevice.get(obj.id) ?? []
      if (groups.length === 0) continue
      const last = this.lastOutcomeAt.get(obj.id)
      if (last == null) { this.lastOutcomeAt.set(obj.id, now); continue }
      if (now - last < this.config.watchdogTimeoutMs) continue
      if (this.writeLocks.has(this.driverKey(obj)) || this.boundWrites.has(this.boundChannel(obj))) continue
      const timing = extractModbusTiming(obj)
      const gap = this.deviceGap(obj)
      const retryGap = Math.max(effectiveFrameGapMs(obj.transport, obj.baudRate, timing.frameGapMs), timing.retryDelayMs)
      const requestBudget = timing.timeoutMs + timing.readRetries * (retryGap + timing.timeoutMs)
      const longestRead = groups.reduce((longest, g) => Math.max(longest, readChunkCount(g) * (requestBudget + gap)), 0)
      const allowance = Math.max(longestRead, timing.connectRetryMs ?? this.config.connectRetryMs) + 1000
      for (const g of groups) {
        const interval = timing.pollMode === 'step' ? gap : this.groupInterval(obj, g)
        if (now - last >= interval + allowance) this.setGroupError(obj.id, g.id, 'No response (watchdog)')
      }
    }
  }

  private logPollError(obj: any, e: any): void {
    const msg = e && e.message ? e.message : String(e)
    this.ctx.logger('poller').warn('poll ' + obj.name + ' failed: ' + msg)
  }

  async reconnectDevice(id: number): Promise<void> {
    const obj = this.ctx.config.getObject(id)
    if (!obj) return
    this.boundEpoch.set(this.boundChannel(obj), Symbol())
    const key = this.driverKey(obj)
    this.driverSlots.delete(key)
    this.connectCooldown.delete(key)
    const d = this.drivers.get(key)
    if (d) { this.drivers.delete(key); await Promise.resolve(d.disconnect()).catch(() => {}) }
  }

  /**
   * 连续读失败达阈值时强制重建该通道驱动（删除 driver → 下轮 getDriver 惰性重建，
   * 对 RTU 会重开串口并新建 ModbusRTUClient，从而解除 jsmodbus 在设备 TX/RX 断线重接后的失步）。
   * TCP 下重建等价于断线重连；这里主要价值在 RTU 的失步复位。
   */
  private autoResetOnRepeatedFailures(key: string, d: any): void {
    const threshold = d.autoResetFailThreshold ?? this.config.autoResetFailThreshold ?? 3
    if (threshold <= 0) { this.readFailCount.delete(key); return }
    const now = Date.now()
    const lastReset = this.lastAutoResetAt.get(key) ?? 0
    const cooldownMs = d.autoResetCooldownMs ?? this.config.autoResetCooldownMs ?? 5000
    // 一次重建后若仍在失败，须等待冷却结束后才可再次自动重建，避免高频重开串口
    if (now - lastReset < cooldownMs) return
    const n = (this.readFailCount.get(key) ?? 0) + 1
    this.readFailCount.set(key, n)
    if (n < threshold) return

    this.readFailCount.delete(key)
    this.lastAutoResetAt.set(key, now)
    const driver = this.drivers.get(key)
    if (driver) {
      this.driverSlots.delete(key)
      this.drivers.delete(key)
      void Promise.resolve(driver.disconnect()).catch(() => {})
      this.ctx.logger('poller').warn(
        'auto-reset driver ' + key + ' after ' + n + ' consecutive read failures (device likely TX/RX flap); re-created next poll',
      )
    }
  }

  /** 设备被断开/停用：给所有启用分组发「断开」故障，并释放连接。 */
  private markDisconnected(objectId: number): void {
    const groups = this.ctx.config.listGroups(objectId).filter((g: any) => g.isActive)
    for (const g of groups) this.setGroupError(objectId, g.id, 'Disconnected')
    const obj = this.ctx.config.getObject(objectId)
    if (obj) this.connectCooldown.delete(this.driverKey(obj))
    {
      const key = 'tcp:' + objectId
      this.driverSlots.delete(key)
      const d = this.drivers.get(key)
      if (d) { this.drivers.delete(key); void d.disconnect() }
    }
  }

  private isRtuPortInUse(serialPath: string): boolean {
    try {
      return this.ctx.config.listObjects().some((o: any) =>
        o.transport === 'rtu' && o.serialPath === serialPath && o.mode !== 'slave' && o.isActive === 1)
    } catch (error) {
      // Unknown configuration does not prove an existing channel is unused.
      if (error instanceof Error && 'code' in error && error.code === 'CONFIG_TRANSACTION_UNCONFIRMED') return true
      throw error
    }
  }

  private releaseUnusedRtuDrivers(): void {
    for (const key of [...this.drivers.keys()]) {
      if (!key.startsWith('rtu:')) continue
      const serialPath = key.slice(4)
      if (this.isRtuPortInUse(serialPath)) continue
      this.driverSlots.delete(key)
      const d = this.drivers.get(key)
      if (d) { this.drivers.delete(key); void d.disconnect() }
    }
  }

  private driverKey(obj: any): string {
    return obj.transport === 'rtu' ? 'rtu:' + (obj.serialPath ?? '') : 'tcp:' + obj.id
  }

  private enqueueRtu<T>(serialPath: string, fn: () => Promise<T>): Promise<T> {
    const prev = this.rtuLocks.get(serialPath) ?? Promise.resolve()
    const run = prev.then(fn, fn)
    this.rtuLocks.set(serialPath, run.then(() => undefined, () => undefined))
    return run
  }

  private connectionSignature(obj: any) {
    return JSON.stringify(obj.transport === 'rtu' ? ['rtu', obj.serialPath, obj.baudRate, obj.parity, obj.stopBits, obj.dataBits, obj.flowControl] : ['tcp', obj.ip, obj.port])
  }

  private async getDriver(obj: any, current: () => boolean = () => true): Promise<any> {
    if (this.closing) throw new Error('Poller is closing or closed')
    const fresh = this.ctx.config.getObject(obj.id) ?? obj
    if (fresh.mode === 'slave') throw new Error('从站不使用主站连接')
    const key = this.driverKey(fresh)
    assertCurrent(current)
    const binding = this.connectionSignature(fresh), lifecycle = this.lifecycle
    let driver = this.drivers.get(key)
    if (driver && (this.driverBindings.get(driver) !== binding || !driver.isConnected())) {
      this.drivers.delete(key); this.driverSlots.delete(key)
      await Promise.resolve(driver.disconnect()).catch(() => {})
      assertCurrent(() => lifecycle === this.lifecycle && current() && binding === this.connectionSignature(this.ctx.config.getObject(obj.id) ?? {}))
      driver = undefined
    }
    if (!driver || !driver.isConnected()) {
      const slot = Symbol(); this.driverSlots.set(key, slot)
      const transport = fresh.transport === 'rtu' ? 'rtu' : 'tcp'
      const identity = transport === 'rtu'
        ? { channelKey: key }
        : { deviceId: fresh.id, channelKey: key }
      driver = this.ctx.modbus.createDriver(transport, identity)
      try {
        await driver.connect(fresh)
        if (lifecycle !== this.lifecycle || this.driverSlots.get(key) !== slot || binding !== this.connectionSignature(this.ctx.config.getObject(obj.id) ?? {})) throw new StaleAcquisition()
        assertCurrent(current)
      } catch (error) {
        let obsolete = true
        try { obsolete = lifecycle !== this.lifecycle || this.driverSlots.get(key) !== slot || !current() || binding !== this.connectionSignature(this.ctx.config.getObject(obj.id) ?? {}) } catch {}
        if (this.driverSlots.get(key) === slot) this.driverSlots.delete(key)
        await Promise.resolve(driver.disconnect()).catch(() => {})
        if (obsolete) throw new StaleAcquisition()
        throw error
      }
      this.driverBindings.set(driver, binding)
      this.drivers.set(key, driver)
    }
    return driver
  }
}

export function apply(ctx: Context, config: Config): void {
  const engine = new PollingEngine(ctx, config)
  ctx.provide('poller', engine)
  // Invalidate old in-flight work when Cordis disposes this producer.
  registerResourceCleanup(ctx, [(ctx as any).config, (ctx as any).store], async () => {
    engine.beginShutdown()
    const errors = await closeResourceDependents(engine)
    try { await engine.stopAll() } catch (error) { errors.push(error) }
    throwCleanupErrors(errors, 'Poller shutdown failed')
  })
}
