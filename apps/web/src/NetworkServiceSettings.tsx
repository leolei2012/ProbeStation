import React, { useEffect, useState } from 'react'

type BindHost = '127.0.0.1' | '0.0.0.0'

interface ClientNetworkConfig {
  webHost: BindHost
  webPort: number
  mcpEnabled: boolean
  mcpHost: BindHost
  mcpPort: number
  mcpAuthToken: string | null
  hasMcpAuthToken?: boolean
  slavePort: number
  lanReadOnly: boolean
  lanAdminKey: string | null
  hasLanAdminKey?: boolean
}

interface NetworkSettingsPayload {
  active: ClientNetworkConfig
  saved: ClientNetworkConfig
  lanAddresses: string[]
  restartRequired: boolean
  restartSupported: boolean
  dataDir: string | null
  clientIsLocal: boolean
  lanWriteUnlocked: boolean
}

function generateSecret(prefix: string): string {
  const bytes = new Uint8Array(18)
  if (typeof crypto !== 'undefined' && crypto.getRandomValues) crypto.getRandomValues(bytes)
  else for (let i = 0; i < bytes.length; i++) bytes[i] = Math.floor(Math.random() * 256)
  return prefix + Array.from(bytes, b => b.toString(16).padStart(2, '0')).join('')
}

