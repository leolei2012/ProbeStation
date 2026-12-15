import React, { useRef } from 'react'
import { formatDeltaTime, formatFrequency, type ChannelStats, type TimeRange } from './oscilloscope'
import { PointLabel, type PointLabelData } from './PointLabel'

export function ScopeMinimap({
  bounds,
  view,
  onChange,
  formatLabel,
  english = false,
}: {
  bounds: TimeRange
  view: TimeRange
  onChange: (next: TimeRange) => void
  formatLabel?: (time: number) => string
  english?: boolean
}) {
  const trackRef = useRef<HTMLDivElement>(null)
  const dragRef = useRef<{ startX: number; initStart: number; span: number } | null>(null)
  const total = Math.max(1, bounds.end - bounds.start)
  const span = Math.max(1, Math.min(total, view.end - view.start))
  if (span >= total - 1) return null
  const leftPct = Math.max(0, Math.min(100, ((view.start - bounds.start) / total) * 100))
  const widthPct = Math.max(2.5, Math.min(100 - leftPct, (span / total) * 100))

  const jumpTo = (clientX: number) => {
    const rect = trackRef.current?.getBoundingClientRect()
    if (!rect || rect.width <= 0) return
    const ratio = Math.max(0, Math.min(1, (clientX - rect.left) / rect.width))
    const center = bounds.start + ratio * total
    const nextStart = Math.max(bounds.start, Math.min(bounds.end - span, Math.round(center - span / 2)))
    onChange({ start: nextStart, end: nextStart + span })
  }

  return (
    <div className="scope-minimap" role="group" aria-label={english ? 'Timeline overview' : '时间轴缩略定位'}>
      {formatLabel && <span className="scope-minimap-edge">{formatLabel(bounds.start)}</span>}
      <div
        ref={trackRef}
        className="scope-minimap-track"
        onPointerDown={e => {
          if (e.button !== 0) return
          if ((e.target as HTMLElement).classList.contains('scope-minimap-thumb')) return
          jumpTo(e.clientX)
        }}
      >
        <div
          className="scope-minimap-thumb"
          style={{ left: `${leftPct}%`, width: `${widthPct}%` }}
          title={english ? 'Drag to pan timeline' : '拖动滑块浏览时间轴'}
          onPointerDown={e => {
            if (e.button !== 0) return
            e.stopPropagation()
            e.currentTarget.setPointerCapture(e.pointerId)
            dragRef.current = { startX: e.clientX, initStart: view.start, span }
          }}
          onPointerMove={e => {
            const drag = dragRef.current
            const rect = trackRef.current?.getBoundingClientRect()
            if (!drag || !rect || rect.width <= 0) return
            const dt = ((e.clientX - drag.startX) / rect.width) * total
            const nextStart = Math.max(bounds.start, Math.min(bounds.end - drag.span, Math.round(drag.initStart + dt)))
            onChange({ start: nextStart, end: nextStart + drag.span })
          }}
          onPointerUp={e => {
            if (e.currentTarget.hasPointerCapture(e.pointerId)) e.currentTarget.releasePointerCapture(e.pointerId)
            dragRef.current = null
          }}
          onPointerCancel={() => { dragRef.current = null }}
        />
      </div>
      {formatLabel && <span className="scope-minimap-edge">{formatLabel(bounds.end)}</span>}
    </div>
  )
}

export interface LiveCursorRow {
  id: number
  color: string
  label: PointLabelData
  valA: string
  valB: string
  delta: string
}

export function ScopeCursorStrip({
  timeA,
  timeB,
  rows,
  formatTime,
  onClear,
  english = false,
}: {
  timeA: number
  timeB: number
  rows: LiveCursorRow[]
  formatTime: (t: number) => string
  onClear: () => void
  english?: boolean
}) {
  const dt = timeB - timeA
  return (
    <div className="scope-cursor-strip" role="region" aria-label={english ? 'A/B cursor measurements' : 'A/B 游标测量'}>
      <div className="scope-cursor-head">
        <span className="scope-cursor-badge is-a">A: {formatTime(timeA)}</span>
        <span className="scope-cursor-badge is-b">B: {formatTime(timeB)}</span>
        <span className="scope-cursor-metric"><b>Δt</b> {formatDeltaTime(dt)}</span>
        <span className="scope-cursor-metric"><b>1/Δt</b> {formatFrequency(dt)}</span>
        <span className="scope-cursor-hint">{english ? 'Drag A/B lines' : '可拖动 A/B 线'}</span>
        <div style={{ flex: 1 }} />
        <button type="button" className="btn btn-sm btn-ghost" onClick={onClear}>{english ? 'Close' : '关闭游标'}</button>
      </div>
      {rows.length > 0 && (
        <div className="scope-cursor-rows">
          {rows.map(row => (
            <div key={row.id} className="scope-cursor-item">
              <i style={{ background: row.color }} />
              <span className="scope-cursor-name"><PointLabel label={row.label} /></span>
              <span>A <b>{row.valA}</b></span>
              <span>B <b>{row.valB}</b></span>
              <span className="scope-cursor-delta">ΔY <b>{row.delta}</b></span>
            </div>
          ))}
        </div>
      )}
    </div>
  )
}

export interface ScopeChannelItem {
  id: number
  color: string
  label: PointLabelData
  hidden: boolean
  stats: ChannelStats
  lastText: string
  formatVal: (v: number) => string
}

export function ScopeChannelStrip({
  channels,
  onToggle,
  english = false,
}: {
  channels: ScopeChannelItem[]
  onToggle: (id: number) => void
  english?: boolean
}) {
  if (!channels.length) return null
  return (
    <div className="scope-channel-strip" role="group" aria-label={english ? 'Channels' : '通道统计与开关'}>
      {channels.map(ch => (
        <button
          key={ch.id}
          type="button"
          className={'scope-channel-pill' + (ch.hidden ? ' is-muted' : '')}
          aria-pressed={!ch.hidden}
          onClick={() => onToggle(ch.id)}
        >
          <span className="scope-ch-swatch" style={{ background: ch.color }} />
          <strong className="scope-ch-name"><PointLabel label={ch.label} /></strong>
          <span className="scope-ch-metric"><em>{english ? 'Now' : '当前'}</em><b>{ch.lastText}</b></span>
          <span className="scope-ch-metric"><em>Min</em><b>{Number.isFinite(ch.stats.min) ? ch.formatVal(ch.stats.min) : '—'}</b></span>
          <span className="scope-ch-metric"><em>Max</em><b>{Number.isFinite(ch.stats.max) ? ch.formatVal(ch.stats.max) : '—'}</b></span>
          <span className="scope-ch-metric"><em>P-P</em><b>{Number.isFinite(ch.stats.pp) ? ch.formatVal(ch.stats.pp) : '—'}</b></span>
        </button>
      ))}
    </div>
  )
}
