import { timingSafeEqual } from 'node:crypto'
import type { FastifyInstance } from 'fastify'
import {
  checkPortAvailable,
  isLoopbackAddress,
  listLanAddresses,
  readRuntimeNetworkConfig,
  validateRuntimeNetworkConfig,
  writeRuntimeNetworkConfig,
  type RuntimeNetworkConfig,
} from '../../core/src/runtime-config.ts'

function safeEqual(a: string, b: string): boolean {
  const bufA = Buffer.from(a, 'utf8')
  const bufB = Buffer.from(b, 'utf8')
  return bufA.length === bufB.length && timingSafeEqual(bufA, bufB)
}

function readCookie(cookieHeader: string | undefined, name: string): string | null {
  if (!cookieHeader) return null
  for (const part of cookieHeader.split(';')) {
    const idx = part.indexOf('=')
    if (idx < 0) continue
    if (part.slice(0, idx).trim() === name) {
      try { return decodeURIComponent(part.slice(idx + 1).trim()) } catch { return part.slice(idx + 1).trim() }
    }
  }
  return null
}

function requestHasValidAdminKey(req: any, adminKey: string | null): boolean {
  if (!adminKey) return false
  const headerKey = typeof req.headers?.['x-probestation-admin-key'] === 'string' ? req.headers['x-probestation-admin-key'].trim() : ''
  if (headerKey && safeEqual(headerKey, adminKey)) return true
  const cookieKey = readCookie(req.headers?.cookie, 'ps_lan_key')
  return !!cookieKey && safeEqual(cookieKey, adminKey)
}

function sanitizeForClient(config: RuntimeNetworkConfig, isLocal: boolean) {
  return {
    webHost: config.webHost,
    webPort: config.webPort,
    mcpEnabled: config.mcpEnabled,
    mcpHost: config.mcpHost,
    mcpPort: config.mcpPort,
    mcpAuthToken: isLocal ? config.mcpAuthToken : null,
    hasMcpAuthToken: !!config.mcpAuthToken,
    slavePort: config.slavePort,
    lanReadOnly: config.lanReadOnly,
    lanAdminKey: isLocal ? config.lanAdminKey : null,
    hasLanAdminKey: !!config.lanAdminKey,
  }
}

