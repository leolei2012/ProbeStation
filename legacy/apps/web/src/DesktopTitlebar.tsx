import React, { useEffect, useState } from 'react'

type TauriWin = {
  startDragging?: () => Promise<void>
  minimize?: () => Promise<void>
  toggleMaximize?: () => Promise<void>
  isMaximized?: () => Promise<boolean>
  close?: () => Promise<void>
}

const getWin = (): TauriWin | null => {
  try { return (window as any).__TAURI__?.window?.getCurrentWindow?.() ?? null } catch { return null }
}

export const isTauriDesktop = (): boolean =>
  typeof window !== 'undefined' && Boolean((window as any).__TAURI__?.window || (window as any).__TAURI_INTERNALS__)

export function DesktopTitlebar({
  title,
  subtitle,
  collapsed,
  canBack,
  canForward,
  onBack,
  onForward,
  onSearch,
  onToggleSidebar,
  english = false,
}: {
  title: string
  subtitle?: string | null
  collapsed: boolean
  canBack: boolean
  canForward: boolean
  onBack: () => void
  onForward: () => void
  onSearch: () => void
  onToggleSidebar: () => void
  english?: boolean
}) {
  const desktop = isTauriDesktop()
  const [maxed, setMaxed] = useState(false)

  useEffect(() => {
    const win = getWin()
    if (!win?.isMaximized) return
    let alive = true
    const sync = () => { win.isMaximized?.().then(v => { if (alive) setMaxed(!!v) }).catch(() => {}) }
    sync()
    window.addEventListener('resize', sync)
    return () => { alive = false; window.removeEventListener('resize', sync) }
  }, [])

  const onMouseDown = (e: React.MouseEvent<HTMLElement>) => {
    if (!desktop || e.button !== 0 || (e.target as HTMLElement | null)?.closest('button,input,select,a')) return
    const win = getWin()
    if (!win) return
    if (e.detail === 2) win.toggleMaximize?.().catch(() => {})
    else win.startDragging?.().catch(() => {})
  }

  return (
    <header className="desktop-titlebar" data-tauri-drag-region onMouseDown={onMouseDown}>
      <div className="dt-left">
        <span className="dt-logo" aria-hidden="true">
          <svg viewBox="0 0 24 24" fill="none"><path d="M3.5 13H7.2L9.5 6.8L12.6 17.2L15.4 9.5L17.2 13H20.5" stroke="currentColor" strokeWidth="2.1" strokeLinecap="round" strokeLinejoin="round" /></svg>
        </span>
        <button type="button" className="dt-icon-btn" aria-label={english ? (collapsed ? 'Show sidebar' : 'Hide sidebar') : (collapsed ? '展开侧边栏' : '收起侧边栏')} title={english ? 'Toggle sidebar' : '展开/收起侧边栏'} onClick={onToggleSidebar}>
          <svg viewBox="0 0 16 16" fill="none"><rect x="2" y="2.5" width="12" height="11" rx="2" stroke="currentColor" strokeWidth="1.25" /><path d="M6 2.5v11" stroke="currentColor" strokeWidth="1.25" /></svg>
        </button>
        <button type="button" className="dt-icon-btn" disabled={!canBack} aria-label={english ? 'Back' : '后退'} title={english ? 'Back' : '后退'} onClick={onBack}>
          <svg viewBox="0 0 16 16" fill="none"><path d="M10 3.5L5.5 8 10 12.5" stroke="currentColor" strokeWidth="1.35" strokeLinecap="round" strokeLinejoin="round" /></svg>
        </button>
        <button type="button" className="dt-icon-btn" disabled={!canForward} aria-label={english ? 'Forward' : '前进'} title={english ? 'Forward' : '前进'} onClick={onForward}>
          <svg viewBox="0 0 16 16" fill="none"><path d="M6 3.5L10.5 8 6 12.5" stroke="currentColor" strokeWidth="1.35" strokeLinecap="round" strokeLinejoin="round" /></svg>
        </button>
        <button type="button" className="dt-icon-btn" aria-label={english ? 'Search devices' : '搜索设备'} title={english ? 'Search devices' : '搜索设备'} onClick={onSearch}>
          <svg viewBox="0 0 16 16" fill="none"><circle cx="7.2" cy="7.2" r="4.3" stroke="currentColor" strokeWidth="1.3" /><path d="M10.5 10.5L13.5 13.5" stroke="currentColor" strokeWidth="1.35" strokeLinecap="round" /></svg>
        </button>
      </div>

      <div className="dt-crumb" data-tauri-drag-region>
        <span className="dt-crumb-root">{title}</span>
        {subtitle && <><span className="dt-crumb-sep">/</span><span className="dt-crumb-sub" title={subtitle}>{subtitle}</span></>}
      </div>

      {desktop && (
        <div className="dt-right">
          <div className="dt-win-controls">
            <button type="button" className="dt-win-btn" aria-label={english ? 'Minimize' : '最小化'} onClick={() => { getWin()?.minimize?.().catch(() => {}) }}>
              <svg viewBox="0 0 12 12"><path d="M2 6h8" stroke="currentColor" strokeWidth="1.2" strokeLinecap="round" /></svg>
            </button>
            <button type="button" className="dt-win-btn" aria-label={english ? (maxed ? 'Restore' : 'Maximize') : (maxed ? '还原' : '最大化')} onClick={() => { getWin()?.toggleMaximize?.().catch(() => {}) }}>
              {maxed
                ? <svg viewBox="0 0 12 12" fill="none"><path d="M4 3.5V2.2h5.8V8H8.5" stroke="currentColor" strokeWidth="1.15" /><rect x="2.2" y="4" width="5.8" height="5.8" rx="0.8" stroke="currentColor" strokeWidth="1.15" /></svg>
                : <svg viewBox="0 0 12 12" fill="none"><rect x="2.2" y="2.2" width="7.6" height="7.6" rx="1" stroke="currentColor" strokeWidth="1.2" /></svg>}
            </button>
            <button type="button" className="dt-win-btn dt-win-close" aria-label={english ? 'Hide to tray' : '最小化到托盘'} onClick={() => { getWin()?.close?.().catch(() => {}) }}>
              <svg viewBox="0 0 12 12"><path d="M2.5 2.5l7 7M9.5 2.5l-7 7" stroke="currentColor" strokeWidth="1.25" strokeLinecap="round" /></svg>
            </button>
          </div>
        </div>
      )}
    </header>
  )
}
