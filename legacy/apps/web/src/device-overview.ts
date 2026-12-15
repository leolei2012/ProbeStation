import { alarmMatches, type AlarmRule } from '../../../packages/core/src/alarm'
import { formatRegisterValue, isBinType, isHexType, parseEnum, registerWidth } from '../../../packages/core/src/codec'
import { areaForFunction, type ModbusFunctionCode } from '../../../packages/core/src/protocol'
import { configuredSourceSample } from '../../../packages/core/src/sample-source'
import { readAlarmValue } from './alarm-value'
import type { DashboardGroup, DashboardRegister } from './dashboard-model'
import { groupStaleAfterMs, sampleTime, staleAfterMs, type Sample } from './observation'
import { physicalValue } from './physical-value'

export interface OverviewDevice {
  id: number
  name: string
  mode: string
  transport: string
  ip: string
  port: number
  serialPath: string | null
  slaveId: number
  isActive: number
  pollIntervalMs: number
  timeoutMs: number
  pollMode?: string | null
}

type Group = Omit<DashboardGroup, 'registers'> & { objectId: number }

export interface OverviewMetadata {
  groups: Group[]
  registers: DashboardRegister[]
  rules: AlarmRule[]
}

export interface OverviewPoint {
  key: string
  name: string
  reg: DashboardRegister
  group: Group
  rules: AlarmRule[]
  slaveId: number
  staleMs: number
  width: number
}

export interface DevicePlan {
  device: OverviewDevice
  groups: Group[]
  points: OverviewPoint[]
  unavailableRules: number
}

function indexBy<T>(rows: T[], key: (row: T) => number) {
  const byId = new Map<number, T[]>()
  for (const row of rows) {
    const id = key(row)
    const bucket = byId.get(id)
    if (bucket) bucket.push(row)
    else byId.set(id, [row])
  }
  return byId
}

/** Index once per configuration change. Covered continuation words are not independent points. */
export function overviewPlans(devices: readonly OverviewDevice[], data: OverviewMetadata): DevicePlan[] {
  const groupsByDevice = indexBy(data.groups, g => g.objectId)
  const registersByGroup = indexBy(data.registers, r => r.groupId)
  const rulesByRegister = indexBy(data.rules, r => r.registerId)
  return devices.map(device => {
    const groups = groupsByDevice.get(device.id) ?? []
    const base = staleAfterMs(device.pollIntervalMs, device.timeoutMs, groups, device)
    const points: OverviewPoint[] = []
    let unavailableRules = 0
    for (const group of groups) {
      const slaveId = device.mode === 'slave' ? device.slaveId : group.slaveId
      const staleMs = groupStaleAfterMs(base, group, device)
      let nextAddress = group.startAddress
      for (const reg of registersByGroup.get(group.id) ?? []) {
        const rules = rulesByRegister.get(reg.id) ?? []
        const width = registerWidth(reg.dataType)
        if (reg.objectId !== device.id || reg.functionCode !== group.functionCode || reg.startAddress < nextAddress ||
          reg.startAddress + width > group.startAddress + group.quantity) {
          unavailableRules += rules.length
          continue
        }
        nextAddress = reg.startAddress + width
        const key = [group.id, slaveId, group.functionCode, reg.startAddress, reg.id].join(':')
        const name = reg.alias?.trim() || '0x' + reg.startAddress.toString(16).toUpperCase().padStart(4, '0')
        points.push({ key, name, reg, group, rules, slaveId, staleMs, width })
      }
    }
    return { device, groups, points, unavailableRules }
  })
}

export function overviewSelection(plan: DevicePlan, saved: unknown): Set<string> {
  if (Array.isArray(saved) && saved.every(k => typeof k === 'string')) {
    const keys = new Set(plan.points.map(p => p.key))
    return new Set(saved.filter(k => keys.has(k)))
  }
  const active = plan.points.filter(p => p.group.isActive)
  return new Set((active.length ? active : plan.points).slice(0, 3).map(p => p.key))
}

export interface OverviewReading {
  point: OverviewPoint
  value: string | null
  unit: string
  label: string | null
  active: boolean
}

/** All configured rules participate, including those outside the key-point selection. */
export function overviewReadings(plan: DevicePlan, selected: ReadonlySet<string>, latest: Record<string, Sample>, errors: Record<number, string>, now: number) {
  const { device, points } = plan
  const activeGroups = plan.groups.filter(g => device.isActive && g.isActive)
  const faults = activeGroups.filter(g => errors[g.id])
  let unknownRules = plan.unavailableRules
  const alarms: string[] = []
  const readings: OverviewReading[] = []
  let newest: number | null = null
  let invalidPoints = 0
  for (const point of points) {
    const { group, reg, rules, slaveId, width, staleMs } = point
    const area = areaForFunction(group.functionCode as ModbusFunctionCode)
    const samples = Array.from({ length: width }, (_, i) =>
      configuredSourceSample(latest, device.id, area, reg.startAddress + i, slaveId))
    const paused = !device.isActive || !group.isActive
    const raw = readAlarmValue(reg.dataType, samples, now, staleMs, paused, !!errors[group.id])
    if (!paused) {
      if (raw === null) invalidPoints++
      for (const sample of samples) {
        const time = sampleTime(sample)
        if (time !== null && time <= now + 1000 && (newest == null || time > newest)) newest = time
      }
    }
    let active = false
    for (const rule of rules) {
      if (raw === null) unknownRules++
      else if (alarmMatches(raw, rule.operator, rule.threshold)) {
        active = true
        alarms.push(point.name + ' · ' + (rule.message?.trim() || rule.operator + ' ' + rule.threshold))
      }
    }
    if (!selected.has(point.key)) continue
    const radix = isHexType(reg.dataType) || isBinType(reg.dataType)
    const value = raw === null ? null : radix
      ? formatRegisterValue(reg.dataType, samples.map(s => s!.rawValue))
      : physicalValue(raw, reg).value
    const label = raw !== null && !radix ? parseEnum(reg.enumJson)?.[String(raw)] ?? null : null
    readings.push({ point, value, label, active, unit: value !== null && !radix ? reg.unit ?? '' : '' })
  }
  return { faults, alarms, unknownRules, newest, invalidPoints, readings }
}
