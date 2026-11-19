/** Initialize synthetic memory only; never create configured devices or polling targets. */
export function initializeLocalDemoMemoryIfEmpty(
  config: { listObjects(): readonly unknown[] },
  slave: { setRegister(address: number, value: number): void },
): boolean {
  if (config.listObjects().length !== 0) return false
  for (const [address, value] of [[1, 250], [2, 800], [4096, 220], [4097, 5], [4098, 1100]]) {
    slave.setRegister(address, value)
  }
  return true
}
