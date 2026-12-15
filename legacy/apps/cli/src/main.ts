import { assertPortsAvailable } from './startup'
import { initializeLocalDemoMemoryIfEmpty } from './demo-memory'
import { applyPendingDatabaseRestore } from '../../../packages/api/src/database-restore.ts'
import { Context } from 'cordis'
import { existsSync } from 'node:fs'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import ConsoleExporter from '@cordisjs/plugin-logger-console'
import { DATA_DIR, listLanAddresses, readRuntimeNetworkConfig, restoreDefaultRuntimePorts, validateRuntimeNetworkConfig, type RuntimeNetworkConfig } from '@probebench/core'
import * as configPlugin from '@probebench/config'
import * as storePlugin from '@probebench/store'
import * as modbusPlugin from '@probebench/modbus'
import * as pollerPlugin from '@probebench/poller'
import * as apiPlugin from '@probebench/api'
import * as sinkPlugin from '@probebench/sink'
import * as rulePlugin from '@probebench/rule'
import * as importerPlugin from '@probebench/importer'
import * as mcpPlugin from '@probebench/mcp'
import * as slavePlugin from '@probebench/slave'
import * as otaPlugin from '@probebench/ota'

const dataDir = DATA_DIR
const entryDir = dirname(fileURLToPath(import.meta.url))
const bundledWebDist = resolve(entryDir, 'web-dist')
const workspaceWebDist = resolve(entryDir, '../../web/dist')
const staticDir = process.env.PROBESTATION_STATIC_DIR
  ? resolve(process.env.PROBESTATION_STATIC_DIR)
  : (existsSync(workspaceWebDist) ? workspaceWebDist : bundledWebDist)
const supervised = process.env.PROBESTATION_SUPERVISED === '1'

function loadEffectiveRuntimeConfig(): RuntimeNetworkConfig {
  const fileConfig = readRuntimeNetworkConfig(dataDir)
  const overrides: Record<string, unknown> = {}
  if (process.env.PROBESTATION_WEB_HOST) overrides.webHost = process.env.PROBESTATION_WEB_HOST
  if (process.env.PROBESTATION_WEB_PORT) overrides.webPort = Number(process.env.PROBESTATION_WEB_PORT)
  if (process.env.PROBESTATION_MCP_HOST) overrides.mcpHost = process.env.PROBESTATION_MCP_HOST
  if (process.env.PROBESTATION_MCP_PORT) overrides.mcpPort = Number(process.env.PROBESTATION_MCP_PORT)
  if (process.env.PROBESTATION_SLAVE_PORT) overrides.slavePort = Number(process.env.PROBESTATION_SLAVE_PORT)
  return Object.keys(overrides).length ? validateRuntimeNetworkConfig(overrides, fileConfig) : fileConfig
}

let activeCtx: Context | null = null
let stopping = false
let starting: Promise<void> | undefined

async function stopActiveContext() {
  const current = activeCtx
  activeCtx = null
  if (!current) return
  const config: configPlugin.ConfigStore | undefined = current.get('config', false)
  await current.fiber.dispose()
  // Cordis logs cleanup errors internally. The root store retains the close result
  // for all dependent services, including the final DuckDB flush.
  await config?.close()
}

async function shutdown(code = 0) {
  if (stopping) return
  stopping = true
  // EOF or a signal can arrive while a restart is draining the old context.
  try { await starting } catch { code = 1 }
  try {
    await stopActiveContext()
  } catch (error) {
    console.error('[停止失败]', error)
    code = 1
  }
  process.exit(code)
}

async function launch(restart: boolean) {
  if (stopping || starting) return
  if (restart && supervised) return shutdown(75)

  starting = (async () => {
    if (restart) await stopActiveContext()
    else if (process.argv.includes('--reset-network-ports')) restoreDefaultRuntimePorts(dataDir)
    if (!stopping) await startServer()
  })()
  try {
    await starting
  } catch (error) {
    console.error(`[${restart ? '重启失败' : '启动失败'}] ${(error as Error).message}`)
    await shutdown(1)
  } finally {
    starting = undefined
  }
}

async function startServer(): Promise<void> {
  const runtimeConfig = loadEffectiveRuntimeConfig()
  const ports = [{ host: runtimeConfig.webHost, port: runtimeConfig.webPort }]
  if (runtimeConfig.mcpEnabled) ports.push({ host: runtimeConfig.mcpHost, port: runtimeConfig.mcpPort })
  await assertPortsAvailable(ports)
  await applyPendingDatabaseRestore(dataDir)

  const ctx = new Context()
  activeCtx = ctx

  await ctx.plugin(ConsoleExporter)
  await ctx.plugin(configPlugin, { dbPath: join(dataDir, 'config.db') })
  await ctx.plugin(storePlugin, { ...storePlugin.Config(), dbPath: join(dataDir, 'poll.duckdb'), flushIntervalMs: 2000, flushBatchSize: 500 })
  await ctx.plugin(modbusPlugin, modbusPlugin.Config())
  await ctx.plugin(sinkPlugin)
  await ctx.plugin(rulePlugin)
  await ctx.plugin(importerPlugin)
  await ctx.plugin(otaPlugin, { dataDir })
  if (runtimeConfig.mcpEnabled) {
    await ctx.plugin(mcpPlugin, {
      host: runtimeConfig.mcpHost,
      port: runtimeConfig.mcpPort,
      authToken: runtimeConfig.mcpAuthToken,
    })
  }
  await ctx.plugin(slavePlugin, { port: runtimeConfig.slavePort, holdingSize: 5000 })
  await ctx.plugin(pollerPlugin, pollerPlugin.Config())

  await ctx.plugin(apiPlugin, {
    host: runtimeConfig.webHost,
    port: runtimeConfig.webPort,
    staticDir,
    dataDir,
    runtimeConfig,
    onRestartRequested: () => { void launch(true) },
  })

  const cfg = ctx.get('config', false)
  const slave = ctx.get('slave', false)
  initializeLocalDemoMemoryIfEmpty(cfg, slave)

  ctx.get('poller', false).startAll()
  const app = ctx.get('api', false)
  await app.listen({ host: runtimeConfig.webHost, port: runtimeConfig.webPort })
  console.log(`ProbeStation running at http://localhost:${runtimeConfig.webPort}`)
  // Machine-readable readiness line for Tauri desktop host.
  console.log('PROBESTATION_READY ' + JSON.stringify({
    webHost: runtimeConfig.webHost,
    webPort: runtimeConfig.webPort,
    mcpEnabled: runtimeConfig.mcpEnabled,
    mcpHost: runtimeConfig.mcpHost,
    mcpPort: runtimeConfig.mcpPort,
    slavePort: runtimeConfig.slavePort,
    lanAddresses: listLanAddresses(),
    dataDir,
  }))
}

for (const signal of ['SIGINT', 'SIGTERM'] as const) {
  process.on(signal, () => { void shutdown(0) })
}
if (process.env.PROBESTATION_PARENT_WATCH === '1') {
  process.stdin.resume()
  process.stdin.on('end', () => { void shutdown(0) })
  process.stdin.on('close', () => { void shutdown(0) })
}

await launch(false)
