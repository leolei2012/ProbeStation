import { mkdirSync, readFileSync, renameSync, writeFileSync } from 'node:fs'
import net from 'node:net'
import { networkInterfaces } from 'node:os'
import { dirname, join } from 'node:path'

export type BindHost = '127.0.0.1' | '0.0.0.0'

export interface RuntimeNetworkConfig {
  webHost: BindHost
  webPort: number
  mcpEnabled: boolean
  mcpHost: BindHost
  mcpPort: number
  mcpAuthToken: string | null
  slavePort: number
  lanReadOnly: boolean
  lanAdminKey: string | null
}

export const DEFAULT_RUNTIME_NETWORK_CONFIG: Readonly<RuntimeNetworkConfig> = Object.freeze({
  webHost: '0.0.0.0',
  webPort: 9090,
  mcpEnabled: true,
  mcpHost: '0.0.0.0',
  mcpPort: 9091,
  mcpAuthToken: null,
  slavePort: 8502,
  lanReadOnly: true,
  lanAdminKey: null,
})

function fail(message: string): never {
  throw Object.assign(new Error(message), { statusCode: 400 })
}

function parseHost(value: unknown, fallback: BindHost, label: string): BindHost {
  if (value === undefined || value === null || value === '') return fallback
  if (value === '127.0.0.1' || value === '0.0.0.0') return value
  fail(`${label}仅支持 127.0.0.1（仅本机）或 0.0.0.0（局域网共享）。`)
}

function parsePort(value: unknown, fallback: number, label: string): number {
  if (value === undefined || value === null || value === '') return fallback
  const n = typeof value === 'string' && value.trim() !== '' ? Number(value) : value
  if (typeof n !== 'number' || !Number.isInteger(n) || n < 1024 || n > 65535) {
    fail(`${label}必须为 1024–65535 的整数。`)
  }
  return n
}

function parseOptionalSecret(value: unknown, fallback: string | null, label: string): string | null {
  if (value === undefined) return fallback
  if (value === null || value === '') return null
  if (typeof value !== 'string') fail(`${label}必须为文本。`)
  const trimmed = value.trim()
  if (!trimmed) return null
  if (trimmed.length > 128) fail(`${label}长度不能超过 128 个字符。`)
  if (/[\r\n]/.test(trimmed)) fail(`${label}不能包含换行符。`)
  return trimmed
}

function parseBoolean(value: unknown, fallback: boolean, label: string): boolean {
  if (value === undefined) return fallback
  if (typeof value !== 'boolean') fail(`${label}必须为 true 或 false。`)
  return value
}

export function validateRuntimeNetworkConfig(
  raw: unknown,
  base: RuntimeNetworkConfig = DEFAULT_RUNTIME_NETWORK_CONFIG,
): RuntimeNetworkConfig {
  if (!raw || typeof raw !== 'object' || Array.isArray(raw)) fail('网络与服务配置格式无效。')
  const obj = raw as Record<string, unknown>
  const webHost = parseHost(obj.webHost, base.webHost, 'Web 监听地址')
  const webPort = parsePort(obj.webPort, base.webPort, 'Web 前端端口')
  const mcpEnabled = parseBoolean(obj.mcpEnabled, base.mcpEnabled, 'MCP 开关')
  const mcpHost = parseHost(obj.mcpHost, base.mcpHost, 'MCP 监听地址')
  const mcpPort = parsePort(obj.mcpPort, base.mcpPort, 'MCP 服务端口')
  const mcpAuthToken = parseOptionalSecret(obj.mcpAuthToken, base.mcpAuthToken, 'MCP 访问令牌')
  const slavePort = parsePort(obj.slavePort, base.slavePort, '模拟从站端口')
  const lanReadOnly = parseBoolean(obj.lanReadOnly, base.lanReadOnly, '局域网只读开关')
  const lanAdminKey = parseOptionalSecret(obj.lanAdminKey, base.lanAdminKey, '局域网管理口令')

  if (mcpEnabled && webPort === mcpPort) fail('Web 前端端口与 MCP 服务端口不能相同。')
  if (webPort === slavePort) fail('Web 前端端口与模拟从站端口不能相同。')
  if (mcpEnabled && mcpPort === slavePort) fail('MCP 服务端口与模拟从站端口不能相同。')

  return Object.freeze({
    webHost,
    webPort,
    mcpEnabled,
    mcpHost,
    mcpPort,
    mcpAuthToken,
    slavePort,
    lanReadOnly,
    lanAdminKey,
  })
}

