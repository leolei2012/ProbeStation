import React, { useEffect, useState } from 'react'

type TauriWindowApi = {
  startDragging?: () => Promise<void>
  minimize?: () => Promise<void>
  toggleMaximize?: () => Promise<void>
  isMaximized?: () => Promise<boolean>
  close?: () => Promise<void>
}

function getTauriWindow(): TauriWindowApi | null {
  if (typeof window === 'undefined') return null
  const g = window as any
  try {
    if (g.__TAURI__?.window?.getCurrentWindow) return g.__TAURI__.window.getCurrentWindow() as TauriWindowApi
  } catch { /* ignore */ }
  return null
}

export function isTauriDesktop(): boolean {
  if (typeof window === 'undefined') return false
  const g = window as any
  return Boolean(g.__TAURI__?.window || g.__TAURI_INTERNALS__)
}

export interface DesktopTitlebarProps {
  title: string
  subtitle?: string | null
  collapsed: boolean
  onToggleSidebar: () => void
  theme: 'light' | 'dark'
  onToggleTheme: () => void
  onOpenSettings: () => void
  english?: boolean
}

export function DesktopTitlebar({
  title,
  subtitle,
  collapsed,
  onToggleSidebar,
  theme,
  onToggleTheme,
  onOpenSettings,
  english = false,
}: DesktopTitlebarProps) {
  const [maximized, setMaximized] = useState(false)

  useEffect(() => {
    const win = getTauriWindow()
    if (!win?.isMaximized) return
    let active = true
    const sync = () => {
      win.isMaximized?.().then(v => { if (active) setMaximized(Boolean(v)) }).catch(() => {})
    }
    sync()
    window.addEventListener('resize', sync)
    return () => { active = false; window.removeEventListener('resize', sync) }
  }, [])

  if (!isTauriDesktop()) return null

  const onBarMouseDown = (e: React.MouseEvent<HTMLElement>) => {
    if (e.button !== 0) return
    if ((e.target as HTMLElement | null)?.closest('button, input, select, a')) return
    const win = getTauriWindow()
    if (!win) return
    if (e.detail === 2) {
      win.toggleMaximize?.().catch(() => {})
    } else {
      win.startDragging?.().catch(() => {})
    }
  }

  return (
    <header className="desktop-titlebar" data-tauri-drag-region onMouseDown={onBarMouseDown}>
      <div className="dt-left">
        <span className="dt-logo" aria-hidden="true">
          <svg viewBox="0 0 24 24" fill="none">
            <path d="M3.5 13H7.2L9.5 6.8L12.6 17.2L15.4 9.5L17.2 13H20.5" stroke="currentColor" strokeWidth="2.1" strokeLinecap="round" strokeLinejoin="round" />
          </svg>
        </span>
        <button
          type="button"
          className="dt-icon-btn"
          aria-label={english ? (collapsed ? 'Show sidebar' : 'Hide sidebar') : (collapsed ? '展开侧边栏' : '收起侧边栏')}
          title={english ? (collapsed ? 'Show sidebar' : 'Hide sidebar') : (collapsed ? '展开侧边栏' : '收起侧边栏')}
          onClick={onToggleSidebar}
        >
          <svg viewBox="0 0 16 16" fill="none">
            <rect x="2" y="2.5" width="12" height="11" rx="2" stroke="currentColor" strokeWidth="1.25" />
            <path d="M6 2.5v11" stroke="currentColor" strokeWidth="1.25" />
          </svg>
        </button>
      </div>

      <div className="dt-center" data-tauri-drag-region>
        <span className="dt-crumb-root">{title}</span>
        {subtitle && (
          <>
            <span className="dt-crumb-sep">/</span>
            <span className="dt-crumb-sub" title={subtitle}>{subtitle}</span>
          </>
        )}
      </div>

      <div className="dt-right">
        <button
          type="button"
          className="dt-icon-btn"
          aria-label={english ? 'Toggle theme' : '切换明暗主题'}
          title={english ? 'Toggle theme' : '切换明暗主题'}
          onClick={onToggleTheme}
        >
          {theme === 'dark' ? (
            <svg viewBox="0 0 16 16" fill="none">
              <circle cx="8" cy="8" r="3" stroke="currentColor" strokeWidth="1.3" />
              <path d="M8 2v1.4M8 12.6V14M2 8h1.4M12.6 8H14M3.8 3.8l1 1M11.2 11.2l1 1M12.2 3.8l-1 1M4.8 11.2l-1 1" stroke="currentColor" strokeWidth="1.25" strokeLinecap="round" />
            </svg>
          ) : (
            <svg viewBox="0 0 16 16" fill="none">
              <path d="M12.8 9.8A5.2 5.2 0 0 1 6.2 3.2a5.2 5.2 0 1 0 6.6 6.6Z" stroke="currentColor" strokeWidth="1.3" strokeLinejoin="round" />
            </svg>
          )}
        </button>
        <button
          type="button"
          className="dt-icon-btn"
          aria-label={english ? 'Settings' : '设置'}
          title={english ? 'Settings' : '设置'}
          onClick={onOpenSettings}
        >
          <svg viewBox="0 0 16 16" fill="none">
            <circle cx="8" cy="8" r="2.2" stroke="currentColor" strokeWidth="1.25" />
            <path d="M8 2.2v1.3M8 12.5v1.3M2.2 8h1.3M12.5 8h1.3M3.9 3.9l.9.9M11.2 11.2l.9.9M12.1 3.9l-.9.9M4.8 11.2l-.9.9" stroke="currentColor" strokeWidth="1.2" strokeLinecap="round" />
          </svg>
        </button>
        <span className="dt-divider" aria-hidden="true" />
        <div className="dt-win-controls">
          <button
            type="button"
            className="dt-win-btn"
            aria-label={english ? 'Minimize' : '最小化'}
            title={english ? 'Minimize' : '最小化'}
            onClick={() => { getTauriWindow()?.minimize?.().catch(() => {}) }}
          >
            <svg viewBox="0 0 12 12"><path d="M2 6h8" stroke="currentColor" strokeWidth="1.2" strokeLinecap="round" /></svg>
          </button>
          <button
            type="button"
            className="dt-win-btn"
            aria-label={english ? (maximized ? 'Restore' : 'Maximize') : (maximized ? '还原' : '最大化')}
            title={english ? (maximized ? 'Restore' : 'Maximize') : (maximized ? '还原' : '最大化')}
            onClick={() => { getTauriWindow()?.toggleMaximize?.().catch(() => {}) }}
          >
            {maximized ? (
              <svg viewBox="0 0 12 12" fill="none">
                <path d="M4 3.5V2.2h5.8V8H8.5" stroke="currentColor" strokeWidth="1.15" />
                <rect x="2.2" y="4" width="5.8" height="5.8" rx="0.8" stroke="currentColor" strokeWidth="1.15" />
              </svg>
            ) : (
              <svg viewBox="0 0 12 12" fill="none">
                <rect x="2.2" y="2.2" width="7.6" height="7.6" rx="1" stroke="currentColor" strokeWidth="1.2" />
              </svg>
            )}
          </button>
          <button
            type="button"
            className="dt-win-btn dt-win-close"
            aria-label={english ? 'Hide to tray' : '最小化到托盘'}
            title={english ? 'Hide to tray' : '最小化到托盘'}
            onClick={() => { getTauriWindow()?.close?.().catch(() => {}) }}
          >
            <svg viewBox="0 0 12 12"><path d="M2.5 2.5l7 7M9.5 2.5l-7 7" stroke="currentColor" strokeWidth="1.25" strokeLinecap="round" /></svg>
          </button>
        </div>
      </div>
    </header>
  )
}
