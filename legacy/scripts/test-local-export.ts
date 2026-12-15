import assert from 'node:assert/strict'
import { existsSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import ExcelJS from 'exceljs'
import Fastify from 'fastify'
import { DuckDBStore, type ExportSnapshot } from '../packages/store/src/index.ts'
import { Sink } from '../packages/sink/src/index.ts'
import { registerHistoryExport } from '../packages/api/src/history-export.ts'

async function testSnapshotAndVersions(store: DuckDBStore, outputDir: string) {
  const time = (n: number) => new Date(Date.UTC(2026, 11, 1, 0, 0, n)).toISOString()
  const start = time(1), end = time(3), boundary = Date.parse(time(2))
  const point = { registerId: 8, functionCode: 3, dataType: 'uint16', unit: 'Hz', offset: 0, alias: '频率', slaveId: 1 }
  const versions = [
    { ...point, id: 8, versionId: 12, startAddress: 4, validFromMs: boundary, validToMs: null, factor: 0.1 },
    { ...point, id: -11, versionId: 11, startAddress: 3, validFromMs: null, validToMs: boundary, legacyBeforeMs: boundary, factor: 0.01 },
  ]
  const config = {
    getObject: () => ({ id: 2, name: '压缩机' }),
    listHistoricalRegisters(id: number, from: string, to: string, ids: number[]) {
      assert.deepEqual([id, from, to, ids], [2, start, end, [8]])
      return versions
    },
  }
  const sink = new Sink({ config, store })
  const app = Fastify()
  registerHistoryExport(app, sink)
  store.write([1, 2, 3].flatMap(n => [3, 4].map(address => ({
    objectId: 2, area: 'holding-register' as const, address, rawValue: address === 3 ? 1234 : 583, slaveId: 1,
    quality: 'good', timestamp: time(n), batchId: 'batch-' + n,
  }))))
  const options = { objectId: 2, start, end, registerIds: [8, 8], batchTimestamps: 1, format: 'csv' as const, valueMode: 'both' as const }
  const filePath = join(outputDir, 'versioned.csv')
  try {
    // No prior flush. Invalid addresses from the other version must not count toward totals.
    const csv = await sink.exportToFile({ ...options, filePath, clean: false })
    assert.deepEqual([csv.exportedRawRows, csv.exportedTimestamps], [3, 3])
    const lines = readFileSync(filePath, 'utf8').slice(1).trimEnd().split('\n')
    assert.match(lines[0], /版本 12.*原始值.*物理值 · Hz.*版本 11.*版本未核验/)
    assert.deepEqual(lines[1].split(',').slice(1), ['', '', '未知', 'false', '1234', '12.34', '批次/来源未验证', 'false'])
    assert.deepEqual(lines[2].split(',').slice(1), ['583', '58.3', '批次/来源已验证', 'true', '', '', '未知', 'false'])
    const query = `?object_id=2&start=${start}&end=${end}&register_ids=8,8`
    const webCsv = await app.inject('/api/export/csv' + query + '&value_mode=both')
    assert.equal(webCsv.statusCode, 200)
    assert.deepEqual(webCsv.body.split('\n'), lines)
    const webXlsx = await app.inject('/api/export/xlsx' + query + '&value_mode=physical')
    const webBook = new ExcelJS.Workbook()
    await webBook.xlsx.load(webXlsx.rawPayload as any)
    assert.equal(webBook.getWorksheet('data')!.getCell('B3').value, '58.3')
    assert.equal(webBook.getWorksheet('历史身份说明')!.getCell('K6').value, time(2))
    const xlsx = join(outputDir, 'versioned.xlsx')
    await sink.exportToFile({ ...options, format: 'xlsx', filePath: xlsx, clean: true })
    const book = new ExcelJS.Workbook()
    await book.xlsx.readFile(xlsx)
    const data = book.getWorksheet('data')!, meta = book.getWorksheet('点位信息')!
    assert.deepEqual([data.getCell('B3').value, data.getCell('C3').value], ['583', '58.3'])
    assert.deepEqual([meta.getCell('I2').value, meta.getCell('H3').value, meta.getCell('N3').value], ['原始值', 'Hz', 0.1])
    assert.equal(meta.getCell('K2').value, time(2))
    assert.equal(meta.getCell('L4').value, time(2))

    const target = join(outputDir, 'keep.csv')
    writeFileSync(target, 'keep')
    await assert.rejects(sink.exportToFile({ ...options, filePath: target }), { code: 'EEXIST' })
    assert.equal(readFileSync(target, 'utf8'), 'keep')
    const launches = await Promise.all(['raw', 'physical'].map(valueMode => app.inject({
      method: 'POST', url: '/api/export/local/start', payload: { ...options, outputDir, valueMode },
    })))
    const jobs = launches.map(response => response.json().job)
    assert.notEqual(jobs[0].filePath, jobs[1].filePath)
    for (const job of jobs) {
      for (let i = 0; i < 200 && job.status === 'running'; i++) {
        await new Promise(resolve => setTimeout(resolve, 20))
        Object.assign(job, (await app.inject('/api/export/local/jobs/' + job.id)).json().job)
      }
      assert.equal(job.status, 'done', job.error)
      assert.equal(job.totalRawRows, job.exportedRawRows)
      assert.equal(readFileSync(job.filePath, 'utf8').split('\n')[2].split(',')[1], job.valueMode === 'raw' ? '583' : '58.3')
    }
    const cancelled = join(outputDir, 'cancelled.csv')
    const controller = new AbortController()
    await assert.rejects(sink.exportToFile({ ...options, filePath: cancelled, signal: controller.signal,
      onProgress: p => { if (p.exportedTimestamps === p.totalTimestamps) controller.abort() },
    }))
    assert.equal(existsSync(cancelled), false)
    const partialStore = { withExportSnapshot: async (_id: number, _start: string, _end: string, _ranges: unknown, consume: (snapshot: ExportSnapshot) => Promise<void>) =>
      consume({ timestamps: 3, rawRows: 3, batches: async function *() {} }) }
    const incomplete = new Sink({ config, store: partialStore })
    await assert.rejects(incomplete.exportToFile({ ...options, filePath: cancelled }), /不一致/)
    assert.equal(existsSync(cancelled), false)

    // A deletion committed by a second connection must not truncate an active export.
    let deletion: ReturnType<DuckDBStore['deleteHistory']> | undefined
    const stable = await sink.exportToFile({ ...options, filePath: join(outputDir, 'stable.csv'),
      onProgress: p => { if (p.exportedTimestamps === 1) deletion = store.deleteHistory(2, time(2), time(3), false) },
    })
    assert.equal((await deletion)?.affectedRows, 4)
    assert.equal(stable.exportedRawRows, 3)
    assert.equal((await sink.estimateExport(2, start, end, [8])).rawRows, 1)
    assert.equal(readdirSync(outputDir).some(name => name.endsWith('.part')), false)
  } finally {
    await app.close()
  }
}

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

    await testSnapshotAndVersions(store, outDir)
    console.log('LOCAL UNLIMITED EXPORT OK: 220,000 raw rows, consistent snapshots, retained versions, raw/physical CSV + XLSX, concurrent jobs, no overwrites, cancellation and cleanup')
  } finally {
    await app.close()
    await store.close()
    rmSync(tempDir, { recursive: true, force: true })
  }
}

main().catch(err => {
  console.error(err)
  process.exit(1)
})
