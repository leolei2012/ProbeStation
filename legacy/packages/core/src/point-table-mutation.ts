import { DATA_TYPES, registerWidth, type DataType } from './codec.ts'
import type { GroupEditGraph, GroupEditPoint } from './group-settings-edit.ts'

export type PointInsertMode = 'shift' | 'fixed'
export type PointDeleteMode = 'keep' | 'shift'

export interface PointInsertInput {
  mode: PointInsertMode
  startAddress: number
  dataType: string
  alias?: string | null
  unit?: string | null
  factor?: number
  offset?: number
  decimalPlaces?: number | null
  enumJson?: string | null
  expandGroup?: boolean
}

export interface PointAddressShift {
  readonly id: number
  readonly alias: string | null
  readonly dataType: string
  readonly width: 1 | 2 | 4
  readonly fromAddress: number
  readonly toAddress: number
}

export interface GroupRangeSnapshot {
  readonly startAddress: number
  readonly quantity: number
}

export interface PointInsertPlan {
  readonly mode: PointInsertMode
  readonly newPoint: Readonly<{
    alias: string | null
    functionCode: number
    startAddress: number
    dataType: DataType
    width: 1 | 2 | 4
    unit: string | null
    factor: number
    offset: number
    decimalPlaces: number | null
    enumJson: string | null
  }>
  readonly shifts: readonly PointAddressShift[]
  readonly groupBefore: GroupRangeSnapshot
  readonly groupAfter: GroupRangeSnapshot
  readonly groupChanged: boolean
}

export interface PointDeleteInput {
  registerId: number
  mode: PointDeleteMode
}

export interface PointDeletePlan {
  readonly mode: PointDeleteMode
  readonly target: Readonly<{
    id: number
    alias: string | null
    startAddress: number
    dataType: string
    width: 1 | 2 | 4
  }>
  readonly shifts: readonly PointAddressShift[]
  readonly removeRuleIds: readonly number[]
  readonly groupBefore: GroupRangeSnapshot
  readonly groupAfter: GroupRangeSnapshot
  readonly groupChanged: boolean
}

const VALID_TYPES = new Set<string>(DATA_TYPES)

function fail(message: string, statusCode = 400): never {
  throw Object.assign(new Error(message), { statusCode })
}

function pointLabel(point: { id?: number; alias?: string | null; startAddress: number; dataType: string }): string {
  const name = point.alias?.trim() || (point.id ? `#${point.id}` : `地址 ${point.startAddress}`)
  return `${name} (${formatAddressSpan(point.startAddress, point.dataType)})`
}

export function formatAddressSpan(startAddress: number, dataType: string): string {
  const width = registerWidth(dataType)
  return width > 1 ? `${startAddress}~${startAddress + width - 1}` : String(startAddress)
}

export function nextFreeAddress(
  group: Pick<{ startAddress: number }, 'startAddress'>,
  registers: readonly Pick<GroupEditPoint, 'startAddress' | 'dataType'>[],
): number {
  if (!registers.length) return Math.max(0, Math.min(65535, Math.trunc(group.startAddress)))
  let end = group.startAddress
  for (const reg of registers) {
    const candidate = reg.startAddress + registerWidth(reg.dataType)
    if (candidate > end) end = candidate
  }
  return Math.max(0, Math.min(65535, end))
}

function normalizeText(value: unknown, maxLen: number, label: string): string | null {
  if (value === undefined || value === null) return null
  if (typeof value !== 'string') fail(`${label}必须为文本。`)
  const trimmed = value.trim()
  if (!trimmed) return null
  if (trimmed.length > maxLen) fail(`${label}长度不能超过 ${maxLen} 个字符。`)
  return trimmed
}

function normalizeFinite(value: unknown, fallback: number, label: string): number {
  if (value === undefined || value === null || value === '') return fallback
  if (typeof value !== 'number' || !Number.isFinite(value)) fail(`${label}必须为有效数字。`)
  return value
}

function normalizeDecimalPlaces(value: unknown): number | null {
  if (value === undefined || value === null || value === '') return null
  if (typeof value !== 'number' || !Number.isInteger(value) || value < 0 || value > 8) {
    fail('小数位数必须为 0–8 的整数，或留空使用自动格式。')
  }
  return value
}

function normalizeEnumJson(value: unknown): string | null {
  if (value === undefined || value === null || value === '') return null
  if (typeof value !== 'string') fail('枚举配置必须为 JSON 文本。')
  let parsed: unknown
  try { parsed = JSON.parse(value) } catch { fail('枚举配置不是合法的 JSON。') }
  if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) fail('枚举配置必须为键值对象。')
  const normalized: Record<string, string> = {}
  for (const [key, val] of Object.entries(parsed as Record<string, unknown>)) {
    if (!/^-?\d+$/.test(key) || typeof val !== 'string' || !val.trim()) fail('枚举键值必须为整数键与非空文本标签。')
    normalized[key] = val.trim()
  }
  return Object.keys(normalized).length ? JSON.stringify(normalized) : null
}