export function runtimeConfigPath(dataDir: string): string {
  return join(dataDir, 'runtime-config.json')
}

function loadNetworkConfig(dataDir: string, resetPorts: boolean): RuntimeNetworkConfig {
  const filePath = runtimeConfigPath(dataDir)
  let source: string
  try {
    source = readFileSync(filePath, 'utf8')
  } catch (error) {
    if ((error as NodeJS.ErrnoException).code === 'ENOENT') return { ...DEFAULT_RUNTIME_NETWORK_CONFIG }
    throw new Error('无法读取 runtime-config.json，请检查数据目录的文件权限。')
  }
  let parsed: unknown
  try {
    parsed = JSON.parse(source.replace(/^\uFEFF/, ''))
  } catch {
    // JSON.parse errors can include secrets from the source line.
    throw new Error('runtime-config.json 格式损坏，请在数据目录修复 JSON 文件后重试。')
  }
  if (resetPorts && parsed && typeof parsed === 'object' && !Array.isArray(parsed)) {
    const { webPort, mcpPort, slavePort } = DEFAULT_RUNTIME_NETWORK_CONFIG
    Object.assign(parsed, { webPort, mcpPort, slavePort })
  }
  try {
    return validateRuntimeNetworkConfig(parsed)
  } catch (error) {
    throw new Error(`runtime-config.json 配置无效，请在数据目录修复后重试。${(error as Error).message}`)
  }
}

export function readRuntimeNetworkConfig(dataDir: string): RuntimeNetworkConfig {
  return loadNetworkConfig(dataDir, false)
}

export function restoreDefaultRuntimePorts(dataDir: string): RuntimeNetworkConfig {
  return writeRuntimeNetworkConfig(dataDir, loadNetworkConfig(dataDir, true))
}

export function writeRuntimeNetworkConfig(dataDir: string, next: RuntimeNetworkConfig): RuntimeNetworkConfig {
  const validated = validateRuntimeNetworkConfig(next)
  const filePath = runtimeConfigPath(dataDir)
  mkdirSync(dirname(filePath), { recursive: true })
  const tmpPath = `${filePath}.${process.pid}.${Date.now()}.tmp`
  writeFileSync(tmpPath, JSON.stringify(validated, null, 2) + '\n', 'utf8')
  renameSync(tmpPath, filePath)
  return validated
}

export function listLanAddresses(): string[] {
  const nets = networkInterfaces()
  const out: string[] = []
  for (const list of Object.values(nets)) {
    if (!list) continue
    for (const iface of list) {
      if (iface.family === 'IPv4' && !iface.internal && iface.address) {
        if (!out.includes(iface.address)) out.push(iface.address)
      }
    }
  }
  return out
}

export function isLoopbackAddress(remoteAddress: string | undefined | null): boolean {
  if (!remoteAddress) return false
  const addr = remoteAddress.trim().toLowerCase()
  return addr === '127.0.0.1' || addr === '::1' || addr === '::ffff:127.0.0.1' || addr === 'localhost'
}

export function checkPortAvailable(host: string, port: number): Promise<boolean> {
  return new Promise(resolve => {
    const server = net.createServer()
    server.unref()
    server.once('error', () => resolve(false))
    server.once('listening', () => server.close(() => resolve(true)))
    try { server.listen({ host, port }) } catch { resolve(false) }
  })
}
