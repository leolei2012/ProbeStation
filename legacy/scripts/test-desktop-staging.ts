import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import { existsSync, mkdtempSync, rmSync } from 'node:fs'
import net from 'node:net'
import { tmpdir } from 'node:os'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const __dirname = dirname(fileURLToPath(import.meta.url))
const ROOT_DIR = resolve(__dirname, '..')
const BACKEND_DIR = join(ROOT_DIR, 'apps', 'desktop', 'src-tauri', 'resources', 'backend')
const NODE_EXE = join(BACKEND_DIR, process.platform === 'win32' ? 'node.exe' : 'node')
const SERVER_MJS = join(BACKEND_DIR, 'server.mjs')
const WEB_DIST = join(BACKEND_DIR, 'web-dist')

async function freePort(): Promise<number> {
  return await new Promise((resolvePort, reject) => {
    const s = net.createServer()
    s.once('error', reject)
    s.listen(0, '127.0.0.1', () => {
      const addr = s.address()
      const port = typeof addr === 'object' && addr ? addr.port : 0
      s.close(err => (err ? reject(err) : resolvePort(port)))
    })
  })
}

async function main() {
  assert.equal(existsSync(NODE_EXE), true, `Missing staged node binary: ${NODE_EXE}`)
  assert.equal(existsSync(SERVER_MJS), true, `Missing staged server.mjs: ${SERVER_MJS}`)
  assert.equal(existsSync(join(WEB_DIST, 'index.html')), true, `Missing staged web-dist/index.html`)

  const tempDataDir = mkdtempSync(join(tmpdir(), 'probestation-desktop-smoke-'))
  const webPort = await freePort()
  const mcpPort = await freePort()
  const slavePort = await freePort()

  const child = spawn(NODE_EXE, [SERVER_MJS], {
    cwd: BACKEND_DIR,
    env: {
      ...process.env,
      PROBESTATION_DATA_DIR: tempDataDir,
      PROBESTATION_STATIC_DIR: WEB_DIST,
      PROBESTATION_WEB_HOST: '127.0.0.1',
      PROBESTATION_WEB_PORT: String(webPort),
      PROBESTATION_MCP_HOST: '127.0.0.1',
      PROBESTATION_MCP_PORT: String(mcpPort),
      PROBESTATION_SLAVE_PORT: String(slavePort),
      PROBESTATION_SUPERVISED: '1',
      PROBESTATION_PARENT_WATCH: '1',
    },
    stdio: ['pipe', 'pipe', 'pipe'],
  })

  let stdoutBuf = ''
  let stderrBuf = ''
  child.stdout.on('data', chunk => { stdoutBuf += String(chunk) })
  child.stderr.on('data', chunk => { stderrBuf += String(chunk) })

  try {
    const ready = await new Promise<any>((resolveReady, rejectReady) => {
      const timer = setTimeout(() => rejectReady(new Error(`Timed out waiting for PROBESTATION_READY.\nstdout:\n${stdoutBuf}\nstderr:\n${stderrBuf}`)), 45_000)
      child.stdout.on('data', () => {
        for (const line of stdoutBuf.split(/\r?\n/)) {
          if (line.startsWith('PROBESTATION_READY ')) {
            clearTimeout(timer)
            resolveReady(JSON.parse(line.slice('PROBESTATION_READY '.length)))
            return
          }
        }
      })
      child.once('exit', code => {
        clearTimeout(timer)
        rejectReady(new Error(`Staged backend exited early with code ${code}.\nstdout:\n${stdoutBuf}\nstderr:\n${stderrBuf}`))
      })
    })

    assert.equal(ready.webPort, webPort)
    assert.equal(ready.mcpPort, mcpPort)
    assert.equal(ready.slavePort, slavePort)
    assert.equal(ready.dataDir, tempDataDir)
    assert.equal(Array.isArray(ready.lanAddresses), true)

    const healthRes = await fetch(`http://127.0.0.1:${webPort}/health`)
    assert.equal(healthRes.status, 200)
    const health = await healthRes.json() as { status: string }
    assert.equal(health.status, 'ok')

    const indexRes = await fetch(`http://127.0.0.1:${webPort}/`)
    assert.equal(indexRes.status, 200)
    assert.match(indexRes.headers.get('cache-control') ?? '', /no-store/)
    const html = await indexRes.text()
    assert.match(html, /<!doctype html/i)

    const netRes = await fetch(`http://127.0.0.1:${webPort}/api/network-settings`)
    assert.equal(netRes.status, 200)
    const netBody = await netRes.json() as { active: { webPort: number }; restartSupported: boolean }
    assert.equal(netBody.active.webPort, webPort)
    assert.equal(netBody.restartSupported, true)

    // Verify supervised restart triggers exit code 75
    const exitPromise = new Promise<number | null>(resolveExit => {
      child.once('exit', code => resolveExit(code))
    })
    const restartRes = await fetch(`http://127.0.0.1:${webPort}/api/network-settings/restart`, { method: 'POST' })
    assert.equal(restartRes.status, 202)
    const exitCode = await Promise.race([
      exitPromise,
      new Promise<never>((_, rej) => setTimeout(() => rej(new Error('Timed out waiting for restart exit 75')), 10_000)),
    ])
    assert.equal(exitCode, 75, `Expected supervised restart exit code 75, got ${exitCode}`)
    assert.doesNotMatch(stderrBuf, /停止警告|停止失败|\.stop is not a function/, 'supervised exit must complete service cleanup')

    console.log('desktop-staging smoke passed (node.exe + server.mjs + web-dist + PROBESTATION_READY + exit 75)')
  } finally {
    if (child.exitCode === null) {
      try { child.stdin.end() } catch { /* ignore */ }
      await Promise.race([
        new Promise<void>(resolveExit => child.once('exit', () => resolveExit())),
        new Promise<void>(resolveWait => setTimeout(() => {
          if (child.exitCode === null) {
            try { child.kill() } catch { /* ignore */ }
          }
          resolveWait()
        }, 3000)),
      ])
    }
    try { rmSync(tempDataDir, { recursive: true, force: true }) } catch { /* ignore */ }
  }
}

main().catch(err => {
  console.error(err)
  process.exit(1)
})
