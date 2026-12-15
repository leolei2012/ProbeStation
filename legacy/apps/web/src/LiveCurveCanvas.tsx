import { memo, useLayoutEffect, useRef } from 'react'
import { downsampleCurve, isolatedCurvePoints, type CurvePoint } from './live-curve'

interface Plot {
  series: ReadonlyArray<{ r: { id: number }; color: string; points: readonly CurvePoint[] }>
  hidden: ReadonlySet<number>
  start: number
  end: number
  low: number
  high: number
  width: number
  height: number
  gapMs: number
  staleByRegisterMs?: ReadonlyMap<number, number>
}

/** The canvas bounds clip the data; the transparent SVG above it owns axes, cursors and input. */
export function drawLiveCurves(ctx: CanvasRenderingContext2D, plot: Plot) {
  const { start, end, low, high, width, height } = plot
  ctx.clearRect(0, 0, width, height)
  if (!(high > low && end > start) || !Number.isFinite(high - low)) return
  const x = (time: number) => (time - start) / (end - start) * width
  const y = (value: number) => (high - value) / (high - low) * height
  ctx.lineWidth = 1.8
  ctx.lineJoin = 'round'

  for (const { r, color, points } of plot.series) {
    if (plot.hidden.has(r.id)) continue
    const maxAge = plot.staleByRegisterMs?.get(r.id) ?? plot.gapMs
    const path = downsampleCurve(points, start, end, width, maxAge)
    ctx.strokeStyle = color
    ctx.beginPath()
    let connected = false
    for (const [time, value] of path) {
      if (value === null) {
        connected = false
        continue
      }
      if (connected) ctx.lineTo(x(time), y(value))
      else ctx.moveTo(x(time), y(value))
      connected = true
    }
    ctx.stroke()

    // Gaps are already explicit even when adjacent retained points are far apart.
    const markers = isolatedCurvePoints(path, Infinity)
    if (!markers.length) continue
    ctx.fillStyle = color
    ctx.beginPath()
    for (const [time, value] of markers) {
      const cx = x(time), cy = y(value)
      ctx.moveTo(cx + 3, cy)
      ctx.arc(cx, cy, 3, 0, 2 * Math.PI)
    }
    ctx.fill()
  }
}

export const LiveCurveCanvas = memo(function LiveCurveCanvas(props: Plot & { left: number; top: number }) {
  const canvas = useRef<HTMLCanvasElement>(null)
  const { left, top, width, height } = props
  useLayoutEffect(() => {
    const node = canvas.current
    const ctx = node?.getContext('2d')
    if (!node || !ctx || width <= 0 || height <= 0) return
    const ratio = window.devicePixelRatio || 1
    const w = Math.round(width * ratio), h = Math.round(height * ratio)
    if (node.width !== w) node.width = w
    if (node.height !== h) node.height = h
    ctx.setTransform(w / width, 0, 0, h / height, 0, 0)
    drawLiveCurves(ctx, props)
  }, [props, width, height])

  return <canvas ref={canvas} aria-hidden="true" style={{ position: 'absolute', pointerEvents: 'none', left, top, width, height }} />
})
