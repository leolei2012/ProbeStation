import assert from 'node:assert/strict'
import Fastify from 'fastify'
import { registerModbusSchedule } from '../packages/api/src/modbus-schedule.ts'
import { ConfigStore } from '../packages/config/src/index.ts'
import { apply as applyPoller } from '../packages/poller/src/index.ts'
import { effectiveFrameGapMs, isRetryableModbusReadError, minimumScanMs, rtuT35Ms, sortGroupsForPolling } from '../packages/core/src/modbus-schedule.ts'
import { groupStaleAfterMs, staleAfterMs } from '../apps/web/src/observation.ts'
import { readDeviceGroups } from '../apps/web/src/config-read.ts'
import { hookDriver } from './fixtures/component-hook-driver.ts'

async function verifyScheduleApi(cfg: ConfigStore, id: number, poller: any) {
  const app = Fastify()
  const offline = Fastify()
  const url = '/api/monitor_objects/' + id + '/modbus-schedule'
  try {
    registerModbusSchedule(app, cfg, poller)
    registerModbusSchedule(offline, cfg)
    const plan = (await app.inject(url)).json()
    assert.equal(plan.deviceId, id)
    assert.equal(plan.readOnly, false)
    assert.equal(plan.computed.effectiveFrameGapMs, 12)
    assert.ok(plan.version)
    const snapshot = (await app.inject(url + '?stats=1')).json()
    assert.equal(snapshot.deviceId, id)
    assert.deepEqual(snapshot.stats.groups, poller.getScheduleStats(id).groups)
    const preview = (await offline.inject(url)).json()
    assert.equal(preview.readOnly, true)
    assert.deepEqual(preview.timing, plan.timing)
    assert.equal((await offline.inject({ method: 'PUT', url, payload: {} })).statusCode, 404)
    const payload = { version: plan.version, timing: { frameGapMs: 45 } }
    const saved = await app.inject({ method: 'PUT', url, payload })
    assert.equal(saved.statusCode, 200)
    assert.notEqual(saved.json().version, plan.version)
    assert.equal((await app.inject({ method: 'PUT', url, payload })).statusCode, 409)
    assert.equal(cfg.getObject(id)!.frameGapMs, 45)
  } finally {
    await Promise.all([app.close(), offline.close()])
  }
}

