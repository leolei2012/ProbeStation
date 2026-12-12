import assert from 'node:assert/strict'
import { ConfigStore } from '../packages/config/src/index.ts'
import { apply as applyPoller } from '../packages/poller/src/index.ts'
import { effectiveFrameGapMs, isRetryableModbusReadError, rtuT35Ms, sortGroupsForPolling } from '../packages/core/src/modbus-schedule.ts'

async function main() {
  // 1. Pure timing & RTU T3.5 calculations
  assert.equal(rtuT35Ms(9600), 5) // ceil(38500 / 9600) = 5ms
  assert.equal(rtuT35Ms(115200), 4) // min 4ms floor
  assert.equal(rtuT35Ms(2400), 17)
  assert.equal(effectiveFrameGapMs('rtu', 9600, null), 20)
  assert.equal(effectiveFrameGapMs('rtu', 9600, 0), 5, 'RTU enforces >= T3.5 even when frameGapMs=0')
  assert.equal(effectiveFrameGapMs('rtu', 9600, 35), 35)
  assert.equal(effectiveFrameGapMs('tcp', 9600, null), 0)
  assert.equal(effectiveFrameGapMs('tcp', 9600, 15), 15)

  assert.equal(isRetryableModbusReadError(new Error('Timeout')), true)
  assert.equal(isRetryableModbusReadError(new Error('Incomplete Modbus response')), true)
  assert.equal(isRetryableModbusReadError(Object.assign(new Error('Illegal Data Address'), { exceptionCode: 2 })), false)
  assert.equal(isRetryableModbusReadError(new Error('Illegal Function')), false)

  // 2. ConfigStore persistence, ordering, validation & clone preservation
  const cfg = new ConfigStore({ dbPath: ':memory:' })
  try {
    const dev = cfg.createObject('测试变频器', 'mock.invalid', 502, 'master', { transport: 'rtu', serialPath: 'MOCK_COM9', baudRate: 9600 })
    const g1 = cfg.createGroup(dev.id, '慢变参数', 3, 100, 2, 'read', 1)
    const g2 = cfg.createGroup(dev.id, '高速电流', 3, 0, 2, 'read', 1)
    const g3 = cfg.createGroup(dev.id, '状态字', 3, 200, 2, 'read', 1)

    const updated = cfg.updateObjectModbusSchedule(dev.id, {
      timing: {
        pollMode: 'cycle',
        pollIntervalMs: 1000,
        timeoutMs: 1500,
        frameGapMs: 12,
        readRetries: 2,
        retryDelayMs: 10,
        connectRetryMs: 2500,
        autoResetFailThreshold: 4,
        autoResetCooldownMs: 3000,
        readbackAfterWrite: true,
      },
      groups: [
        { id: g2.id, sortOrder: 0, intervalMs: 120, priority: 1 },
        { id: g3.id, sortOrder: 1, intervalMs: null, priority: 2 },
        { id: g1.id, sortOrder: 2, intervalMs: 5000, priority: 3 },
      ],
    })
    assert.equal(updated.timing.pollMode, 'cycle')
    assert.equal(updated.timing.frameGapMs, 12)
    assert.equal(updated.timing.readRetries, 2)
    assert.equal(updated.timing.retryDelayMs, 10)
    assert.equal(updated.timing.connectRetryMs, 2500)
    assert.equal(updated.timing.autoResetFailThreshold, 4)
    assert.equal(updated.timing.autoResetCooldownMs, 3000)
    assert.equal(updated.timing.readbackAfterWrite, true)
    assert.deepEqual(cfg.listGroups(dev.id).map(g => g.id), [g2.id, g3.id, g1.id])
    assert.deepEqual(sortGroupsForPolling(cfg.listGroups(dev.id)).map(g => g.id), [g2.id, g3.id, g1.id])

    // Cloning preserves device timing & group scheduling
    const cloned = cfg.cloneObject(dev.id, { name: '测试变频器-2', slaveId: 2, copyGroups: true })
    const clonedSched = cfg.getObjectModbusSchedule(cloned.device.id)
    assert.equal(clonedSched.timing.readRetries, 2)
    assert.equal(clonedSched.timing.frameGapMs, 12)
    assert.equal(clonedSched.timing.autoResetFailThreshold, 4)
    assert.deepEqual(clonedSched.groups.map(g => [g.name, g.priority, g.intervalMs, g.sortOrder]), [
      ['高速电流', 1, 120, 0],
      ['状态字', 2, null, 1],
      ['慢变参数', 3, 5000, 2],
    ])

    // 3. Poller runtime: priority order, cycle mode, transient read retries, non-retryable exception, RTU T3.5 & write readback
    const listeners = new Map<string, Array<(p: any) => void>>()
    const events: Array<{ name: string; payload: any }> = []
    let engine: any
    let failNextReads = 0
    let failWithException = false
    const readOrder: Array<{ start: number; at: number }> = []

    const mockDriver = {
      connected: true,
      async connect() { this.connected = true },
      async disconnect() { this.connected = false },
      isConnected() { return this.connected },
      async readHoldingRegisters(start: number, count: number) {
        readOrder.push({ start, at: Date.now() })
        if (failWithException) {
          failWithException = false
          throw Object.assign(new Error('Illegal Data Address'), { exceptionCode: 2 })
        }
        if (failNextReads > 0) {
          failNextReads--
          throw new Error('Timeout')
        }
        return Array.from({ length: count }, (_, i) => start + i + 1)
      },
      async writeRegister() {},
      async writeRegisters() {},
    }

    const ctx: any = {
      config: cfg,
      store: { write() {}, async flush() {} },
      modbus: {
        createDriver: () => mockDriver,
        async executeBoundWrite(_plan: any, accept: any) {
          accept(() => {})
          return { state: 'acknowledged', message: 'ok' }
        },
      },
      on(name: string, fn: any) { listeners.set(name, [...(listeners.get(name) ?? []), fn]) },
      emit(name: string, payload: any) {
        events.push({ name, payload })
        for (const fn of listeners.get(name) ?? []) fn(payload)
      },
      provide(_name: string, service: any) { engine = service },
      logger: () => ({ info() {}, warn() {} }),
    }

    // Disable clone so only `dev` runs
    cfg.updateObject(cloned.device.id, { isActive: 0 })
    applyPoller(ctx, { pollIntervalMs: 1000, connectRetryMs: 5000, watchdogTimeoutMs: 30000, autoResetFailThreshold: 3, autoResetCooldownMs: 5000 })
    engine.refreshSchedule()

    // (a) Transient retry succeeds on 3rd attempt (readRetries=2) without emitting a group error
    events.length = 0
    failNextReads = 2
    await engine.pollNextGroup(cfg.getObject(dev.id))
    assert.equal(readOrder.length, 3, 'first read attempted 1 + 2 retries and succeeded')
    assert.equal(readOrder[0].start, 0, 'high-priority group g2 (start=0) polled first')
    assert.equal(events.some(e => e.name === 'poller/group-error'), false, 'transient noise recovered by retry must not raise group error')

    // (b) Deterministic Modbus exception is NOT retried
    readOrder.length = 0
    failWithException = true
    await engine.pollNextGroup(cfg.getObject(dev.id))
    assert.equal(readOrder.length, 1, 'ModbusException must fail immediately without retry')
    assert.equal(readOrder[0].start, 200, 'next due group g3 (priority 2, start=200) polled second')
    assert.equal(events.some(e => e.name === 'poller/group-error'), true)

    // (c) RTU T3.5 silence enforced between consecutive reads even with frameGapMs=0
    cfg.updateObjectModbusSchedule(dev.id, { timing: { frameGapMs: 0, readRetries: 0 } })
    engine.refreshSchedule()
    readOrder.length = 0
    await engine.pollNextGroup(cfg.getObject(dev.id))
    const tFirst = Date.now()
    await engine.pollNextGroup(cfg.getObject(dev.id))
    assert.ok(readOrder[1].at - tFirst >= 4, `RTU T3.5 silence must be enforced (got ${readOrder[1].at - tFirst}ms)`)

    // (d) Immediate priority readback after acknowledged write jumps slow group g1 (5000ms) to front!
    // Mark all groups far in the future first
    const future = Date.now() + 60_000
    for (const g of [g1, g2, g3]) engine.groupNextAt.set(g.id, future)
    engine.nextAt.set(dev.id, future)
    await engine.write(dev.id, 100, [42], 'single', 1, 'holding-register')
    assert.equal(engine.priorityReadback.has(g1.id), true, 'written group g1 queued for immediate priority readback')
    assert.equal(engine.nextAt.get(dev.id), 0, 'device gate cleared for immediate readback')
    readOrder.length = 0
    await engine.pollNextGroup(cfg.getObject(dev.id))
    assert.equal(readOrder[0].start, 100, 'priority readback immediately polled written group g1 (start=100)')
    assert.equal(engine.priorityReadback.has(g1.id), false, 'priority readback consumed after polling')

    console.log('MODBUS SCHEDULE OK: cycle/step timing, RTU T3.5 silence, transient read retries, non-retryable exceptions, group priority/order/intervals, clone sync & post-write priority readback')
  } finally {
    await cfg.close()
  }
}

main().catch(err => {
  console.error(err)
  process.exit(1)
})
