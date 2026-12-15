import assert from 'node:assert/strict'
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import Fastify from 'fastify'
import {
  DEFAULT_RUNTIME_NETWORK_CONFIG,
  isLoopbackAddress,
  readRuntimeNetworkConfig,
  restoreDefaultRuntimePorts,
  runtimeConfigPath,
  validateRuntimeNetworkConfig,
  writeRuntimeNetworkConfig,
} from '../packages/core/src/runtime-config.ts'
import { registerNetworkSettings } from '../packages/api/src/network-settings.ts'
import { ConfigStore } from '../packages/config/src/index.ts'

// 1. Pure validation & loopback helpers
assert.equal(isLoopbackAddress('127.0.0.1'), true)
assert.equal(isLoopbackAddress('::1'), true)
assert.equal(isLoopbackAddress('::ffff:127.0.0.1'), true)
assert.equal(isLoopbackAddress('192.168.1.50'), false)
assert.equal(isLoopbackAddress(undefined), false)

assert.throws(() => validateRuntimeNetworkConfig({ webPort: 80 }), /1024–65535/)
assert.throws(() => validateRuntimeNetworkConfig({ webPort: 9090, mcpPort: 9090, mcpEnabled: true }), /不能相同/)
assert.throws(() => validateRuntimeNetworkConfig({ webPort: 8502, slavePort: 8502 }), /不能相同/)
assert.throws(() => validateRuntimeNetworkConfig({ webHost: '192.168.1.1' }), /仅支持/)
assert.throws(() => validateRuntimeNetworkConfig({ mcpAuthToken: 'bad\ntoken' }), /换行/)
assert.throws(() => validateRuntimeNetworkConfig({ mcpEnabled: 'false' }), /MCP 开关/)
assert.throws(() => validateRuntimeNetworkConfig({ lanReadOnly: 0 }), /局域网只读开关/)

const disabledMcp = validateRuntimeNetworkConfig({ webPort: 9090, mcpEnabled: false, mcpPort: 9090, slavePort: 8502 })
assert.equal(disabledMcp.mcpEnabled, false)

// 2. Config file round-trip + Fastify network settings + LAN read-only guard
const tempDir = mkdtempSync(join(tmpdir(), 'probestation-net-test-'))
const cfg = new ConfigStore({ dbPath: ':memory:' })
const app = Fastify()
let restartedWith: any = null

