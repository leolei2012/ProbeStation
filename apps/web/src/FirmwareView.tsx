import { useCallback, useEffect, useRef, useState } from 'react'
import { otaWriteTarget } from '../../../packages/core/src/guarded-register-write'

export interface FirmwareDevice {
  id: number
  name: string
  ip: string
  port: number
  mode: string
  transport: string
  serialPath: string | null
  baudRate: number
  parity: string
  stopBits: number
  dataBits: number
  flowControl: string
  slaveId: number
}

function fmtBytes(n: number | null | undefined): string {
  if (n == null || !Number.isFinite(n)) return '—'
  if (n < 1024) return n + ' B'
  const units = ['KB', 'MB', 'GB', 'TB']
  let v = n
  let i = -1
  do { v /= 1024; i++ } while (v >= 1024 && i < units.length - 1)
  return v.toFixed(1) + ' ' + units[i]
}

async function fwRequest(url: string, options?: RequestInit): Promise<any> {
  const r = await fetch(url, options)
  if (!r.ok) {
    let detail = ''
    try { detail = await r.text() } catch { /* ignore */ }
    try {
      const parsed = JSON.parse(detail)
      detail = typeof parsed.error === 'string' ? parsed.error : typeof parsed.message === 'string' ? parsed.message : detail
    } catch { /* plain text */ }
    throw new Error('HTTP ' + r.status + (detail ? ' ' + detail.slice(0, 200) : ''))
  }
  if (r.status === 204) return null
  return r.json()
}

