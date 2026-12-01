declare module 'crc' {
  const crc: {
    crc32(input: Buffer): number
    crc16modbus(input: Buffer): number
  }
  export default crc
}
