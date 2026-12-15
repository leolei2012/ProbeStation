import assert from 'node:assert/strict'
import { setTimeout as delay } from 'node:timers/promises'
import Fastify from 'fastify'
import ExcelJS from 'exceljs'
import JSZip from 'jszip'
import { DuckDBStore } from '../packages/store/src/index.ts'
import { registerHistoryExport } from '../packages/api/src/history-export.ts'
import { Sink } from '../packages/sink/src/index.ts'
import { exportDateInput, exportPreset, parseExportDate } from '../apps/web/src/database-export-time.ts'
import type { DatabaseExportRequest, DatabaseExportJob } from '../packages/core/src/database-export.ts'

const startMs = Date.parse('2026-12-04T15:59:59.471Z')
const endMs = startMs + 61_002
for (const zone of ['beijing', 'local'] as const) {
  assert.equal(parseExportDate(exportDateInput(startMs, zone), zone), startMs)
  assert.equal(parseExportDate('2026-02-30T16:00', zone).toString(), 'NaN')
  assert.equal(exportPreset('hour', zone, endMs).startMs, endMs - 3_600_000)
}
assert.equal(exportDateInput(startMs, 'beijing'), '2026-12-04T23:59:59.471')
assert.deepEqual(exportPreset('yesterday', 'beijing', endMs), {
  startMs: Date.parse('2026-12-03T16:00Z'), endMs: Date.parse('2026-12-04T16:00Z'),
})
const store = new DuckDBStore({
  dbPath: ':memory:', flushIntervalMs: 0, flushBatchSize: 250, retentionSeconds: 0, retentionCheckMs: 0,
})
const app = Fastify()
let alias = '频率'
const sink = new Sink({ store, config: {
  getObject: (id: number) => id === 2 ? undefined : { id, name: '../压缩机' },
  listHistoricalRegisters(id: number) {
    return id === 3 ? [] : [{ alias, functionCode: 3, dataType: 'uint16', unit: 'Hz', slaveId: 1,
      registerId: 2, versionId: 9, startAddress: 4, id: 2, factor: 0.1, validToMs: endMs }]
  },
} })
registerHistoryExport(app, sink)
const base = '/api/export/batch'
const request: DatabaseExportRequest = {
  startMs, endMs, deviceIds: [1, 1, 2, 3], format: 'csv', layout: 'wide', valueMode: 'both', clean: true, timeZone: 'Asia/Shanghai',
}
const post = (path: string, body: object) => app.inject({ method: 'POST', url: base + path, payload: body, remoteAddress: '192.0.2.1' })
const preview = async (body = request) => {
  const result = await post('/preview', body)
  assert.equal(result.statusCode, 200, result.body)
  return result.json()
}
const start = async (body: DatabaseExportRequest) => {
  const { fingerprint } = await preview(body)
  const result = await post('/start', { ...body, outputDir: 'ignored', fingerprint })
  assert.equal(result.statusCode, 202, result.body)
  assert.equal(result.body.includes('filePath'), false)
  return '/jobs/' + result.json().id
}
const finish = async (path: string, expected = 'done') => {
  for (let turn = 0; turn < 500; turn++) {
    const job = (await app.inject(base + path)).json<DatabaseExportJob>()
    if (job.status !== 'running' && job.status !== 'packing') {
      assert.equal(job.status, expected, job.error ?? '')
      return job
    }
    await delay(10)
  }
  throw new Error('job did not settle')
}
try {
  await store.stats()
  store.write([1, 2, 3].flatMap(objectId => [startMs - 1, startMs, endMs - 1, endMs].flatMap(ms => [4, 5].map(address => ({
    objectId, area: 'holding-register' as const, address, rawValue: 583, timestamp: new Date(ms).toISOString(),
    slaveId: 1, quality: 'good', batchId: 'batch-9',
  })))))
  assert.equal((await post('/preview', { ...request, endMs: startMs })).statusCode, 400)
  assert.equal((await post('/preview', { ...request, timeZone: 'bad-zone' })).statusCode, 400)
  assert.equal((await app.inject(base + '/jobs/unavailable/download')).statusCode, 404)
  const estimate = await preview()
  assert.deepEqual(estimate.devices.map((d: any) => [d.deviceId, d.rawRows, d.timestamps]), [[1, 2, 2], [2, 2, 2], [3, 0, 0]])
  assert.equal(estimate.devices[0].firstMs, startMs)
  assert.equal(estimate.devices[0].lastMs, endMs - 1)
  assert.deepEqual(estimate.devices[0].gaps, [{ beforeMs: startMs, afterMs: endMs - 1 }])
  alias = '已改名'
  assert.equal((await post('/start', { ...request, fingerprint: estimate.fingerprint })).statusCode, 409)
  const path = await start(request)
  const result = await finish(path)
  assert.deepEqual(result.devices.map(d => d.exportedRawRows), [2, 2, 0])
  const download = await app.inject(base + path + '/download')
  assert.equal(download.statusCode, 200)
  const archive = await JSZip.loadAsync(download.rawPayload)
  const files = Object.values(archive.files)
  assert.equal(files.length, 2)
  for (const file of files) {
    assert.equal(file.name.includes('/'), false)
    const csv = await file.async('string')
    assert.match(csv, /原始值.*物理值/)
    assert.match(csv, /2026-12-04 23:59:59.471,583,58.3/)
    assert.match(csv, /2026-12-05 00:01:00.472,583,58.3/)
    assert.equal(csv.trimEnd().split('\n').length, 3)
  }
  assert.equal((await app.inject({ method: 'DELETE', url: base + path })).statusCode, 200)
  assert.equal((await app.inject(base + path + '/download')).statusCode, 404)

  const long = { ...request, layout: 'long', deviceIds: [3], format: 'xlsx', valueMode: 'raw', timeZone: 'America/Denver' } as const
  const longPath = await start({ ...long, deviceIds: [3] })
  assert.equal((await finish(longPath)).devices[0].exportedRawRows, 4)
  const book = new ExcelJS.Workbook()
  await book.xlsx.load((await app.inject(base + longPath + '/download')).rawPayload as any)
  const sheet = book.getWorksheet('data')!
  assert.equal(sheet.rowCount, 5)
  assert.equal(sheet.getCell('B2').value, startMs)
  assert.equal(sheet.getCell('I2').value, 'batch-9')
  assert.match(String(sheet.getCell('A2').value), /08:59:59.471 UTC-07:00/)
  const empty = await start({ ...request, deviceIds: [3] })
  await finish(empty, 'error')
  assert.equal((await app.inject(base + empty + '/download')).statusCode, 409)
  const cancelled = await start(request)
  await post(cancelled + '/cancel', {})
  await finish(cancelled, 'cancelled')
  assert.equal((await app.inject(base + cancelled + '/download')).statusCode, 409)

  // Imported history can have multiple distinct measurements within the final millisecond.
  // Keep all timestamps before the right boundary, but never the first sample of the next range.
  const microStart = endMs - 1
  await store.withHistoryWrite(async conn => {
    await conn.run(`INSERT INTO poll_data (object_id, area, address, ts, raw_value, quality, batch_id, slave_id)
      SELECT 5, 'holding-register', 4, epoch_ms(CAST(? AS BIGINT)) + i * INTERVAL '1 microsecond',
             i::INTEGER, 'good', 'u-' || i, 1 FROM (VALUES (-1), (0), (250), (999), (1000)) AS times(i)`, [microStart])
  })
  const single = { ...request, deviceIds: [5], startMs: microStart, timeZone: 'UTC' }
  assert.equal((await store.previewHistoryCleanup(single)).affectedRows, 3)
  for (const layout of ['wide', 'long'] as const) {
    const chosen = { ...single, layout, valueMode: 'raw' as const }
    const estimate = (await preview(chosen)).devices[0]
    assert.deepEqual([estimate.rawRows, estimate.timestamps], [3, 3])
    const path = await start(chosen)
    const job = await finish(path)
    assert.equal(job.devices[0].exportedRawRows, 3)
    const csv = (await app.inject(base + path + '/download')).body.trimEnd().split('\n')
    assert.equal(csv.length, 4)
    assert.match(csv[1], /16:01:00\.472,/)
    assert.match(csv[2], /16:01:00\.472250,/)
    assert.match(csv[3], /16:01:00\.472999,/)
  }
  const point = { id: 2, functionCode: 3, startAddress: 4, dataType: 'uint16', slaveId: 1 }
  const from = new Date(microStart).toISOString(), to = new Date(endMs).toISOString()
  const curve = await store.queryRegisterCurve(5, from, to, [point], 1800, undefined, true)
  assert.equal(curve.sourceSamples, 3)
  assert.deepEqual(curve.series[0].samples.map(s => s[1]), [0, 250, 999])
  assert.deepEqual(curve.series[0].samples.map(s => Math.round((s[0] - microStart) * 1000)), [0, 250, 999])
  const inclusive = await store.queryRegisterCurve(5, from, to, [point])
  assert.equal(inclusive.sourceSamples, 4)
  assert.equal((await store.countObjectForExport(5, from, to)).rawRows, 4)
  console.log('database export preview, streaming jobs, ZIP, XLSX, timezones, cancellation and cleanup OK')
} finally {
  await app.close()
  await store.close()
}