function overlaps(startA: number, widthA: number, startB: number, widthB: number): boolean {
  return startA < startB + widthB && startB < startA + widthA
}

export function planPointInsert(graph: GroupEditGraph, rawInput: unknown): PointInsertPlan {
  if (!rawInput || typeof rawInput !== 'object' || Array.isArray(rawInput)) fail('新增点位参数无效。')
  const input = rawInput as Record<string, unknown>
  const mode = input.mode === 'shift' || input.mode === 'fixed' ? input.mode : fail('插入模式必须为 shift 或 fixed。')
  const startAddress = input.startAddress
  if (typeof startAddress !== 'number' || !Number.isSafeInteger(startAddress) || startAddress < 0 || startAddress > 65535) {
    fail('起始地址必须为 0–65535 的整数。')
  }
  const dataType = typeof input.dataType === 'string' && VALID_TYPES.has(input.dataType)
    ? input.dataType as DataType
    : fail('不支持的数据类型。')
  const width = registerWidth(dataType)
  if (startAddress + width > 65536) fail(`点位占 ${width} 个寄存器，起始地址 ${startAddress} 超出 65535 上限。`)

  const alias = normalizeText(input.alias, 128, '点位名称')
  const unit = normalizeText(input.unit, 64, '单位')
  const factor = normalizeFinite(input.factor, 1, '倍率')
  const offset = normalizeFinite(input.offset, 0, '偏移')
  const decimalPlaces = normalizeDecimalPlaces(input.decimalPlaces)
  const enumJson = normalizeEnumJson(input.enumJson)
  const expandGroup = input.expandGroup === undefined ? true : Boolean(input.expandGroup)

  const sorted = [...graph.registers].sort((a, b) => a.startAddress - b.startAddress || a.id - b.id)
  const shifts: PointAddressShift[] = []

  if (mode === 'fixed') {
    for (const reg of sorted) {
      const rw = registerWidth(reg.dataType)
      if (overlaps(startAddress, width, reg.startAddress, rw)) {
        fail(`地址 ${formatAddressSpan(startAddress, dataType)} 与现有点位「${pointLabel(reg)}」重叠；请更换地址，或切换为「顺延后续地址」模式。`)
      }
    }
  } else {
    // Reject inserting strictly inside an existing multi-word register.
    for (const reg of sorted) {
      const rw = registerWidth(reg.dataType)
      if (reg.startAddress < startAddress && reg.startAddress + rw > startAddress) {
        fail(`目标地址 ${startAddress} 位于多字点位「${pointLabel(reg)}」内部；请在地址 ${reg.startAddress}（上方）或 ${reg.startAddress + rw}（下方）插入。`)
      }
    }
    for (const reg of sorted) {
      if (reg.startAddress < startAddress) continue
      const rw = registerWidth(reg.dataType)
      const toAddress = reg.startAddress + width
      if (toAddress + rw > 65536) {
        fail(`顺延后点位「${pointLabel(reg)}」将超出 65535 地址上限。`)
      }
      shifts.push(Object.freeze({
        id: reg.id,
        alias: reg.alias,
        dataType: reg.dataType,
        width: rw,
        fromAddress: reg.startAddress,
        toAddress,
      }))
    }
  }

  const shiftedById = new Map(shifts.map(item => [item.id, item.toAddress]))
  const finalSpans: Array<{ start: number; end: number }> = [
    { start: startAddress, end: startAddress + width },
    ...sorted.map(reg => {
      const addr = shiftedById.get(reg.id) ?? reg.startAddress
      return { start: addr, end: addr + registerWidth(reg.dataType) }
    }),
  ]
  const minPoint = Math.min(...finalSpans.map(s => s.start))
  const maxPointEnd = Math.max(...finalSpans.map(s => s.end))

  const groupBefore: GroupRangeSnapshot = Object.freeze({
    startAddress: graph.group.startAddress,
    quantity: graph.group.quantity,
  })
  const oldEnd = groupBefore.startAddress + groupBefore.quantity

  let nextStart = groupBefore.startAddress
  let nextQuantity = groupBefore.quantity

  if (expandGroup) {
    nextStart = Math.min(groupBefore.startAddress, minPoint)
    const nextEnd = Math.max(oldEnd, maxPointEnd)
    nextQuantity = Math.max(1, nextEnd - nextStart)
    if (nextStart < 0 || nextStart + nextQuantity > 65536) {
      fail('扩展后的分组范围超出 0–65535 地址限制。')
    }
  } else if (minPoint < groupBefore.startAddress || maxPointEnd > oldEnd) {
    fail(`新点位范围 (${minPoint}~${maxPointEnd - 1}) 超出当前分组轮询范围 (${groupBefore.startAddress}~${oldEnd - 1})。`)
  }

  const groupAfter: GroupRangeSnapshot = Object.freeze({ startAddress: nextStart, quantity: nextQuantity })
  const groupChanged = groupAfter.startAddress !== groupBefore.startAddress || groupAfter.quantity !== groupBefore.quantity

  return Object.freeze({
    mode,
    newPoint: Object.freeze({
      alias,
      functionCode: graph.group.functionCode,
      startAddress,
      dataType,
      width,
      unit,
      factor,
      offset,
      decimalPlaces,
      enumJson,
    }),
    shifts: Object.freeze(shifts),
    groupBefore,
    groupAfter,
    groupChanged,
  })
}

