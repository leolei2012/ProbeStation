import React, { useEffect, useId, useRef, useState } from 'react'
import { HistoryExportContextChangedError, historyExportRangeLabel, type ExportValueMode, type HistoryExportRequest } from './history-export'
import { HISTORY_XLSX_POINT_LIMIT, HistoryExportLimitError } from '../../../packages/core/src/history-export-policy'
import { HistoryQueryTimeoutError, runHistoryQuery } from './history-query'

type LocalInfo = { supported: boolean; clientIsLocal: boolean; defaultDir: string; dataExportsDir: string }
type LocalPanelComponent = React.ComponentType<{
  request: HistoryExportRequest
  valueMode: ExportValueMode
  defaultDir: string
  dataExportsDir: string
  blocked: boolean
  english?: boolean
  onFallbackWeb: () => void
  onBusyChange?: (busy: boolean) => void
}>

export function HistoryExportModal({ request, t, onClose, onPick, contextCurrent = true, enableLocalExport = false }: {
  request: HistoryExportRequest; t: (key: string) => string; onClose: () => void; onPick: (format: 'csv' | 'xlsx', signal: AbortSignal, valueMode: ExportValueMode) => Promise<void>; contextCurrent?: boolean; enableLocalExport?: boolean
}) {
  const titleId = useId(), hintId = useId(), cancel = useRef<HTMLButtonElement>(null)
  const controller = useRef<AbortController | null>(null)
  const [busy, setBusy] = useState(false), [error, setError] = useState<string | null>(null)
  const [invalidated, setInvalidated] = useState(false), blocked = invalidated || !contextCurrent
  const [localInfo, setLocalInfo] = useState<LocalInfo | null>(null)
  const [LocalPanel, setLocalPanel] = useState<LocalPanelComponent | null>(null)
  const [preferWeb, setPreferWeb] = useState(false)
  const [localBusy, setLocalBusy] = useState(false)
  const [valueMode, setValueMode] = useState<ExportValueMode>(request.valueMode ?? 'raw')
  const english = t('cancel') === 'Cancel'
  const close = () => { controller.current?.abort(); onClose() }
  const download = async (format: 'csv' | 'xlsx') => {
    if (busy || blocked) return
    const current = controller.current = new AbortController()
    setBusy(true); setError(null)
    try {
      await runHistoryQuery(signal => onPick(format, signal, valueMode), current.signal)
      if (!current.signal.aborted) onClose()
    } catch (e) {
      if (!current.signal.aborted) {
        if (e instanceof HistoryExportContextChangedError) setInvalidated(true)
        else setError(e instanceof HistoryExportLimitError ? t('histExportTooLarge').replace('{n}', String(e.limit)) : e instanceof HistoryQueryTimeoutError ? t('histExportTimeout') : e instanceof Error ? e.message : String(e))
      }
    } finally { if (!current.signal.aborted) setBusy(false) }
  }
  useEffect(() => { if (!contextCurrent) { setInvalidated(true); controller.current?.abort(); setBusy(false) } }, [contextCurrent])
  useEffect(() => {
    const previous = document.activeElement as HTMLElement | null
    cancel.current?.focus()
    return () => { controller.current?.abort(); previous?.focus() }
  }, [])
  useEffect(() => {
    if (!enableLocalExport) return
    let active = true
    fetch('/api/export/local/info', { cache: 'no-store' })
      .then(r => (r.ok ? r.json() : null))
      .then(info => {
        if (!active || !info?.supported || !info?.clientIsLocal || !info?.defaultDir) return
        setLocalInfo(info as LocalInfo)
        import('./LocalExportPanel').then(mod => {
          if (active) setLocalPanel(() => mod.LocalExportPanel)
        }).catch(() => {})
      })
      .catch(() => {})
    return () => { active = false }
  }, [enableLocalExport])

  const showLocalPanel = Boolean(enableLocalExport && !preferWeb && localInfo && LocalPanel)

  return <div className="modal-mask">
    <div className="modal" role="dialog" aria-modal="true" aria-labelledby={titleId} aria-describedby={hintId} onKeyDown={e => {
      if (e.key === 'Escape') { e.stopPropagation(); close() }
      if (e.key === 'Tab') {
        const buttons = e.currentTarget.querySelectorAll<HTMLElement>('button:not(:disabled), select:not(:disabled), input:not(:disabled)')
        const first = buttons[0], last = buttons[buttons.length - 1]
        if (e.shiftKey && document.activeElement === first) { e.preventDefault(); last?.focus() }
        else if (!e.shiftKey && document.activeElement === last) { e.preventDefault(); first?.focus() }
      }
    }}>
      <h3 id={titleId}>{t(request.scope === 'viewport' ? 'histExportViewport' : 'histExportFull')}</h3>
      <p className="history-export-range">{historyExportRangeLabel(request)}</p>
      <p>{t('histExportSelected').replace('{n}', String(request.registerIds.length))}</p>
      <label className="local-export-field">
        <span>{english ? 'Values' : '导出数值'}</span>
        <select disabled={busy || localBusy} value={valueMode} onChange={event => setValueMode(event.target.value as ExportValueMode)}>
          <option value="raw">{english ? 'Raw' : '原始值'}</option>
          <option value="physical">{english ? 'Physical with units' : '物理值（含单位）'}</option>
          <option value="both">{english ? 'Raw and physical' : '原始值和物理值'}</option>
        </select>
      </label>
      {valueMode !== 'raw' && <p className="chart-hint">{english
        ? 'Uses the applicable point scale and offset. Hex, binary and unsafe conversions are blank.'
        : '按点位版本的系数与偏移换算。十六进制、二进制或无法精确换算的物理值留空。'}</p>}
      {showLocalPanel && LocalPanel && localInfo ? (
        <>
          <div id={hintId} className="sr-only">
            <p>{t('histExportHint')}</p>
          </div>
          {blocked && <p role="alert">{t('histExportContextChanged')}</p>}
          <LocalPanel
            request={request}
            valueMode={valueMode}
            defaultDir={localInfo.defaultDir}
            dataExportsDir={localInfo.dataExportsDir}
            blocked={blocked}
            english={english}
            onFallbackWeb={() => setPreferWeb(true)}
            onBusyChange={setLocalBusy}
          />
        </>
      ) : (
        <>
          <div id={hintId}>
            <p className="chart-hint">{t('histExportHint')}</p>
            <p className="chart-hint">{valueMode === 'both'
              ? (english ? 'XLSX supports up to 4,095 point versions with four columns each.' : 'XLSX 最多容纳 4,095 个点位版本，每个版本 4 列。')
              : t('histExportCapacityNote').replace('{n}', String(HISTORY_XLSX_POINT_LIMIT))}</p>
            <p className="chart-hint">{t('histExportCancellationNote')}</p>
          </div>
          <p className="chart-hint">{t('histExportDefinitionNote')}</p>
          {blocked && <p role="alert">{t('histExportContextChanged')}</p>}
          {busy && <p role="status">{t('histExportPreparing')}</p>}
          {error && <p className="hist-empty warn" role="alert">{error}</p>}
          <div className="export-options">
            <button type="button" className="btn primary" disabled={busy || blocked} onClick={() => void download('csv')}>{t('exportCsv')}</button>
            <button type="button" className="btn primary" disabled={busy || blocked} onClick={() => void download('xlsx')}>{t('exportXlsx')}</button>
          </div>
          {enableLocalExport && preferWeb && localInfo && (
            <div className="local-export-switch">
              <button type="button" className="link-btn" onClick={() => setPreferWeb(false)}>
                {english ? 'Switch back to unlimited local disk export' : '切回本机直出模式（无行数限制）'}
              </button>
            </div>
          )}
        </>
      )}
      <div className="modal-actions"><button type="button" ref={cancel} className="btn" onClick={close}>{localBusy ? (english ? 'Close' : '关闭窗口') : t('cancel')}</button></div>
    </div>
  </div>
}
