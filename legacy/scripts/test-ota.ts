import assert from 'node:assert/strict'
import { randomUUID } from 'node:crypto'
import { EventEmitter } from 'node:events'
import { mkdtempSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join, relative } from 'node:path'
import { ConfigStore } from '../packages/config/src/index.ts'
import { OtaEngine } from '../packages/ota/src/engine.ts'
import * as pollerPlugin from '../packages/poller/src/index.ts'
import { otaWriteTarget, registerWriteSource } from '../packages/core/src/guarded-register-write.ts'
import { registerOtaUpgrade } from '../packages/api/src/ota-upgrade.ts'
import Fastify from 'fastify'
import { crc32, crc16, CMD_START, CMD_DATA, CMD_END, CMD_STATUS, ST_OK, ST_BAD_BLOCK } from '../packages/ota/src/frame.ts'

// ── 0x41 IAP 从站核心（PDU 级状态机，与 MB-RTU modbus_slave.c 一致）──
function makeIapCore(failBlockOnce?: number) {
  const state = { active: false, nextBlock: 0, totalSize: 0, crc32: 0, received: Buffer.alloc(0), blockLog: [] as number[], failOnce: failBlockOnce }
  function handle(pdu: Buffer): Buffer {
    const fc = pdu[0], cmd = pdu[1]
    if (fc !== 0x41) throw new Error('bad fc')
    if (cmd === CMD_START) {
      state.totalSize = pdu.readUInt32BE(2)
      state.crc32 = pdu.readUInt32BE(6)
      state.active = true; state.nextBlock = 0; state.received = Buffer.alloc(0)
      return Buffer.from([0x41, cmd, ST_OK])
    }
    if (cmd === CMD_DATA) {
      if (!state.active) return Buffer.from([0x41, cmd, 0x03])
      const blockNo = pdu.readUInt16BE(2)
      const data = pdu.subarray(4)
      if (blockNo !== state.nextBlock) return Buffer.from([0x41, cmd, ST_BAD_BLOCK])
      if (state.failOnce === blockNo) { state.failOnce = undefined; return Buffer.from([0x41, cmd, ST_BAD_BLOCK]) }
      state.received = Buffer.concat([state.received, data])
      state.nextBlock++; state.blockLog.push(blockNo)
      return Buffer.from([0x41, cmd, ST_OK])
    }
    if (cmd === CMD_END) {
      if (!state.active) return Buffer.from([0x41, cmd, 0x03])
      if (pdu.readUInt16BE(2) !== state.nextBlock) return Buffer.from([0x41, cmd, ST_BAD_BLOCK])
      state.active = false
      return Buffer.from([0x41, cmd, ST_OK])
    }
    if (cmd === CMD_STATUS) return Buffer.from([0x41, cmd, ST_OK, (state.nextBlock >> 8) & 0xff, state.nextBlock & 0xff])
    throw new Error('unknown cmd ' + cmd)
  }
  return { state, handle }
}

// RTU 从站：addr + pdu + crc16
function rtuSlave(slaveId: number, core: ReturnType<typeof makeIapCore>) {
  return (frame: Buffer): Buffer => {
    const pdu = frame.subarray(1, frame.length - 2)
    const respPdu = core.handle(pdu)
    const body = Buffer.concat([Buffer.from([slaveId]), respPdu])
    const c = crc16(body)
    return Buffer.concat([body, Buffer.from([c & 0xff, c >> 8])])
  }
}

// TCP 从站：MBAP(7B) + pdu
function tcpSlave(unitId: number, core: ReturnType<typeof makeIapCore>) {
  return (frame: Buffer): Buffer => {
    const tx = frame.readUInt16BE(0)
    const pdu = frame.subarray(7)
    const respPdu = core.handle(pdu)
    const resp = Buffer.alloc(7 + respPdu.length)
    resp.writeUInt16BE(tx, 0)
    resp.writeUInt16BE(0, 2)
    resp.writeUInt16BE(1 + respPdu.length, 4)
    resp[6] = unitId
    respPdu.copy(resp, 7)
    return resp
  }
}

function makeFakeSocket(respond: (f: Buffer) => Buffer) {
  const events = new EventEmitter()
  return {
    events, async open() {}, async close() {}, ready: () => true,
    write(frame: Buffer) {
      const resp = respond(frame)
      setImmediate(() => { events.emit('data', resp.subarray(0, 2)); events.emit('data', resp.subarray(2)) })
    },
  }
}

function makeEngine(transport: 'tcp' | 'rtu', respond: (f: Buffer) => Buffer, core: ReturnType<typeof makeIapCore>) {
  const cfg = new ConfigStore({ dbPath: ':memory:' })
  if (transport === 'rtu') cfg.createObject('rtu-test', '', 502, 'master', { transport: 'rtu', serialPath: 'COM_TEST', slaveId: 1 })
  else cfg.createObject('tcp-test', '127.0.0.1', 502, 'master', { transport: 'tcp', slaveId: 1 })
  const fwDir = mkdtempSync(join(tmpdir(), 'ota-test-'))
  const fakeCtx: any = { config: cfg, on() {}, provide(name: string, value: any) { this[name] = value } }
  pollerPlugin.apply(fakeCtx, { pollIntervalMs: 1000, connectRetryMs: 0, watchdogTimeoutMs: 30000, autoResetFailThreshold: 0, autoResetCooldownMs: 0 })
  return { engine: new OtaEngine(fakeCtx, fwDir, () => makeFakeSocket(respond)), cfg, core, fwDir, fakeCtx }
}

function removeFixture(dir: string) {
  assert.match(relative(tmpdir(), dir), /^ota-test-[a-zA-Z0-9]+$/)
  rmSync(dir, { recursive: true, force: true })
}

