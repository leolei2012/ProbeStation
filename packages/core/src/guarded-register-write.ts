/** Shared wire contract. Configuration IDs alone are not a write destination. */
export function registerWriteSource(device: any, group: any, register: any) {
  return {
    device: writeDevice(device),
    group: { id: group.id, objectId: register.objectId, slaveId: group.slaveId, functionCode: group.functionCode, startAddress: group.startAddress, quantity: group.quantity },
    register: { id: register.id, groupId: register.groupId, objectId: register.objectId, startAddress: register.startAddress, dataType: register.dataType,
      alias: register.alias ?? null, factor: register.factor ?? 1, offset: register.offset ?? 0 },
  }
}
export type RegisterWriteSource = ReturnType<typeof registerWriteSource>
function writeDevice(device: any) {
  return { id: device.id, name: device.name, mode: device.mode, transport: device.transport, ip: device.ip, port: device.port,
    serialPath: device.serialPath ?? null, baudRate: device.baudRate, parity: device.parity, stopBits: device.stopBits,
    dataBits: device.dataBits, flowControl: device.flowControl }
}
export function otaWriteTarget(device: any) {
  return { ...writeDevice(device), slaveId: device.slaveId, timeoutMs: device.timeoutMs }
}
export interface BoundOtaPlan {
  id: string; scope: string; revision: string; channel: string
  device: ReturnType<typeof otaWriteTarget>
  firmwareId: number; size: number; crc32: number; chunkSize: number
}
export type BoundOtaState = 'sending' | 'done' | 'not-sent' | 'unknown'
export interface BoundOtaReceipt { plan: BoundOtaPlan; state: BoundOtaState; message: string }
export function registerWriteChannel(device: { transport: string; ip: string; port: number; serialPath: string | null }) {
  return device.transport === 'tcp' ? `tcp:${device.ip.toLowerCase()}:${device.port}` : `rtu:${String(device.serialPath).toLowerCase().replace(/^\\\\\.\\/, '')}`
}
export interface PendingRegisterWrites { version: 1; deviceId: number; registerId?: number; channel: string; operations: GuardedWriteResult[] }
/** JSON object key order is not part of a Modbus destination. Preserve strict field/value checks. */
export function registerWriteSourceMatches(expected: unknown, actual: object): boolean {
  const equal = (a: unknown, b: unknown): boolean => {
    if (a === b) return true
    if (!a || !b || typeof a !== 'object' || typeof b !== 'object' || Array.isArray(a) || Array.isArray(b)) return false
    const left = a as Record<string, unknown>, right = b as Record<string, unknown>
    return Object.keys(left).length === Object.keys(right).length && Object.keys(right).every(key => Object.hasOwn(left, key) && equal(left[key], right[key]))
  }
  return equal(expected, actual)
}
export type RegisterWriteOutcomeState = 'acknowledged' | 'not-sent' | 'rejected' | 'unknown'
export type GuardedWriteState = RegisterWriteOutcomeState | 'prepared' | 'sending' | 'reviewed-unknown'
export interface GuardedWritePlan {
  version: 1; id: string; scope: string; revision: string; channel: string; source: RegisterWriteSource
  value: string; words: number[]; functionCode: 6 | 16; timeoutMs: number; expiresAt: number
}
export interface GuardedWriteResult { version: 1; id: string; state: GuardedWriteState; plan: GuardedWritePlan; message: string }
export function illegalWriteFunctionMessage(functionCode: GuardedWritePlan['functionCode']) {
  const label = functionCode === 6 ? 'FC06' : 'FC16'
  return '设备拒绝了 ' + label + ' 写入（Modbus 异常码 01：不支持该功能码或当前状态不允许）。' +
    (functionCode === 6 ? ' 若设备支持 FC16，可选择“写多个寄存器”并提交一条新指令。' : '')
}
export function writeConflict(message = '设备、从站或点位配置已变化，请重新准备并确认。') {
  return Object.assign(new Error(message), { statusCode: 409, code: 'WRITE_SOURCE_CHANGED' })
}