export function registerNetworkSettings(
  app: FastifyInstance,
  options: {
    dataDir: string
    activeConfig: RuntimeNetworkConfig
    onRestartRequested?: (next: RuntimeNetworkConfig) => void
  },
) {
  const { dataDir, activeConfig, onRestartRequested } = options

  // LAN read-only safety guard: localhost always has full access; LAN writes are blocked when lanReadOnly is enabled unless unlocked with lanAdminKey.
  app.addHook('onRequest', async (req: any, reply: any) => {
    const url: string = req.url ?? ''
    if (!url.startsWith('/api/')) return
    if (['GET', 'HEAD', 'OPTIONS'].includes(req.method)) return
    if (url.startsWith('/api/network-settings/unlock')) return
    if (isLoopbackAddress(req.ip)) return
    if (!activeConfig.lanReadOnly) return
    if (requestHasValidAdminKey(req, activeConfig.lanAdminKey)) return
    return reply.code(403).send({
      code: 'LAN_READ_ONLY',
      error: activeConfig.lanAdminKey
        ? '当前处于局域网只读观测模式，请先输入管理员口令解锁或在本机操作。'
        : '当前处于局域网只读观测模式，仅允许查看数据；写入与配置修改请在本机操作。',
    })
  })

  app.get('/api/network-settings', async (req: any) => {
    const local = isLoopbackAddress(req.ip)
    const saved = readRuntimeNetworkConfig(dataDir)
    const restartRequired = (
      saved.webHost !== activeConfig.webHost ||
      saved.webPort !== activeConfig.webPort ||
      saved.mcpEnabled !== activeConfig.mcpEnabled ||
      saved.mcpHost !== activeConfig.mcpHost ||
      saved.mcpPort !== activeConfig.mcpPort ||
      saved.mcpAuthToken !== activeConfig.mcpAuthToken ||
      saved.slavePort !== activeConfig.slavePort ||
      saved.lanReadOnly !== activeConfig.lanReadOnly ||
      saved.lanAdminKey !== activeConfig.lanAdminKey
    )
    return {
      active: sanitizeForClient(activeConfig, local),
      saved: sanitizeForClient(saved, local),
      lanAddresses: listLanAddresses(),
      restartRequired,
      restartSupported: typeof onRestartRequested === 'function',
      dataDir: local ? dataDir : null,
      clientIsLocal: local,
      lanWriteUnlocked: local || !activeConfig.lanReadOnly || requestHasValidAdminKey(req, activeConfig.lanAdminKey),
    }
  })

  app.put('/api/network-settings', async (req: any, reply: any) => {
    if (!isLoopbackAddress(req.ip)) {
      return reply.code(403).send({ error: '网络与端口设置仅允许在本机修改。' })
    }
    try {
      const currentSaved = readRuntimeNetworkConfig(dataDir)
      const next = validateRuntimeNetworkConfig(req.body, currentSaved)
      // Pre-flight check any newly requested port that differs from the currently active ports owned by this process.
      const ownPorts = new Set<number>([activeConfig.webPort, activeConfig.slavePort, ...(activeConfig.mcpEnabled ? [activeConfig.mcpPort] : [])])
      const portsToCheck: Array<{ label: string; host: string; port: number }> = [
        { label: 'Web 前端端口', host: next.webHost, port: next.webPort },
        { label: '模拟从站端口', host: '127.0.0.1', port: next.slavePort },
        ...(next.mcpEnabled ? [{ label: 'MCP 服务端口', host: next.mcpHost, port: next.mcpPort }] : []),
      ]
      for (const item of portsToCheck) {
        if (ownPorts.has(item.port)) continue
        const ok = await checkPortAvailable(item.host, item.port)
        if (!ok) {
          return reply.code(409).send({ error: `${item.label} ${item.port} 已被其他程序占用，请更换端口号后重试。` })
        }
      }
      const saved = writeRuntimeNetworkConfig(dataDir, next)
      const restartRequired = (
        saved.webHost !== activeConfig.webHost ||
        saved.webPort !== activeConfig.webPort ||
        saved.mcpEnabled !== activeConfig.mcpEnabled ||
        saved.mcpHost !== activeConfig.mcpHost ||
        saved.mcpPort !== activeConfig.mcpPort ||
        saved.mcpAuthToken !== activeConfig.mcpAuthToken ||
        saved.slavePort !== activeConfig.slavePort ||
        saved.lanReadOnly !== activeConfig.lanReadOnly ||
        saved.lanAdminKey !== activeConfig.lanAdminKey
      )
      return {
        saved: sanitizeForClient(saved, true),
        restartRequired,
        restartSupported: typeof onRestartRequested === 'function',
        targetUrl: `http://127.0.0.1:${saved.webPort}`,
      }
    } catch (error: any) {
      return reply.code([400, 409].includes(error?.statusCode) ? error.statusCode : 500).send({ error: error?.message ?? '保存网络配置失败。' })
    }
  })

  app.post('/api/network-settings/restart', async (req: any, reply: any) => {
    if (!isLoopbackAddress(req.ip)) {
      return reply.code(403).send({ error: '仅允许在本机重启后台服务。' })
    }
    if (typeof onRestartRequested !== 'function') {
      return reply.code(501).send({ error: '当前运行模式不支持自动重启，请手动重启应用以使新端口生效。' })
    }
    const saved = readRuntimeNetworkConfig(dataDir)
    reply.code(202).send({
      restarting: true,
      targetUrl: `http://127.0.0.1:${saved.webPort}`,
      webPort: saved.webPort,
      mcpPort: saved.mcpPort,
      mcpEnabled: saved.mcpEnabled,
    })
    setTimeout(() => { onRestartRequested(saved) }, 120)
  })

  app.post('/api/network-settings/unlock', async (req: any, reply: any) => {
    if (isLoopbackAddress(req.ip)) return { unlocked: true }
    if (!activeConfig.lanReadOnly) return { unlocked: true }
    const key = typeof (req.body as any)?.key === 'string' ? (req.body as any).key.trim() : ''
    if (!activeConfig.lanAdminKey || !key || !safeEqual(key, activeConfig.lanAdminKey)) {
      return reply.code(403).send({ error: '管理员口令不正确。' })
    }
    reply.header('Set-Cookie', `ps_lan_key=${encodeURIComponent(key)}; Path=/; HttpOnly; SameSite=Strict`)
    return { unlocked: true }
  })
}
