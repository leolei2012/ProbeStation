import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import ts from 'typescript'

// Inspect the real entry without importing it: importing main would start services.
const source = readFileSync(new URL('../apps/cli/src/main.ts', import.meta.url), 'utf8')
assert(!source.includes('seedDemo'), 'empty CLI configuration must not invent polling devices')
assert(!source.includes('createObject('), 'CLI startup must not persist demo devices')
assert(!source.includes('192.168.90.176'), 'CLI startup must not target the historical LAN demo')
const { initializeLocalDemoMemoryIfEmpty } = await import('../apps/cli/src/demo-memory.ts')
const start = source.indexOf("const cfg = ctx.get('config', false)")
const end = source.indexOf("ctx.get('poller', false).startAll()")
assert(start >= 0 && end > start, 'test must exercise the actual pre-polling initialization block')
const block = source.slice(start, end)
assert(block.includes('initializeLocalDemoMemoryIfEmpty(cfg, slave)'))
const parsed = ts.createSourceFile('startup-block.ts', block, ts.ScriptTarget.Latest, true)
assert(parsed.statements.every(statement => ts.isVariableStatement(statement) || ts.isExpressionStatement(statement)))
const initialize = new Function('ctx', 'initializeLocalDemoMemoryIfEmpty', ts.transpileModule(block, {
  compilerOptions: { target: ts.ScriptTarget.ES2022, module: ts.ModuleKind.None },
}).outputText) as (ctx: unknown, helper: typeof initializeLocalDemoMemoryIfEmpty) => void

const expected = [[1, 250], [2, 800], [4096, 220], [4097, 5], [4098, 1100]]
function fixture(objects: readonly unknown[], readError?: Error) {
  const before = structuredClone(objects), writes: number[][] = []
  let reads = 0
  const config = new Proxy({ listObjects() { reads++; if (readError) throw readError; return objects } }, {
    get(target, key) {
      assert.equal(key, 'listObjects', 'startup may only read configuration, never create/update/delete it')
      return target.listObjects
    },
  })
  const slave = new Proxy({ setRegister(address: number, value: number) { writes.push([address, value]) } }, {
    get(target, key) {
      assert.equal(key, 'setRegister', 'synthetic initialization must not open/listen/connect/send')
      return target.setRegister
    },
  })
  const ctx = { get(service: string, required: boolean) {
    assert.equal(required, false)
    if (service === 'config') return config
    assert.equal(service, 'slave', 'initialization must not request a driver or poller')
    return slave
  } }
  return { run: () => initialize(ctx, initializeLocalDemoMemoryIfEmpty), writes, verify() {
    assert.deepEqual(objects, before, 'explicit saved device definitions must remain unchanged')
    assert(reads > 0)
  } }
}

const empty = fixture([])
empty.run(); assert.deepEqual(empty.writes, expected); empty.verify()
empty.run(); assert.deepEqual(empty.writes, [...expected, ...expected]); empty.verify()

// Pure metadata fixtures: none of these endpoints/paths are ever opened.
for (const objects of [
  [{ id: 1, name: 'explicit TCP', ip: '192.0.2.1', port: 502, active: 1 }],
  [{ id: 2, name: 'explicit RTU', transport: 'rtu', serialPath: 'SYNTHETIC_ONLY', active: 1 }],
  [{ id: 3, name: 'saved loopback', ip: '127.0.0.1', port: 8502, active: 0 }],
  [{ id: 4, name: '测试从站', active: 1 }, { id: 5, name: '本地模拟器', active: 0 }],
]) {
  const saved = fixture(objects)
  saved.run(); saved.verify(); assert.deepEqual(saved.writes, [], 'saved setups must not be reseeded')
}
const error = new Error('synthetic config read failure'), failed = fixture([], error)
assert.throws(failed.run, candidate => candidate === error)
assert.deepEqual(failed.writes, [], 'failed configuration reads must not be treated as empty')
failed.verify()
console.log('CLI DEMO DEFAULTS OK: actual pre-polling block with injected metadata/memory; empty, repeat, TCP, RTU, inactive, old demos and read failure; no CLI execution or device I/O')