export function NetworkServiceSettings({ english = false }: { english?: boolean }) {
  const txt = (zh: string, en: string) => (english ? en : zh)
  const [data, setData] = useState<NetworkSettingsPayload | null>(null)
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState('')
  const [notice, setNotice] = useState('')
  const [saving, setSaving] = useState(false)
  const [restarting, setRestarting] = useState(false)
  const [copiedKey, setCopiedKey] = useState('')
  const [unlockInput, setUnlockInput] = useState('')
  const [unlocking, setUnlocking] = useState(false)

  // Editable form state
  const [webHost, setWebHost] = useState<BindHost>('0.0.0.0')
  const [webPort, setWebPort] = useState('9090')
  const [mcpEnabled, setMcpEnabled] = useState(true)
  const [mcpHost, setMcpHost] = useState<BindHost>('0.0.0.0')
  const [mcpPort, setMcpPort] = useState('9091')
  const [mcpAuthToken, setMcpAuthToken] = useState('')
  const [slavePort, setSlavePort] = useState('8502')
  const [lanReadOnly, setLanReadOnly] = useState(true)
  const [lanAdminKey, setLanAdminKey] = useState('')

  const hydrate = (payload: NetworkSettingsPayload) => {
    setData(payload)
    const s = payload.saved
    setWebHost(s.webHost)
    setWebPort(String(s.webPort))
    setMcpEnabled(s.mcpEnabled)
    setMcpHost(s.mcpHost)
    setMcpPort(String(s.mcpPort))
    setMcpAuthToken(s.mcpAuthToken ?? '')
    setSlavePort(String(s.slavePort))
    setLanReadOnly(s.lanReadOnly)
    setLanAdminKey(s.lanAdminKey ?? '')
  }

  const load = async () => {
    setLoading(true)
    setError('')
    try {
      const res = await fetch('/api/network-settings')
      const body = await res.json()
      if (!res.ok) throw new Error(body?.error || `HTTP ${res.status}`)
      hydrate(body as NetworkSettingsPayload)
    } catch (e) {
      setError(e instanceof Error ? e.message : txt('读取网络与服务配置失败。', 'Failed to load network settings.'))
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => { void load() }, [])

  const copyText = async (key: string, value: string) => {
    try {
      await navigator.clipboard.writeText(value)
      setCopiedKey(key)
      setTimeout(() => setCopiedKey(prev => (prev === key ? '' : prev)), 2000)
    } catch {
      setError(txt('复制失败，请手动选中复制。', 'Copy failed; please copy manually.'))
    }
  }

  const parsedWebPort = Number(webPort)
  const parsedMcpPort = Number(mcpPort)
  const parsedSlavePort = Number(slavePort)
  const validPort = (n: number) => Number.isInteger(n) && n >= 1024 && n <= 65535
  const localValidationError = !validPort(parsedWebPort)
    ? txt('Web 前端端口必须为 1024–65535 的整数。', 'Web port must be an integer between 1024 and 65535.')
    : mcpEnabled && !validPort(parsedMcpPort)
      ? txt('MCP 服务端口必须为 1024–65535 的整数。', 'MCP port must be an integer between 1024 and 65535.')
      : !validPort(parsedSlavePort)
        ? txt('模拟从站端口必须为 1024–65535 的整数。', 'Built-in slave port must be an integer between 1024 and 65535.')
        : mcpEnabled && parsedWebPort === parsedMcpPort
          ? txt('Web 端口与 MCP 端口不能相同。', 'Web port and MCP port cannot be identical.')
          : parsedWebPort === parsedSlavePort || (mcpEnabled && parsedMcpPort === parsedSlavePort)
            ? txt('模拟从站端口不能与 Web 或 MCP 端口冲突。', 'Slave port cannot conflict with Web or MCP port.')
            : ''

  const saveConfig = async (andRestart: boolean) => {
    if (saving || restarting || localValidationError) return
    setSaving(true)
    setError('')
    setNotice('')
    try {
      const res = await fetch('/api/network-settings', {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          webHost,
          webPort: parsedWebPort,
          mcpEnabled,
          mcpHost,
          mcpPort: parsedMcpPort,
          mcpAuthToken: mcpAuthToken.trim() || null,
          slavePort: parsedSlavePort,
          lanReadOnly,
          lanAdminKey: lanAdminKey.trim() || null,
        }),
      })
      const body = await res.json()
      if (!res.ok) throw new Error(body?.error || `HTTP ${res.status}`)

      if (andRestart && body?.restartSupported) {
        setRestarting(true)
        const targetUrl: string = body.targetUrl || `http://127.0.0.1:${parsedWebPort}`
        const restartRes = await fetch('/api/network-settings/restart', { method: 'POST' })
        if (!restartRes.ok) {
          const rb = await restartRes.json().catch(() => null)
          throw new Error(rb?.error || txt('触发重启失败。', 'Failed to trigger restart.'))
        }
        setNotice(txt(`配置已保存，正在重启服务并切换到 ${targetUrl}…`, `Saved. Restarting service and switching to ${targetUrl}…`))
        // Poll target URL health up to ~15s, then navigate to the new port.
        let ready = false
        for (let i = 0; i < 30; i++) {
          await new Promise(r => setTimeout(r, 500))
          try {
            const probe = await fetch(`${targetUrl}/health`, { mode: 'no-cors' })
            if (probe) { ready = true; break }
          } catch { /* Still restarting */ }
        }
        window.location.href = targetUrl
        if (!ready) setRestarting(false)
        return
      }

      setNotice(
        body?.restartRequired
          ? txt('配置已保存；重启应用后新端口与网络设置将生效。', 'Saved. Restart the app for the new ports and network settings to take effect.')
          : txt('网络与服务配置已保存。', 'Network settings saved.'),
      )
      await load()
    } catch (e) {
      setError(e instanceof Error ? e.message : txt('保存失败。', 'Save failed.'))
      setRestarting(false)
    } finally {
      setSaving(false)
    }
  }

  const unlockLan = async () => {
    if (!unlockInput.trim() || unlocking) return
    setUnlocking(true)
    setError('')
    try {
      const res = await fetch('/api/network-settings/unlock', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ key: unlockInput.trim() }),
      })
      const body = await res.json()
      if (!res.ok) throw new Error(body?.error || `HTTP ${res.status}`)
      setUnlockInput('')
      setNotice(txt('已解锁当前浏览器的控制权限。', 'Control access unlocked for this browser.'))
      await load()
    } catch (e) {
      setError(e instanceof Error ? e.message : txt('解锁失败。', 'Unlock failed.'))
    } finally {
      setUnlocking(false)
    }
  }

  if (loading) return <p className="chart-hint" role="status">{txt('正在读取网络与服务配置…', 'Loading network settings…')}</p>
  if (!data) return <div className="write-msg error" role="alert">{error || txt('无法读取网络配置。', 'Unable to load network settings.')}</div>

  const lanIp = data.lanAddresses[0] ?? '127.0.0.1'
  const activeWebPort = data.active.webPort
  const activeMcpPort = data.active.mcpPort
  const mcpUrl = `http://${data.active.mcpHost === '0.0.0.0' ? lanIp : '127.0.0.1'}:${activeMcpPort}/mcp`
  const mcpSnippet = JSON.stringify({
    mcpServers: {
      probestation: {
        url: mcpUrl,
        ...(data.active.mcpAuthToken ? { headers: { Authorization: `Bearer ${data.active.mcpAuthToken}` } } : {}),
      },
    },
  }, null, 2)

  return (
    <div className="net-settings">
      {!data.clientIsLocal && (
        <div className="net-card">
          <div className="net-card-title">{txt('局域网访问权限', 'LAN Access')}</div>
          <p className="chart-hint" style={{ margin: 0 }}>
            {data.lanWriteUnlocked
              ? txt('当前浏览器已拥有控制权限（端口与网络设置仍仅限本机修改）。', 'This browser has control access (port settings remain localhost-only).')
              : txt('当前处于局域网只读观测模式，仅可查看数据与曲线。', 'LAN read-only mode is active; observation only.')}
          </p>
          {!data.lanWriteUnlocked && data.active.hasLanAdminKey && (
            <div className="net-inline-row" style={{ marginTop: 8 }}>
              <input
                type="password"
                className="hist-input"
                placeholder={txt('输入管理员口令解锁控制权限', 'Enter admin PIN to unlock')}
                value={unlockInput}
                onChange={e => setUnlockInput(e.target.value)}
              />
              <button type="button" className="btn btn-sm primary" disabled={unlocking || !unlockInput.trim()} onClick={() => void unlockLan()}>
                {unlocking ? '…' : txt('解锁', 'Unlock')}
              </button>
            </div>
          )}
        </div>
      )}

      <div className="net-card">
        <div className="net-card-title">{txt('局域网访问地址（同网段浏览器直接打开）', 'LAN Access URLs')}</div>
        <div className="net-url-list">
          <div className="net-url-row">
            <span className="net-url-tag">Web</span>
            <code>http://127.0.0.1:{activeWebPort}</code>
            <button type="button" className="btn btn-sm btn-ghost" onClick={() => void copyText('local-web', `http://127.0.0.1:${activeWebPort}`)}>
              {copiedKey === 'local-web' ? txt('已复制', 'Copied') : txt('复制', 'Copy')}
            </button>
          </div>
          {data.active.webHost === '0.0.0.0' && data.lanAddresses.map(ip => {
            const url = `http://${ip}:${activeWebPort}`
            return (
              <div key={ip} className="net-url-row">
                <span className="net-url-tag is-lan">LAN</span>
                <code>{url}</code>
                <button type="button" className="btn btn-sm btn-ghost" onClick={() => void copyText('lan-' + ip, url)}>
                  {copiedKey === 'lan-' + ip ? txt('已复制', 'Copied') : txt('复制', 'Copy')}
                </button>
              </div>
            )
          })}
          {data.active.mcpEnabled && (
            <div className="net-url-row">
              <span className="net-url-tag is-mcp">MCP</span>
              <code>{mcpUrl}</code>
              <button type="button" className="btn btn-sm btn-ghost" onClick={() => void copyText('mcp-url', mcpUrl)}>
                {copiedKey === 'mcp-url' ? txt('已复制', 'Copied') : txt('复制', 'Copy')}
              </button>
              <button type="button" className="btn btn-sm" onClick={() => void copyText('mcp-json', mcpSnippet)}>
                {copiedKey === 'mcp-json' ? txt('已复制 JSON', 'JSON Copied') : txt('复制 MCP 配置', 'Copy MCP JSON')}
              </button>
            </div>
          )}
        </div>
        {data.dataDir && (
          <div className="net-datadir">
            <span>{txt('数据目录：', 'Data dir: ')}</span>
            <code>{data.dataDir}</code>
          </div>
        )}
      </div>

      <fieldset className="net-card" disabled={!data.clientIsLocal || saving || restarting} style={{ border: '1px solid var(--border-1)' }}>
        <div className="net-card-title">{txt('Web 前端面板与局域网共享', 'Web UI & LAN Sharing')}</div>
        <div className="net-form-grid">
          <label className="net-field">
            <span>{txt('Web 前端端口', 'Web UI Port')}</span>
            <input type="number" min={1024} max={65535} step={1} value={webPort} onChange={e => setWebPort(e.target.value)} />
          </label>
          <label className="net-field">
            <span>{txt('监听范围', 'Bind Scope')}</span>
            <select value={webHost} onChange={e => setWebHost(e.target.value as BindHost)}>
              <option value="0.0.0.0">{txt('局域网共享 (0.0.0.0)', 'LAN Shared (0.0.0.0)')}</option>
              <option value="127.0.0.1">{txt('仅本机访问 (127.0.0.1)', 'Localhost Only (127.0.0.1)')}</option>
            </select>
          </label>
        </div>
        <label className="checkbox-row" style={{ marginTop: 8 }}>
          <input type="checkbox" checked={lanReadOnly} onChange={e => setLanReadOnly(e.target.checked)} />
          <span>{txt('局域网浏览器默认只读观测（防止误写寄存器或改动点表；本机始终全权限）', 'LAN browsers read-only by default (localhost always has full control)')}</span>
        </label>
        {lanReadOnly && (
          <div className="net-inline-row" style={{ marginTop: 8 }}>
            <label className="net-field" style={{ flex: 1 }}>
              <span>{txt('局域网管理员解锁口令（可选，留空则局域网纯只读）', 'LAN admin unlock PIN (optional)')}</span>
              <input value={lanAdminKey} placeholder={txt('例如：4–16 位数字或口令', 'Optional PIN')} onChange={e => setLanAdminKey(e.target.value)} />
            </label>
          </div>
        )}
      </fieldset>

      <fieldset className="net-card" disabled={!data.clientIsLocal || saving || restarting} style={{ border: '1px solid var(--border-1)' }}>
        <div className="net-card-title">{txt('MCP 服务器（供 AI 工具接入）', 'MCP Server')}</div>
        <label className="checkbox-row" style={{ marginBottom: 8 }}>
          <input type="checkbox" checked={mcpEnabled} onChange={e => setMcpEnabled(e.target.checked)} />
          <span>{txt('启用内置 MCP 服务器（Streamable HTTP）', 'Enable built-in MCP server (Streamable HTTP)')}</span>
        </label>
        {mcpEnabled && (
          <>
            <div className="net-form-grid">
              <label className="net-field">
                <span>{txt('MCP 端口', 'MCP Port')}</span>
                <input type="number" min={1024} max={65535} step={1} value={mcpPort} onChange={e => setMcpPort(e.target.value)} />
              </label>
              <label className="net-field">
                <span>{txt('MCP 监听范围', 'MCP Bind Scope')}</span>
                <select value={mcpHost} onChange={e => setMcpHost(e.target.value as BindHost)}>
                  <option value="0.0.0.0">{txt('局域网共享 (0.0.0.0)', 'LAN Shared (0.0.0.0)')}</option>
                  <option value="127.0.0.1">{txt('仅本机访问 (127.0.0.1)', 'Localhost Only (127.0.0.1)')}</option>
                </select>
              </label>
            </div>
            <div className="net-inline-row" style={{ marginTop: 8, alignItems: 'flex-end' }}>
              <label className="net-field" style={{ flex: 1 }}>
                <span>{txt('MCP Bearer 访问令牌（可选，局域网共享时建议启用）', 'MCP Bearer Token (optional, recommended for LAN)')}</span>
                <input value={mcpAuthToken} placeholder={txt('留空表示免令牌直接访问', 'Leave blank for no auth token')} onChange={e => setMcpAuthToken(e.target.value)} />
              </label>
              <button type="button" className="btn btn-sm" onClick={() => setMcpAuthToken(generateSecret('ps_mcp_'))}>{txt('随机生成', 'Generate')}</button>
              {mcpAuthToken && <button type="button" className="btn btn-sm btn-ghost" onClick={() => setMcpAuthToken('')}>{txt('清空', 'Clear')}</button>}
            </div>
          </>
        )}
      </fieldset>

      <fieldset className="net-card" disabled={!data.clientIsLocal || saving || restarting} style={{ border: '1px solid var(--border-1)' }}>
        <div className="net-card-title">{txt('内置模拟从站', 'Built-in Simulator Slave')}</div>
        <label className="net-field" style={{ maxWidth: 220 }}>
          <span>{txt('模拟从站 TCP 端口', 'Simulator Slave Port')}</span>
          <input type="number" min={1024} max={65535} step={1} value={slavePort} onChange={e => setSlavePort(e.target.value)} />
        </label>
      </fieldset>

      {localValidationError && <div className="write-msg error" role="alert">{localValidationError}</div>}
      {error && <div className="write-msg error" role="alert">{error}</div>}
      {notice && <div className="write-msg ok" role="status">{notice}</div>}

      {data.clientIsLocal && (
        <div className="net-actions">
          <button type="button" className="btn" disabled={saving || restarting || !!localValidationError} onClick={() => void saveConfig(false)}>
            {saving && !restarting ? txt('保存中…', 'Saving…') : txt('保存配置', 'Save Settings')}
          </button>
          {data.restartSupported && (
            <button type="button" className="btn primary" disabled={saving || restarting || !!localValidationError} onClick={() => void saveConfig(true)}>
              {restarting ? txt('正在重启并跳转…', 'Restarting…') : txt('保存并重启服务', 'Save & Restart Service')}
            </button>
          )}
        </div>
      )}
    </div>
  )
}
