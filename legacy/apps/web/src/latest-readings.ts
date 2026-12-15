import { sourceKey } from '../../../packages/core/src/sample-source'
import type { Sample } from './observation'

type Snapshot = Record<string, Sample>
type IncomingPoint = Sample & { objectId: number; area: string; address: number }
const empty: Snapshot = Object.freeze({})

/** A frame replaces only the affected devices. Keep snapshots immutable for React
 * and frozen readings, and only build a combined view when the overview asks. */
export class LatestReadings {
  private devices = new Map<number, Snapshot>()
  private listeners = new Set<() => void>()
  private combined: Snapshot | undefined
  private refresh: ReturnType<typeof setTimeout> | undefined
  private overviewListeners = new Set<() => void>()

  snapshot = (id: number | null) => {
    if (id !== null) return this.devices.get(id) ?? empty
    return this.combined ??= Object.assign({}, ...this.devices.values())
  }

  subscribe = (id: number | null, listener: () => void) => {
    const set = id === null ? this.overviewListeners : this.listeners
    set.add(listener)
    return () => {
      set.delete(listener)
      if (!this.overviewListeners.size) {
        clearTimeout(this.refresh)
        this.refresh = undefined
      }
    }
  }

  private publish() {
    this.combined = undefined
    for (const notify of this.listeners) notify()
    if (this.overviewListeners.size && !this.refresh) {
      this.refresh = setTimeout(() => {
        this.refresh = undefined
        for (const notify of this.overviewListeners) notify()
      }, 500)
    }
  }

  replace(data: Snapshot) {
    const devices = new Map<number, Snapshot>()
    for (const [key, value] of Object.entries(data)) {
      const id = Number(key.split(':', 1)[0])
      if (!Number.isSafeInteger(id)) continue
      let next = devices.get(id)
      if (!next) { next = {}; devices.set(id, next) }
      next[key] = value
    }
    this.devices = devices
    this.publish()
  }

  replaceDevice(id: number, data: Snapshot) {
    const next: Snapshot = {}
    for (const [key, value] of Object.entries(data)) next[id + ':' + key] = value
    this.devices.set(id, next)
    this.publish()
  }

  append(points: IncomingPoint[]) {
    const updated = new Set<number>()
    for (const p of points) {
      if (!p?.area || !Number.isSafeInteger(p.objectId)) continue
      const { objectId, address, area, rawValue, quality, timestamp, timestampMs, batchId } = p
      if (!updated.has(objectId)) {
        this.devices.set(objectId, { ...this.devices.get(objectId) })
        updated.add(objectId)
      }
      const next = this.devices.get(objectId)!
      const slaveId = p.slaveId ?? null
      next[sourceKey(objectId, area, address, slaveId)] = { rawValue, quality, timestamp, timestampMs, batchId, slaveId }
      delete next[objectId + ':' + area + ':' + address]
    }
    if (updated.size) this.publish()
  }
}