export function planPointDelete(graph: GroupEditGraph, rawInput: unknown): PointDeletePlan {
  if (!rawInput || typeof rawInput !== 'object' || Array.isArray(rawInput)) fail('删除点位参数无效。')
  const input = rawInput as Record<string, unknown>
  const registerId = input.registerId
  if (typeof registerId !== 'number' || !Number.isSafeInteger(registerId) || registerId < 1) fail('点位编号无效。')
  const mode = input.mode === 'keep' || input.mode === 'shift' ? input.mode : fail('删除模式必须为 keep 或 shift。')

  const sorted = [...graph.registers].sort((a, b) => a.startAddress - b.startAddress || a.id - b.id)
  const target = sorted.find(reg => reg.id === registerId)
  if (!target) fail('目标点位不存在于当前分组中。', 404)

  const width = registerWidth(target.dataType)
  const removeRuleIds = graph.rules
    .filter(rule => rule.registerId === target.id)
    .map(rule => rule.id)
    .sort((a, b) => a - b)

  const shifts: PointAddressShift[] = []
  const groupBefore: GroupRangeSnapshot = Object.freeze({
    startAddress: graph.group.startAddress,
    quantity: graph.group.quantity,
  })
  let groupAfter: GroupRangeSnapshot = groupBefore

  if (mode === 'shift') {
    const beforeTarget = sorted.filter(reg => reg.id !== target.id && reg.startAddress <= target.startAddress)
    const afterTarget = sorted.filter(reg => reg.id !== target.id && reg.startAddress > target.startAddress)

    for (const reg of afterTarget) {
      const rw = registerWidth(reg.dataType)
      const toAddress = reg.startAddress - width
      if (toAddress < 0) fail(`前移后点位「${pointLabel(reg)}」地址将小于 0。`)
      for (const earlier of beforeTarget) {
        if (overlaps(toAddress, rw, earlier.startAddress, registerWidth(earlier.dataType))) {
          fail(`前移后点位「${pointLabel(reg)}」将与前面的点位「${pointLabel(earlier)}」重叠，请改用「仅删除该点位」模式。`)
        }
      }
      shifts.push(Object.freeze({
        id: reg.id,
        alias: reg.alias,
        dataType: reg.dataType,
        width: rw,
        fromAddress: reg.startAddress,
        toAddress,
      }))
    }

    const shiftedById = new Map(shifts.map(item => [item.id, item.toAddress]))
    const remaining = sorted.filter(reg => reg.id !== target.id)
    if (remaining.length === 0) {
      groupAfter = Object.freeze({
        startAddress: groupBefore.startAddress,
        quantity: Math.max(1, groupBefore.quantity - width),
      })
    } else {
      const remainingStarts = remaining.map(reg => shiftedById.get(reg.id) ?? reg.startAddress)
      const remainingEnds = remaining.map(reg => (shiftedById.get(reg.id) ?? reg.startAddress) + registerWidth(reg.dataType))
      const nextStart = Math.min(groupBefore.startAddress, ...remainingStarts)
      const maxRemainingEnd = Math.max(...remainingEnds)
      const nextEnd = Math.max(nextStart + 1, groupBefore.startAddress + groupBefore.quantity - width, maxRemainingEnd)
      groupAfter = Object.freeze({
        startAddress: nextStart,
        quantity: Math.max(1, nextEnd - nextStart),
      })
    }
  }

  const groupChanged = groupAfter.startAddress !== groupBefore.startAddress || groupAfter.quantity !== groupBefore.quantity

  return Object.freeze({
    mode,
    target: Object.freeze({
      id: target.id,
      alias: target.alias,
      startAddress: target.startAddress,
      dataType: target.dataType,
      width,
    }),
    shifts: Object.freeze(shifts),
    removeRuleIds: Object.freeze(removeRuleIds),
    groupBefore,
    groupAfter,
    groupChanged,
  })
}

export function pointDeleteRulesAcknowledged(value: unknown, removeRuleIds: readonly number[]): boolean {
  if (!removeRuleIds.length) {
    return value === undefined || (Array.isArray(value) && value.length === 0)
  }
  if (!Array.isArray(value) || value.length !== removeRuleIds.length) return false
  const sorted = [...value].sort((a, b) => Number(a) - Number(b))
  return sorted.every((item, idx) => item === removeRuleIds[idx])
}
