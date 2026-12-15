import type { DevicePollStats } from '../../core/src/modbus-schedule.ts'

export interface ReadMeasurements {
  retries: number
  responses: number
  responseMs: number
  busyMs: number
}

interface GroupTotals {
  firstStart: number
  lastStart: number
  polls: number
  successes: number
  retries: number
  responses: number
  responseMs: number
}

/** One accumulator per active device, reset whenever its sampling plan changes.
 * Use monotonic time for observed durations, independent of host clock changes. */
export class PollingMetrics {
  private readonly groups = new Map<number, GroupTotals>()
  private readonly startedAt = performance.now()
  private busyMs = 0

  constructor(readonly planKey: string) {}

  record(groupId: number, start: number, succeeded: boolean, read: ReadMeasurements) {
    let totals = this.groups.get(groupId)
    if (!totals) {
      totals = { firstStart: start, lastStart: start, polls: 0, successes: 0, retries: 0, responses: 0, responseMs: 0 }
      this.groups.set(groupId, totals)
    }
    totals.lastStart = start
    totals.polls++
    if (succeeded) totals.successes++
    totals.retries += read.retries
    totals.responses += read.responses
    totals.responseMs += read.responseMs
    this.busyMs += read.busyMs
  }

  snapshot(): DevicePollStats {
    const groups: DevicePollStats['groups'] = {}
    for (const [id, totals] of this.groups) {
      groups[id] = {
        polls: totals.polls,
        successes: totals.successes,
        retries: totals.retries,
        meanPeriodMs: totals.polls > 1 ? (totals.lastStart - totals.firstStart) / (totals.polls - 1) : null,
        meanResponseMs: totals.responses ? totals.responseMs / totals.responses : null,
      }
    }
    const elapsed = performance.now() - this.startedAt
    return { groups, readLoadPercent: this.groups.size && elapsed > 0 ? Math.min(100, 100 * this.busyMs / elapsed) : null }
  }
}