export function FirmwareView({ t, device }: { t: (key: string) => string; device: FirmwareDevice }) {
  const [firmwares, setFirmwares] = useState<any[]>([])
  const [status, setStatus] = useState<any>({ state: 'idle' })
  const [msg, setMsg] = useState('')
  const [busy, setBusy] = useState(false)
  const [statusError, setStatusError] = useState('')
  const fileInput = useRef<HTMLInputElement>(null)
  const upgradeLock = useRef(false)
  const pendingUpgrade = useRef<{ deviceId: number; requestId: string; body: string } | null>(null)

  const refresh = useCallback(async () => {
    try { setFirmwares(await fwRequest('/api/firmwares')) }
    catch (e: any) { setMsg(t('loadFailed') + ': ' + (e?.message ?? '')) }
  }, [t])
  useEffect(() => { void refresh() }, [refresh])

  useEffect(() => {
    let alive = true
    const poll = async () => {
      try {
        const s = await fwRequest('/api/ota/status?device_id=' + device.id)
        if (alive) { setStatus(s); setStatusError('') }
      } catch (e: any) {
        if (alive) setStatusError(e?.message ?? String(e))
      }
    }
    void poll()
    const timer = setInterval(poll, 1000)
    return () => { alive = false; clearInterval(timer) }
  }, [device.id])

  const chinese = t('tabFirmware') === '固件'
  const label = (zh: string, en: string) => chinese ? zh : en

  const onFile = async (e: any) => {
    const file = e.target.files?.[0]
    if (!file) return
    setBusy(true); setMsg('')
    try {
      const buf = await file.arrayBuffer()
      const res = await fetch('/api/firmware/upload?name=' + encodeURIComponent(file.name), { method: 'POST', headers: { 'Content-Type': 'application/octet-stream' }, body: buf })
      if (!res.ok) throw new Error('HTTP ' + res.status)
      await refresh()
      setMsg(t('fwUploaded'))
    } catch (err: any) { setMsg(t('fwUploadErr') + ' ' + (err?.message ?? '')) }
    finally { setBusy(false); e.target.value = '' }
  }

  const submitUpgrade = async (pending: NonNullable<typeof pendingUpgrade.current>) => {
    if (upgradeLock.current) return
    upgradeLock.current = true
    pendingUpgrade.current = pending
    setBusy(true); setMsg('')
    try {
      const response = await fetch('/api/ota/upgrade/bound', { method: 'POST', headers: { 'Content-Type': 'application/json', 'x-probestation-write': '1' }, body: pending.body })
      const result = await response.json()
      if (!response.ok) {
        if (response.status >= 400 && response.status < 500 || result.outcome === 'not-started') pendingUpgrade.current = null
        throw new Error(result.error ?? 'HTTP ' + response.status)
      }
      if (result.task_id !== pending.requestId || result.device_id !== pending.deviceId) throw new Error(label('升级回执与请求不一致。', 'Upgrade receipt does not match the request.'))
      setStatus(await fwRequest('/api/ota/status?device_id=' + pending.deviceId + '&task_id=' + pending.requestId))
      pendingUpgrade.current = null
      setMsg(t('fwStarted'))
    } catch (err: any) {
      setMsg((pendingUpgrade.current ? label('升级请求结果待查：', 'Upgrade request outcome unverified: ') : t('fwUpgradeErr') + ' ') + (err?.message ?? ''))
    }
    finally { setBusy(false); upgradeLock.current = false }
  }

  const upgrade = async (firmware: { id: number; name: string; size: number; crc32: number }) => {
    if (upgradeLock.current) return
    if (!window.confirm(label(`确认使用 ${firmware.name} 升级 ${device.name}？`, `Upgrade ${device.name} with ${firmware.name}?`))) return
    const bytes = crypto.getRandomValues(new Uint8Array(16))
    bytes[6] = (bytes[6] & 15) | 64
    bytes[8] = (bytes[8] & 63) | 128
    const hex = Array.from(bytes, byte => byte.toString(16).padStart(2, '0')).join('')
    const requestId = [hex.slice(0, 8), hex.slice(8, 12), hex.slice(12, 16), hex.slice(16, 20), hex.slice(20)].join('-')
    const body = JSON.stringify({
      request_id: requestId, device_id: device.id, firmware_id: firmware.id, expected_device: otaWriteTarget(device), size: firmware.size, crc32: firmware.crc32 >>> 0,
    })
    await submitUpgrade({ deviceId: device.id, requestId, body })
  }

  const checkUpgrade = async () => {
    const pending = pendingUpgrade.current
    if (!pending || pending.deviceId !== device.id) return
    setBusy(true)
    try {
      const result = await fwRequest('/api/ota/status?device_id=' + pending.deviceId + '&task_id=' + pending.requestId)
      if (result.task_id !== pending.requestId) {
        setMsg(label('尚未查到原请求，请核对服务状态与升级记录。', 'The original request has no receipt yet. Check the service and upgrade record.'))
        return
      }
      pendingUpgrade.current = null
      setStatus(result)
      setMsg('')
    } catch (err: any) { setMsg(err?.message ?? String(err)) }
    finally { setBusy(false) }
  }

  const remove = async (fid: number, name: string) => {
    if (!window.confirm(t('confirmDeleteFirmware').replace('{name}', name))) return
    setBusy(true); setMsg('')
    try { await fwRequest('/api/firmwares/' + fid, { method: 'DELETE' }); await refresh() }
    catch (err: any) { setMsg(t('fwDeleteErr') + ' ' + (err?.message ?? '')) }
    finally { setBusy(false) }
  }

  const state = status.state ?? 'idle'
  const active = ['starting', 'transferring', 'verifying'].includes(state)
  const unverifiedRequest = pendingUpgrade.current?.deviceId === device.id
  const pct = Math.max(0, Math.min(100, Number(status.percent) || 0))
  const stateNames: Record<string, string> = {
    idle: label('等待升级', 'Ready'), starting: label('正在准备', 'Preparing'),
    transferring: label('正在传输', 'Transferring'), verifying: label('正在校验', 'Verifying'),
    done: label('升级完成', 'Completed'), failed: label('升级失败', 'Failed'), aborted: label('已中止', 'Aborted'),
    unknown: label('结果待核实', 'Result unverified'),
  }
  const abort = async () => {
    setBusy(true)
    try {
      await fwRequest('/api/ota/abort', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ device_id: device.id }) })
      setStatus(await fwRequest('/api/ota/status?device_id=' + device.id))
    } catch (e: any) { setMsg(t('operationFailed') + ': ' + (e?.message ?? '')) }
    finally { setBusy(false) }
  }

  return (
    <div className="firmware-dashboard">
      <section className="chart-wrap firmware-status-card">
        <div className="fw-section-head">
          <div>
            <h3>{device.name}</h3>
            <p className="kv">{device.transport.toUpperCase()} · {device.transport === 'rtu' ? device.serialPath : device.ip + ':' + device.port}</p>
          </div>
          <span className={'status-badge' + (state === 'done' ? ' on' : active ? ' is-busy' : '')} role="status">{stateNames[state] || state}</span>
        </div>
        <div className="fw-progress-summary">
          <strong>{pct}<small>%</small></strong>
          <span className="kv">{state === 'idle' ? label('从下方选择固件开始升级', 'Choose firmware below to begin') : `${status.currentBlock ?? 0} / ${status.totalBlocks ?? 0} ${label('数据块', 'blocks')}`}</span>
          {active && <button className="btn danger" disabled={busy || state === 'verifying'} onClick={() => void abort()}>{t('fwAbort')}</button>}
        </div>
        <div className="fw-bar" role="progressbar" aria-label={t('fwState')} aria-valuemin={0} aria-valuemax={100} aria-valuenow={pct}><div style={{ width: pct + '%' }} /></div>
        <div className="fw-stages">{['starting', 'transferring', 'verifying', 'done'].map((step, i) => <span key={step} className={state === step ? 'current' : ''}><b>{i + 1}</b>{[label('准备', 'Prepare'), label('传输', 'Transfer'), label('校验', 'Verify'), label('完成', 'Complete')][i]}</span>)}</div>
        {status.error && <div className="fw-err" role="alert">{status.error}</div>}
        {statusError && <div className="fw-err" role="alert">{label('升级状态暂时无法更新：', 'Status update unavailable: ')}{statusError}</div>}
      </section>
      <section className="chart-wrap firmware-library">
        <div className="fw-section-head">
          <div>
            <h3>{label('固件库', 'Firmware library')} <span className="fw-count">{firmwares.length}</span></h3>
            <p className="kv">{label('上传文件后，可选择固件升级当前设备', 'Upload a file, then upgrade the current device')}</p>
          </div>
          <input ref={fileInput} type="file" hidden onChange={onFile} disabled={busy || active} />
          <button className="btn primary" disabled={busy || active} onClick={() => fileInput.current?.click()}>＋ {t('fwUpload')}</button>
        </div>
        {msg && <div className="fw-feedback" role="status">{msg}</div>}
        {(unverifiedRequest) && (
          <div className="toolbar">
            <button className="btn" disabled={busy} onClick={() => void checkUpgrade()}>{label('查询本次升级', 'Check this upgrade')}</button>
            {!active && state !== 'unknown' && <button className="btn" disabled={busy} onClick={() => { if (pendingUpgrade.current) void submitUpgrade(pendingUpgrade.current) }}>{label('重试原请求', 'Retry original request')}</button>}
          </div>
        )}
        <div className="fw-list">
          {firmwares.length === 0 && <div className="fw-empty"><span aria-hidden="true">⇧</span><strong>{t('firmwareHint')}</strong><p>{label('点击右上方“上传固件”添加第一个文件', 'Use Upload firmware to add your first file')}</p></div>}
          {firmwares.map(f => (
            <div key={f.id} className="fw-item">
              <div className="fw-file-icon" aria-hidden="true">BIN</div>
              <div className="fw-file-info">
                <div className="fw-name" title={f.name}>{f.name}</div>
                <div className="fw-file-meta"><span>{fmtBytes(f.size)}</span><span>{label('版本', 'Version')} {f.version || '—'}</span><code>CRC32 {(f.crc32 >>> 0).toString(16).padStart(8, '0').toUpperCase()}</code></div>
              </div>
              <div className="fw-file-actions">
                <button className="btn primary" disabled={busy || active || unverifiedRequest || state === 'unknown' || !!statusError} onClick={() => void upgrade(f)}>{t('fwUpgrade')}</button>
                <button className="btn danger" disabled={busy || active} aria-label={t('fwDelete') + ' ' + f.name} onClick={() => void remove(f.id, f.name)}>{t('fwDelete')}</button>
              </div>
            </div>
          ))}
        </div>
      </section>
    </div>
  )
}
export default FirmwareView
