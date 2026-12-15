import { decodeHistoricalSampleAt, versionApplies, type VersionedPoint } from '../../core/src/history-integrity.ts'

type Definition = VersionedPoint & { id?: number; versionId?: number }

/** Automated consumers receive numeric values only when identity and quality are verified. */
export function assistantHistoryPoints(reg: Definition, rows: any[], base: any[], versions: readonly Definition[] = [reg]) {
  const byTime = new Map<number, any[]>()
  for (const row of rows) {
    if (!Number.isFinite(row.timestampMs)) continue
    if (!byTime.has(row.timestampMs)) byTime.set(row.timestampMs, [])
    byTime.get(row.timestampMs)!.push(row)
  }
  // If a timestamp contains both attributed and legacy rows, report only the selected
  // source's base row. Never relabel a NULL base row with another row's verified value.
  return base.flatMap(p => {
    const point = versions.find(version => versionApplies(version, p.timestampMs))
    const words = byTime.get(p.timestampMs) ?? []
    if (point?.slaveId !== undefined) {
      const attributed = words.some(row => row.address === point.startAddress && row.slaveId === point.slaveId)
      if (attributed ? p.slaveId !== point.slaveId : p.slaveId != null) return []
    }
    const result = point && decodeHistoricalSampleAt(point, p.timestampMs, words)
    return [{
      ts: p.ts, timestampMs: p.timestampMs, batchId: p.batchId ?? null, slaveId: p.slaveId ?? null, quality: p.quality,
      rawValue: p.rawValue, rawWords: result?.words ?? [p.rawValue], registerId: point?.id ?? null, versionId: point?.versionId ?? null,
      value: result?.automaticEligible ? result.value : null,
      compatibilityValue: result?.verification === 'unverified' ? result.value : null,
      verification: result?.verification ?? 'unknown', automaticEligible: result?.automaticEligible ?? false,
      reason: result?.reason ?? 'no-active-point-version',
    }]
  })
}
