import assert from 'node:assert/strict'
import { setImmediate as tick } from 'node:timers/promises'
import { parseDashboardImport, createDefaultWidget } from '../apps/web/src/dashboard-model.ts'
import { hookDriver } from './fixtures/component-hook-driver.ts'

const draft = new Map<string, string>()
const inFlight = new Map<number, Promise<void>>()
const localStorage = {
  getItem: (key: string) => draft.get(key) ?? null,
  setItem: (key: string, text: string) => draft.set(key, text),
  removeItem: (key: string) => draft.delete(key),
}
let writable = true
let responseCode = 200
let server: any = null
const puts: any[] = []
const panel = () => hookDriver('use-dashboard-layout.ts', 'useDashboardLayout', {
  inFlight, localStorage, parseDashboardImport, loadDashboardLayout: () => null, saveDashboardLayout: () => true,
  window: { confirm: () => true },
  fetch: async (url: string, options: RequestInit) => {
    if (url.endsWith('network-settings')) return Response.json({ lanWriteUnlocked: writable })
    if (!options.method) return Response.json({ layout: server })
    const body = JSON.parse(String(options.body))
    puts.push(body)
    if (responseCode !== 200) return Response.json({ error: 'test' }, { status: responseCode })
    assert.equal(body.expectedUpdatedAt, server?.updatedAt ?? null)
    server = { widgets: body.widgets, updatedAt: 'revision-' + puts.length }
    return Response.json({ layout: server })
  },
}, 10)

const widget = createDefaultWidget('metric', null)
const view = panel()
await tick()
view.render().change([widget])
view.render().travel(true)
assert.equal(view.render().widgets.length, 0)
view.render().travel(false)
assert.equal(view.render().widgets.length, 1)
view.dispose()
await tick()
assert.equal(puts.length, 1, 'leaving immediately must flush the final state once')
assert.equal(view.lateWrites, 0)
assert.equal(server.widgets[0].id, widget.id)
const other = panel()
await tick()
responseCode = 503
other.render().change([])
other.render().retry()
await tick()
assert.equal(other.render().status, 'failed')
assert.equal(draft.size, 1)
responseCode = 409
other.render().retry()
await tick()
assert.equal(other.render().status, 'conflict')
assert.equal(other.render().writable, false)
assert.equal(draft.size, 1)
other.render().retry()
other.render() // commit reload and run the fetch effect
await tick()
assert.equal(other.render().widgets[0].id, widget.id)
assert.equal(draft.size, 0)
other.dispose()
writable = false
const readonly = panel()
await tick()
assert.equal(readonly.render().status, 'readonly')
readonly.render().change([])
readonly.dispose()
await tick()
assert.equal(puts.length, 3, 'a read-only session must not write layouts')
console.log('DASHBOARD SYNC OK: undo, redo, leave flush, retry, conflict with local recovery, read-only')
