export type ExportClock = 'beijing' | 'local'
export type ExportPreset = 'hour' | 'six' | 'day' | 'today' | 'yesterday' | 'week'

export function exportDateInput(ms: number, zone: ExportClock) {
  if (!Number.isFinite(ms)) return ''
  const east = zone === 'beijing' ? 480 : -new Date(ms).getTimezoneOffset()
  return new Date(ms + east * 60_000).toISOString().slice(0, -1)
}

/** HTML datetime-local strips trailing zero seconds. Never round the stored epoch. */
export function parseExportDate(input: string, zone: ExportClock) {
  if (!/^\d{4}-\d\d-\d\dT\d\d:\d\d(?::\d\d(?:\.\d{1,3})?)?$/.test(input)) return NaN
  const ms = Date.parse(input + (zone === 'beijing' ? '+08:00' : ''))
  if (!Number.isFinite(ms) || exportDateInput(ms, zone).slice(0, input.length) !== input) return NaN
  return ms
}

export function exportPreset(preset: ExportPreset, zone: ExportClock, now = Date.now()) {
  if (preset === 'today' || preset === 'yesterday') {
    const midnight = parseExportDate(exportDateInput(now, zone).slice(0, 10) + 'T00:00', zone)
    if (preset === 'today') return { startMs: midnight, endMs: now }
    const previous = parseExportDate(exportDateInput(midnight - 1, zone).slice(0, 10) + 'T00:00', zone)
    return { startMs: previous, endMs: midnight }
  }
  return { startMs: now - { hour: 1, six: 6, day: 24, week: 168 }[preset] * 3_600_000, endMs: now }
}