try {
  assert.deepEqual(readRuntimeNetworkConfig(tempDir), DEFAULT_RUNTIME_NETWORK_CONFIG)
  const file = runtimeConfigPath(tempDir)
  for (const invalid of ['{"mcpAuthToken":"not-for-logs"', '{"webHost":"invalid"}', 'null']) {
    writeFileSync(file, invalid)
    for (const operation of [readRuntimeNetworkConfig, restoreDefaultRuntimePorts]) {
      assert.throws(() => operation(tempDir), (error: Error) =>
        error.message.includes('runtime-config.json') && !error.message.includes('not-for-logs'))
      assert.equal(readFileSync(file, 'utf8'), invalid, 'preserve the original file on failure')
    }
  }
  const privateConfig = {
    ...DEFAULT_RUNTIME_NETWORK_CONFIG,
    webHost: '127.0.0.1',
    mcpHost: '127.0.0.1',
    mcpEnabled: false,
    mcpAuthToken: 'test-token',
    lanAdminKey: 'test-pin',
  }
  writeFileSync(file, JSON.stringify({ ...privateConfig, webPort: 80, mcpPort: 18101, slavePort: 18102 }))
  assert.throws(() => readRuntimeNetworkConfig(tempDir), /Web 前端端口/)
  assert.deepEqual(restoreDefaultRuntimePorts(tempDir), privateConfig)
  assert.deepEqual(readRuntimeNetworkConfig(tempDir), privateConfig)

  const initialActive = writeRuntimeNetworkConfig(tempDir, {
    ...DEFAULT_RUNTIME_NETWORK_CONFIG,
    webPort: 19090,
    mcpPort: 19091,
    slavePort: 18502,
    mcpAuthToken: 'secret-mcp-token',
    lanReadOnly: true,
    lanAdminKey: 'pin-2026',
  })
  assert.equal(readRuntimeNetworkConfig(tempDir).webPort, 19090)

  registerNetworkSettings(app, {
    dataDir: tempDir,
    activeConfig: initialActive,
    onRestartRequested: next => { restartedWith = next },
  })
  app.post('/api/test-write', async () => ({ ok: true }))

  // Localhost sees secrets and can write freely
  const localGet = await app.inject({ method: 'GET', url: '/api/network-settings', remoteAddress: '127.0.0.1' })
  assert.equal(localGet.statusCode, 200)
  assert.equal(localGet.json().clientIsLocal, true)
  assert.equal(localGet.json().active.mcpAuthToken, 'secret-mcp-token')
  assert.equal(localGet.json().active.lanAdminKey, 'pin-2026')
  assert.equal((await app.inject({ method: 'POST', url: '/api/test-write', remoteAddress: '127.0.0.1' })).statusCode, 200)

  // LAN client has secrets masked & writes blocked in lanReadOnly mode
  const lanGet = await app.inject({ method: 'GET', url: '/api/network-settings', remoteAddress: '192.168.1.66' })
  assert.equal(lanGet.statusCode, 200)
  assert.equal(lanGet.json().clientIsLocal, false)
  assert.equal(lanGet.json().active.mcpAuthToken, null, 'LAN client must never read MCP token')
  assert.equal(lanGet.json().active.lanAdminKey, null, 'LAN client must never read admin PIN')
  assert.equal(lanGet.json().dataDir, null)

  const lanBlocked = await app.inject({ method: 'POST', url: '/api/test-write', remoteAddress: '192.168.1.66' })
  assert.equal(lanBlocked.statusCode, 403)
  assert.equal(lanBlocked.json().code, 'LAN_READ_ONLY')

  // LAN client cannot change network settings even if unlocked
  const lanPutBlocked = await app.inject({
    method: 'PUT',
    url: '/api/network-settings',
    remoteAddress: '192.168.1.66',
    headers: { 'x-probestation-admin-key': 'pin-2026' },
    payload: { webPort: 19095 },
  })
  assert.equal(lanPutBlocked.statusCode, 403)

  // LAN unlock with wrong PIN fails; valid PIN unlocks writes via cookie
  assert.equal((await app.inject({ method: 'POST', url: '/api/network-settings/unlock', remoteAddress: '192.168.1.66', payload: { key: 'wrong' } })).statusCode, 403)
  const unlock = await app.inject({ method: 'POST', url: '/api/network-settings/unlock', remoteAddress: '192.168.1.66', payload: { key: 'pin-2026' } })
  assert.equal(unlock.statusCode, 200)
  const cookie = String(unlock.headers['set-cookie'] ?? '').split(';')[0]
  assert.ok(cookie.startsWith('ps_lan_key='))
  const lanUnlockedWrite = await app.inject({
    method: 'POST',
    url: '/api/test-write',
    remoteAddress: '192.168.1.66',
    headers: { cookie },
  })
  assert.equal(lanUnlockedWrite.statusCode, 200)

  // Localhost updates ports and triggers restart callback
  const putRes = await app.inject({
    method: 'PUT',
    url: '/api/network-settings',
    remoteAddress: '127.0.0.1',
    payload: { webPort: 19095, mcpPort: 19096, slavePort: 18503, webHost: '0.0.0.0', mcpHost: '127.0.0.1' },
  })
  assert.equal(putRes.statusCode, 200)
  assert.equal(putRes.json().restartRequired, true)
  assert.equal(readRuntimeNetworkConfig(tempDir).webPort, 19095)

  const restartRes = await app.inject({ method: 'POST', url: '/api/network-settings/restart', remoteAddress: '127.0.0.1' })
  assert.equal(restartRes.statusCode, 202)
  await new Promise(r => setTimeout(r, 180))
  assert.equal(restartedWith?.webPort, 19095)

  // 3. Dashboard SQLite persistence + atomic clone remapping + delete cleanup
  const d1 = cfg.createObject('Src', '192.168.1.10', 502)
  const g1 = cfg.createGroup(d1.id, 'G', 3, 0, 2)
  const r1 = cfg.createRegister(g1.id, d1.id, 'Temp', 3, 0, 'uint16')
  assert.equal(cfg.getDashboardLayout(d1.id), null)
  const savedDash = cfg.saveDashboardLayout(d1.id, { widgets: [{ id: 'w1', kind: 'metric', title: 'Temp', registerId: r1.id }] })
  assert.equal(savedDash.widgets.length, 1)
  assert.equal((cfg.getDashboardLayout(d1.id)!.widgets[0] as any).registerId, r1.id)

  const cloned = cfg.cloneObject(d1.id, { name: 'Copy', ip: '192.168.1.11', copyGroups: true, copyDashboard: true })
  const clonedDash = cfg.getDashboardLayout(cloned.device.id)
  assert.ok(clonedDash)
  assert.equal((clonedDash!.widgets[0] as any).registerId, cloned.registerIdMap[r1.id])

  cfg.deleteObject(d1.id)
  assert.equal(cfg.getDashboardLayout(d1.id), null)

  console.log('RUNTIME NETWORK & DASHBOARD DB OK: config validation, atomic JSON file, LAN read-only guard/PIN unlock, secret masking, restart trigger, SQLite dashboard persistence & atomic clone remap')
} finally {
  await app.close()
  await cfg.close()
  rmSync(tempDir, { recursive: true, force: true })
}
