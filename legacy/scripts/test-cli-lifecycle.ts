import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import { once } from 'node:events'
import { mkdtempSync, readdirSync, rmSync } from 'node:fs'
import net from 'node:net'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { createInterface } from 'node:readline'
import { DuckDBInstance } from '@duckdb/node-api'
import { DEFAULT_RUNTIME_NETWORK_CONFIG, writeRuntimeNetworkConfig } from '../packages/core/src/runtime-config.ts'

const loopback = '127.0.0.1'

async function runChild() {
  const directory = process.env.PROBESTATION_DATA_DIR
  assert(directory && directory.startsWith(join(tmpdir(), 'probestation-cli-lifecycle-')))
  assert.deepEqual(readdirSync(directory), ['runtime-config.json'])
  // Keep even the built-in simulator on loopback. The temporary configuration
  // has no devices, and only the parent test opens HTTP connections.
  const listen = net.Server.prototype.listen
  net.Server.prototype.listen = function (this: net.Server, ...args: unknown[]) {
    if (typeof args[0] === 'number') {
      args[1] = loopback
    } else {
      assert.equal((args[0] as net.ListenOptions).host, loopback)
    }
    return Reflect.apply(listen, this, args)
  } as typeof listen

  const { DuckDBStore } = await import('../packages/store/src/index.ts')
  const close = DuckDBStore.prototype.close
  const seen = new WeakSet<InstanceType<typeof DuckDBStore>>()
  let sequence = 0
  DuckDBStore.prototype.close = function () {
    // Keep a real pending row until shutdown so the periodic flush cannot mask a missed close.
    if (!seen.has(this)) {
      seen.add(this)
      this.write([{ objectId: 1, slaveId: 1, area: 'holding-register', address: 0,
        rawValue: ++sequence, quality: 'good', timestamp: new Date().toISOString() }])
    }
    return close.call(this)
  }
  await import('../apps/cli/src/main.ts')
}

async function testLifecycle(directory: string) {
  const ports = new Set<number>()
  while (ports.size < 3) {
    const server = net.createServer()
    server.listen(0, loopback)
    await once(server, 'listening')
    ports.add((server.address() as net.AddressInfo).port)
    server.close()
    await once(server, 'close')
  }
  const [webPort, mcpPort, slavePort] = ports
  writeRuntimeNetworkConfig(directory, {
    ...DEFAULT_RUNTIME_NETWORK_CONFIG, webHost: loopback, mcpHost: loopback, webPort, mcpPort, slavePort,
  })
  const env = { ...process.env }
  for (const key of Object.keys(env)) if (key.startsWith('PROBESTATION_')) delete env[key]
  env.PROBESTATION_DATA_DIR = directory
  env.PROBESTATION_PARENT_WATCH = '1'
  const child = spawn(process.execPath, ['--import', 'tsx', import.meta.filename, '--child'], {
    env, windowsHide: true, timeout: 90000, stdio: ['pipe', 'pipe', 'pipe'],
  })
  const closed = once(child, 'close')
  let stderr = ''
  let log = ''
  child.stderr.on('data', chunk => { stderr += chunk })
  let ready = 0
  try {
    for await (const line of createInterface({ input: child.stdout })) {
      log = (log + line + '\n').slice(-2000)
      if (!line.startsWith('PROBESTATION_READY ')) continue
      const info = JSON.parse(line.slice('PROBESTATION_READY '.length))
      assert.deepEqual([info.webPort, info.mcpPort, info.slavePort], [...ports])
      assert.equal(info.dataDir, directory)
      ready++
      if (ready === 1) {
        const response = await fetch(`http://${loopback}:${webPort}/api/network-settings/restart`, {
          method: 'POST', signal: AbortSignal.timeout(5000),
        })
        assert.equal(response.status, 202)
        await response.text()
      } else {
        child.stdin.end()
      }
    }
    const [code, signal] = await closed
    assert.equal(code, 0, `CLI exited by ${signal ?? code} after ${ready} starts.\n${log}${stderr}`)
    assert.equal(ready, 2, stderr)
    assert.doesNotMatch(stderr, /停止警告|停止失败|重启失败|EADDRINUSE/)
  } finally {
    if (child.exitCode === null && child.signalCode === null) child.kill()
    await closed
  }

  const db = await DuckDBInstance.create(join(directory, 'poll.duckdb'))
  const connection = await db.connect()
  try {
    const rows = await connection.runAndReadAll('SELECT raw_value FROM poll_data ORDER BY raw_value')
    assert.deepEqual(rows.getRows(), [[1], [2]], 'both restart and stdin EOF must flush the final batch')
  } finally {
    connection.closeSync()
    db.closeSync()
  }
}

if (process.argv.includes('--child')) {
  await runChild()
} else {
  const directory = mkdtempSync(join(tmpdir(), 'probestation-cli-lifecycle-'))
  try {
    await testLifecycle(directory)
    console.log('CLI LIFECYCLE OK: same-port restart and parent EOF flush pending samples on loopback')
  } finally {
    rmSync(directory, { recursive: true, force: true })
  }
}
