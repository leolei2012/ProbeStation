import assert from 'node:assert/strict'
import { existsSync, mkdtempSync, readdirSync, readFileSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import ExcelJS from 'exceljs'
import Fastify from 'fastify'
import { DuckDBStore } from '../packages/store/src/index.ts'
import { Sink } from '../packages/sink/src/index.ts'
import { registerHistoryExport } from '../packages/api/src/history-export.ts'

async function main() {
  const tempDir = mkdtempSync(join(tmpdir(), 'probestation-local-export-'))
  const store = new DuckDBStore({
    dbPath: ':memory:',
    flushIntervalMs: 0,
    flushBatchSize: 1000,
    retentionSeconds: 0,
    retentionCheckMs: 0,
  })
  const device = { id: 1, name: '高压测试台', mode: 'master' }
  const group = { id: 10, objectId: 1, slaveId: 1, functionCode: 3, startAddress: 0, quantity: 2 }
  const regs = [
    { id: 101, objectId: 1, groupId: 10, alias: '电压', functionCode: 3, startAddress: 0, dataType: 'uint16', unit: 'V' },
    { id: 102, objectId: 1, groupId: 10, alias: '电流', functionCode: 3, startAddress: 1, dataType: 'uint16', unit: 'A' },
  ]
  const sink = new Sink({
    config: {
      getObject: () => device,
      listGroups: () => [group],
      listRegistersByObject: () => regs,
    },
    store,
  })
  const app = Fastify()
  registerHistoryExport(app, sink, { dataDir: tempDir })

  try {
    // Seed 220,000 raw rows (110,000 timestamps x 2 registers) — strictly above the 200,000 Web cap!
    const conn = await (store as any).ready
    await conn.run(`INSERT INTO poll_data (object_id, area, address, ts, raw_value, quality, batch_id, slave_id)
      SELECT 1, 'holding-register', 0, TIMESTAMP '2026-12-01 00:00:00' + i * INTERVAL '10 milliseconds', (i % 1000)::INT, 'good', 'b-' || i, 1
      FROM range(110000) r(i)`)
    await conn.run(`INSERT INTO poll_data (object_id, area, address, ts, raw_value, quality, batch_id, slave_id)
      SELECT 1, 'holding-register', 1, TIMESTAMP '2026-12-01 00:00:00' + i * INTERVAL '10 milliseconds', ((i * 2) % 1000)::INT, 'good', 'b-' || i, 1
      FROM range(110000) r(i)`)

    const start = '2026-12-01T00:00:00.000Z'
    const end = '2026-12-01T01:00:00.000Z'

    // 1. Web browser endpoint still enforces 200,000 raw-row cap (HTTP 413)
    const webRes = await app.inject(`/api/export/csv?object_id=1&start=${encodeURIComponent(start)}&end=${encodeURIComponent(end)}&register_ids=101,102&tz=480`)
    assert.equal(webRes.statusCode, 413)
    assert.equal(webRes.json().code, 'HISTORY_EXPORT_LIMIT')

    // 2. LAN client cannot use local direct-to-disk export
    const lanInfo = await app.inject({ method: 'GET', url: '/api/export/local/info', remoteAddress: '192.168.1.50' })
    assert.equal(lanInfo.statusCode, 200)
    assert.equal(lanInfo.json().clientIsLocal, false)
    assert.equal(lanInfo.json().supported, false)

    const lanStart = await app.inject({
      method: 'POST',
      url: '/api/export/local/start',
      remoteAddress: '192.168.1.50',
      payload: { objectId: 1, start, end, registerIds: [101, 102], format: 'csv' },
    })
    assert.equal(lanStart.statusCode, 403)

    // 3. Local client estimate reports exact counts (> 200k raw rows)
    const estRes = await app.inject({
      method: 'GET',
      url: `/api/export/local/estimate?object_id=1&start=${encodeURIComponent(start)}&end=${encodeURIComponent(end)}&register_ids=101,102`,
      remoteAddress: '127.0.0.1',
    })
    assert.equal(estRes.statusCode, 200)
    const est = estRes.json()
    assert.equal(est.timestamps, 110_000)
    assert.equal(est.rawRows, 220_000)

    // 4. Local unlimited CSV direct-to-disk export succeeds for all 110,000 timestamps (220,000 raw rows)!
    const outDir = join(tempDir, 'out')
    const startCsv = await app.inject({
      method: 'POST',
      url: '/api/export/local/start',
      remoteAddress: '127.0.0.1',
      payload: { objectId: 1, start, end, registerIds: [101, 102], tzOffsetMin: 480, format: 'csv', outputDir: outDir, clean: true },
    })
    assert.equal(startCsv.statusCode, 202)
    const csvJobId = startCsv.json().job.id as string

    let csvJob: any
    for (let i = 0; i < 120; i++) {
      await new Promise(r => setTimeout(r, 100))
      const poll = await app.inject({ method: 'GET', url: `/api/export/local/jobs/${csvJobId}`, remoteAddress: '127.0.0.1' })
      csvJob = poll.json().job
      if (csvJob.status !== 'running') break
    }
    assert.equal(csvJob.status, 'done', `Expected done, got ${JSON.stringify(csvJob)}`)
    assert.equal(csvJob.exportedTimestamps, 110_000)
    assert.equal(csvJob.exportedRawRows, 220_000)
    assert.equal(existsSync(csvJob.filePath), true)
    const csvText = readFileSync(csvJob.filePath, 'utf8')
    assert.equal(csvText.startsWith('\uFEFF'), true, 'CSV starts with UTF-8 BOM for Windows Excel')
    const lines = csvText.slice(1).trimEnd().split('\n')
    assert.equal(lines.length, 110_001, 'header + 110,000 timestamp rows')
    assert.equal(lines[0], 'timestamp(UTC+08:00),电压,电流')
    assert.equal(lines[1], '2026-12-01 08:00:00,0,0')
    assert.equal(lines[2], '2026-12-01 08:00:00.010,1,2')
    assert.equal(lines[110_000], '2026-12-01 08:18:19.990,999,998')

    // 5. Local streaming XLSX direct-to-disk export works cleanly (subset of 1,500 timestamps for speed)
    const xlsxPath = join(outDir, 'sample.xlsx')
    const xlsxDone = await sink.exportToFile({
      objectId: 1,
      start: '2026-12-01T00:00:00.000Z',
      end: '2026-12-01T00:00:14.990Z',
      registerIds: [101, 102],
      tzOffsetMin: 480,
      format: 'xlsx',
      filePath: xlsxPath,
      clean: true,
      batchTimestamps: 500,
    })
    assert.equal(xlsxDone.exportedTimestamps, 1500)
    assert.equal(existsSync(xlsxPath), true)
    const wb = new ExcelJS.Workbook()
    await wb.xlsx.readFile(xlsxPath)
    const sheet = wb.getWorksheet('data')!
    assert.equal(sheet.rowCount, 1501)
    assert.equal(sheet.getCell('B2').value, '0')
    assert.equal(sheet.getCell('C3').value, '2')
    assert.ok(wb.getWorksheet('点位信息'))

    // 6. Aborted export cleans up .part file and never leaves target file behind
    const abortedPath = join(outDir, 'aborted.csv')
    const ac = new AbortController()
    ac.abort()
    await assert.rejects(
      sink.exportToFile({
        objectId: 1,
        start,
        end,
        registerIds: [101, 102],
        format: 'csv',
        filePath: abortedPath,
        signal: ac.signal,
      }),
    )
    assert.equal(existsSync(abortedPath), false)
    assert.equal(readdirSync(outDir).some(f => f.endsWith('.part')), false)

    console.log('LOCAL UNLIMITED EXPORT OK: 220,000 raw rows (110,000 timestamps) CSV + streaming XLSX direct to disk, Web 413 preserved, LAN blocked 403, abort cleanup verified')
  } finally {
    await app.close()
    await (store as any).mutations
    const conn = await (store as any).ready
    conn.closeSync()
    ;(store as any).instance.closeSync()
    rmSync(tempDir, { recursive: true, force: true })
  }
}

main().catch(err => {
  console.error(err)
  process.exit(1)
})