async function verifyScheduleForm(plan: unknown) {
  const tick = () => new Promise<void>(resolve => setImmediate(resolve))
  let resolveFirst!: (body: unknown) => void
  const delayed = new Promise<unknown>(resolve => { resolveFirst = resolve })
  const requests: AbortSignal[] = []
  let refreshStats!: () => Promise<void>
  const panel = hookDriver('ModbusSchedulePanel.tsx', 'DeviceSchedule', {
    effectiveFrameGapMs, minimumScanMs, rtuT35Ms,
    formatMs: String, fcTag: String, fetchPlan: () => {},
    window: { setTimeout(callback: () => Promise<void>) { refreshStats = callback; return 1 }, clearTimeout() {} },
    document: { visibilityState: 'visible' },
    readConfigRequest: async (url: string, signal: AbortSignal) => {
      requests.push(signal)
      if (requests.length === 1) return delayed
      if (url.endsWith('?stats=1')) return { deviceId: 2, stats: { groups: {}, readLoadPercent: 10 } }
      return { ...(plan as object), deviceId: 2, version: 'baseline' }
    },
    fetch: async (_url: string, init: RequestInit) => {
      const submitted = JSON.parse(String(init.body))
      assert.equal(submitted.version, 'baseline')
      assert.equal(submitted.timing.pollIntervalMs, 1234)
      return { ok: false, status: 409, json: async () => ({ error: 'changed' }) }
    },
  }, { deviceId: 1 })
  try {
    panel.render({ deviceId: 2 })
    assert.equal(requests[0].aborted, true)
    await tick()
    panel.render()
    const interval = () => panel.one('input', p => p.min === 1 && p.max === 3600000)
    interval().props.onChange({ target: { value: '1234' } })
    resolveFirst(plan)
    await tick()
    await refreshStats()
    panel.render()
    assert.equal(interval().props.value, '1234', 'late reads and live counters cannot replace the draft')
    const submit = () => panel.one('button', p => p.className === 'btn primary')
    submit().props.onClick()
    await tick()
    panel.render()
    assert.equal(submit().props.disabled, true, 'a stale plan requires an explicit refresh')
    assert.equal(interval().props.value, '1234')
  } finally {
    panel.dispose()
  }
}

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
  const oneWord = { functionCode: 3, quantity: 1, isActive: 1 }
  assert.equal(minimumScanMs([oneWord], 20, 10, 9600), 36)
  assert.equal(minimumScanMs([{ ...oneWord, quantity: 126 }], 15, 10), 30)
  assert.equal(minimumScanMs([{ ...oneWord, isActive: 0 }], 20, 10, 9600), null)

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
    await verifyScheduleForm(cfg.getObjectModbusSchedule(dev.id))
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
    const stats = engine.getScheduleStats(dev.id)
    assert.equal(stats.groups[g2.id].retries, 2)
    assert.equal(stats.groups[g2.id].successes, 1)
    assert.equal(stats.groups[g2.id].polls, 1)
    assert.ok(stats.groups[g2.id].meanResponseMs !== null)
    assert.equal(stats.groups[g3.id].successes, 0)
    assert.equal(stats.groups[g3.id].meanResponseMs, null)
    assert.ok(stats.readLoadPercent > 0 && stats.readLoadPercent <= 100)
    await verifyScheduleApi(cfg, dev.id, engine)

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

    // Advance the scheduling clock between dispatches without opening any serial port.
    engine.quiesce()
    const originalNow = Date.now
    let clock = Date.now() + 1000
    Date.now = () => clock
    try {
      const setIntervalForAll = (intervalMs: number) => {
        cfg.updateObjectModbusSchedule(dev.id, {
          timing: { frameGapMs: 20, pollIntervalMs: 1000 },
          groups: [g2, g3, g1].map((g, i) => ({ id: g.id, priority: 2, intervalMs, sortOrder: i })),
        })
        engine.refreshSchedule()
      }
      const nextDue = () => engine.deviceNextDueAt(cfg.getObject(dev.id), engine.groupsByDevice.get(dev.id), clock)
      const dispatch = async () => {
        clock = Math.max(clock, nextDue())
        await engine.pollNextGroup(cfg.getObject(dev.id))
      }
      setIntervalForAll(10)
      readOrder.length = 0
      for (let i = 0; i < 6; i++) await dispatch()
      assert.deepEqual(readOrder.map(r => r.start), [0, 200, 100, 0, 200, 100], 'a 20ms frame gap must not starve 10ms groups')
      assert.ok(engine.getScheduleStats(dev.id).groups[g1.id].meanPeriodMs !== null)
      setIntervalForAll(60_000)
      assert.equal(nextDue() - clock, 59_960, 'new period is measured from last completion')
      assert.deepEqual(engine.getScheduleStats(dev.id).groups, {}, 'new plan resets the observed metrics')
      for (let i = 0; i < 3; i++) await dispatch()
      events.length = 0
      clock += 31_000
      engine.runWatchdog()
      assert.ok(!events.some(e => e.name === 'poller/group-error'), 'slow groups are on schedule')

      const rows = await readDeviceGroups(dev.id, new AbortController().signal,
        async url => url.endsWith('/groups') ? cfg.listGroups(dev.id) : [])
      const device = cfg.getObject(dev.id)!
      const baseline = staleAfterMs(device.pollIntervalMs, device.timeoutMs, rows, device)
      assert.equal(rows[0].intervalMs, 60_000)
      assert.ok(groupStaleAfterMs(baseline, rows[0], device) > 60_000)
      assert.equal(groupStaleAfterMs(baseline, { intervalMs: null }, device), baseline)
      assert.equal(groupStaleAfterMs(baseline, rows[0], { ...device, pollMode: 'step' }), baseline)

      setIntervalForAll(100)
      assert.ok(nextDue() <= clock, 'shortened polling interval is immediately due')
      const originalRead = mockDriver.readHoldingRegisters
      mockDriver.readHoldingRegisters = async (start, count) => {
        setIntervalForAll(500)
        return originalRead(start, count)
      }
      await dispatch()
      mockDriver.readHoldingRegisters = originalRead
      assert.equal(engine.groupNextAt.get(g2.id), clock + 500, 'inflight completion honors the latest interval')
      engine.connectCooldown.set(engine.driverKey(device), clock)
      assert.equal(nextDue(), clock + device.connectRetryMs!, 'connection cooldown must also defer the scheduling timer')
    } finally {
      Date.now = originalNow
      await engine.stopAll()
    }
    console.log('MODBUS SCHEDULE OK: readback, retry, RTU, deadlines under load, schedule refresh, slow groups, metrics and cooldown')
  } finally {
    await cfg.close()
  }
}

main().catch(err => {
  console.error(err)
  process.exit(1)
})