const FW = Buffer.alloc(300)
for (let i = 0; i < 300; i++) FW[i] = (i * 7 + 3) & 0xff

async function runScenario(transport: 'tcp' | 'rtu', core: ReturnType<typeof makeIapCore>, label: string) {
  const respond = transport === 'rtu' ? rtuSlave(1, core) : tcpSlave(1, core)
  const { engine, cfg, fwDir } = makeEngine(transport, respond, core)
  const up = engine.uploadFirmware('test', '1.0', FW)
  if (up.crc32 !== crc32(FW)) throw new Error('crc32 mismatch')
  const dev = cfg.listObjects()[0], devId = dev.id
  const args = { ...up, device_id: devId, expected_device: otaWriteTarget(dev), request_id: randomUUID() }
  const app = Fastify()
  registerOtaUpgrade(app, engine)
  const send = (url: string, payload: object) => app.inject({ method: 'POST', url, payload, headers: { 'x-probestation-write': '1' } })
  assert.equal((await send('/api/ota/upgrade', args)).statusCode, 503)
  assert.equal((await send('/api/ota/upgrade/bound', { ...args, crc32: 0 })).statusCode, 409)
  assert.equal(core.state.active, false)
  const first = await send('/api/ota/upgrade/bound', args)
  assert.equal(first.statusCode, 200, first.body)
  assert.equal(first.json().task_id, args.request_id)
  assert.equal((await send('/api/ota/upgrade/bound', args)).json().task_id, args.request_id)
  for (let i = 0; i < 200; i++) {
    const s: any = engine.getStatus(devId)
    if (s.state === 'done') break
    if (s.state === 'failed' || s.state === 'unknown') throw new Error('failed: ' + s.error)
    await new Promise((r) => setTimeout(r, 10))
  }
  const s: any = engine.getStatus(devId)
  if (s.state !== 'done') throw new Error(label + ' not done: ' + s.state)
  if (!core.state.received.equals(FW)) throw new Error(label + ' firmware mismatch')
  if (core.state.crc32 !== up.crc32) throw new Error(label + ' slave crc32 mismatch')
  assert.equal(cfg.getBoundOta(args.request_id)?.state, 'done')
  assert.equal((await send('/api/ota/upgrade/bound', { ...args, chunk_size: 64 })).statusCode, 409)
  await app.close()
  await engine.close()
  await cfg.close()
  removeFixture(fwDir)
  console.log(label + ' 升级完成: ' + FW.length + 'B / ' + core.state.blockLog.length + '块, crc32=0x' + up.crc32.toString(16))
  return core.state.blockLog
}

// A stale device or incorrect response must stop the operation before any further frame.
for (const mode of ['stale-target', 'config-change', 'wrong-unit'] as const) {
  const core = makeIapCore()
  const respond = rtuSlave(1, core)
  let writes = 0
  const { cfg, engine, fwDir, fakeCtx } = makeEngine('rtu', frame => {
    writes++
    if (mode === 'config-change') cfg.updateObject(device.id, { serialPath: 'COM_CHANGED' })
    return mode === 'wrong-unit' ? rtuSlave(2, core)(frame) : respond(frame)
  }, core)
  const device = cfg.listObjects()[0]
  const fw = engine.uploadFirmware('test', '1.0', FW)
  const args = { ...fw, device_id: device.id, expected_device: otaWriteTarget(device), request_id: randomUUID() }
  if (mode === 'stale-target') {
    assert.throws(() => engine.startUpgrade({ ...args, expected_device: { ...args.expected_device, serialPath: 'COM_CHANGED' } }), /目标已变化/)
    assert.equal(writes, 0)
  } else {
    const group = cfg.createGroup(device.id, 'control', 3, 1, 1)
    const point = cfg.createRegister(group.id, device.id, 'test', 3, 1)
    const source = registerWriteSource(device, group, point)
    const prepared = cfg.prepareRegisterWrite(point.id, 1, source)
    engine.startUpgrade(args)
    assert.throws(() => cfg.prepareRegisterWrite(point.id, 1, source), /固件升级/)
    assert.equal(cfg.claimRegisterWrite(prepared.id).operation.state, 'not-sent')
    await engine.close()
    assert.equal(writes, 1)
    assert.equal(engine.getStatus(device.id).state, 'unknown')
    assert.equal(new OtaEngine(fakeCtx, fwDir).getStatus(device.id).state, 'unknown')
    assert.equal(cfg.getBoundOta(args.request_id)?.state, 'unknown')
    if (mode === 'wrong-unit') {
      const reopened = new OtaEngine(fakeCtx, fwDir, () => { throw new Error('Unexpected send') })
      assert.equal(reopened.startUpgrade(args).task_id, args.request_id)
      assert.throws(() => reopened.startUpgrade({ ...args, request_id: randomUUID() }), /未完成/)
      await reopened.close()
    }
  }
  await engine.close()
  await cfg.close()
  removeFixture(fwDir)
}

// 场景 1：RTU 正常流程
await runScenario('rtu', makeIapCore(), '场景1 RTU 正常')
// 场景 2：TCP（MBAP）正常流程
await runScenario('tcp', makeIapCore(), '场景2 TCP 正常')
// 场景 3：RTU 断点续传（block 1 失败一次）
{
  const core = makeIapCore(1)
  const blockLog = await runScenario('rtu', core, '场景3 RTU 断点续传')
  if (!blockLog.includes(1)) throw new Error('block 1 not retried')
  console.log('  blockLog=' + JSON.stringify(blockLog))
}

console.log('OTA TEST OK')
process.exit(0)
