import { execSync } from 'node:child_process'
import { copyFileSync, cpSync, existsSync, lstatSync, mkdirSync, readdirSync, readFileSync, realpathSync, rmSync, statSync, writeFileSync } from 'node:fs'
import { isBuiltin } from 'node:module'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { deflateSync } from 'node:zlib'
import { build, type Plugin } from 'esbuild'

const __dirname = dirname(fileURLToPath(import.meta.url))
const ROOT_DIR = resolve(__dirname, '..')
const DESKTOP_TAURI_DIR = join(ROOT_DIR, 'apps', 'desktop', 'src-tauri')
const ICONS_DIR = join(DESKTOP_TAURI_DIR, 'icons')
const BACKEND_OUT_DIR = join(DESKTOP_TAURI_DIR, 'resources', 'backend')
const WEB_DIST_DIR = join(ROOT_DIR, 'apps', 'web', 'dist')
const ROOT_NODE_MODULES = join(ROOT_DIR, 'node_modules')

const args = new Set(process.argv.slice(2))
const skipWebBuild = args.has('--skip-web-build')
const iconsOnly = args.has('--icons-only')
const bundleOnly = args.has('--bundle-only')

function crc32(buf: Uint8Array): number {
  let c = 0xffffffff
  for (let i = 0; i < buf.length; i++) {
    c ^= buf[i]
    for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1)
  }
  return (c ^ 0xffffffff) >>> 0
}

function pngChunk(type: string, data: Uint8Array): Buffer {
  const len = Buffer.alloc(4)
  len.writeUInt32BE(data.length, 0)
  const typeBuf = Buffer.from(type, 'ascii')
  const body = Buffer.concat([typeBuf, Buffer.from(data)])
  const crcBuf = Buffer.alloc(4)
  crcBuf.writeUInt32BE(crc32(body), 0)
  return Buffer.concat([len, body, crcBuf])
}

function encodePngRgba(width: number, height: number, rgba: Uint8Array): Buffer {
  const stride = width * 4 + 1
  const raw = Buffer.alloc(stride * height)
  for (let y = 0; y < height; y++) {
    raw[y * stride] = 0
    raw.set(rgba.subarray(y * width * 4, (y + 1) * width * 4), y * stride + 1)
  }
  const ihdr = Buffer.alloc(13)
  ihdr.writeUInt32BE(width, 0)
  ihdr.writeUInt32BE(height, 4)
  ihdr[8] = 8 // bit depth
  ihdr[9] = 6 // RGBA
  ihdr[10] = 0
  ihdr[11] = 0
  ihdr[12] = 0
  const sig = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10])
  return Buffer.concat([
    sig,
    pngChunk('IHDR', ihdr),
    pngChunk('IDAT', deflateSync(raw, { level: 9 })),
    pngChunk('IEND', Buffer.alloc(0)),
  ])
}

function distToSegment(px: number, py: number, x1: number, y1: number, x2: number, y2: number): number {
  const dx = x2 - x1
  const dy = y2 - y1
  const lenSq = dx * dx + dy * dy
  if (lenSq <= 1e-9) return Math.hypot(px - x1, py - y1)
  const t = Math.max(0, Math.min(1, ((px - x1) * dx + (py - y1) * dy) / lenSq))
  return Math.hypot(px - (x1 + t * dx), py - (y1 + t * dy))
}

function renderProbeStationIcon(size: number): Buffer {
  const rgba = new Uint8Array(size * size * 4)
  const wavePts: Array<[number, number]> = [
    [0.16, 0.56],
    [0.31, 0.56],
    [0.39, 0.30],
    [0.50, 0.72],
    [0.62, 0.38],
    [0.70, 0.56],
    [0.84, 0.56],
  ]
  const strokeHalf = Math.max(0.036, 1.35 / size)
  const aa = 1.15 / size

  for (let y = 0; y < size; y++) {
    for (let x = 0; x < size; x++) {
      const u = (x + 0.5) / size
      const v = (y + 0.5) / size

      // Rounded-square SDF in [0, 1]
      const margin = 0.06
      const radius = 0.22
      const cx = Math.abs(u - 0.5) - (0.5 - margin - radius)
      const cy = Math.abs(v - 0.5) - (0.5 - margin - radius)
      const sdf = Math.hypot(Math.max(cx, 0), Math.max(cy, 0)) + Math.min(Math.max(cx, cy), 0) - radius
      const bgAlpha = Math.max(0, Math.min(1, 0.5 - sdf / aa))
      if (bgAlpha <= 0) continue

      // Google-inspired Material 3 blue gradient (#1a73e8 -> #0b57d0)
      const g = Math.max(0, Math.min(1, (u * 0.35 + v * 0.65)))
      let r = 26 * (1 - g) + 11 * g
      let gr = 115 * (1 - g) + 87 * g
      let b = 232 * (1 - g) + 208 * g

      // Subtle top highlight sheen
      const sheen = Math.max(0, 1 - v * 2.1) * 18
      r = Math.min(255, r + sheen)
      gr = Math.min(255, gr + sheen)
      b = Math.min(255, b + sheen)

      // Crisp oscilloscope / Modbus pulse waveform in white
      let minDist = 1e9
      for (let i = 0; i < wavePts.length - 1; i++) {
        const [x1, y1] = wavePts[i]
        const [x2, y2] = wavePts[i + 1]
        const d = distToSegment(u, v, x1, y1, x2, y2)
        if (d < minDist) minDist = d
      }
      const waveCov = Math.max(0, Math.min(1, (strokeHalf - minDist) / aa + 0.5))

      // Signal node dot on peak
      const dotDist = Math.hypot(u - 0.84, v - 0.56)
      const dotCov = Math.max(0, Math.min(1, (strokeHalf * 1.45 - dotDist) / aa + 0.5))
      const fgCov = Math.max(waveCov, dotCov)

      const outR = Math.round(r * (1 - fgCov) + 255 * fgCov)
      const outG = Math.round(gr * (1 - fgCov) + 255 * fgCov)
      const outB = Math.round(b * (1 - fgCov) + 255 * fgCov)
      const idx = (y * size + x) * 4
      rgba[idx] = outR
      rgba[idx + 1] = outG
      rgba[idx + 2] = outB
      rgba[idx + 3] = Math.round(bgAlpha * 255)
    }
  }
  return encodePngRgba(size, size, rgba)
}

function encodeIcoFromPngs(entries: Array<{ size: number; png: Buffer }>): Buffer {
  const header = Buffer.alloc(6)
  header.writeUInt16LE(0, 0) // reserved
  header.writeUInt16LE(1, 2) // ICO
  header.writeUInt16LE(entries.length, 4)

  const dirEntries: Buffer[] = []
  let offset = 6 + entries.length * 16
  for (const { size, png } of entries) {
    const dir = Buffer.alloc(16)
    dir[0] = size >= 256 ? 0 : size
    dir[1] = size >= 256 ? 0 : size
    dir[2] = 0
    dir[3] = 0
    dir.writeUInt16LE(1, 4) // color planes
    dir.writeUInt16LE(32, 6) // bits per pixel
    dir.writeUInt32LE(png.length, 8)
    dir.writeUInt32LE(offset, 12)
    dirEntries.push(dir)
    offset += png.length
  }
  return Buffer.concat([header, ...dirEntries, ...entries.map(e => e.png)])
}

export function generateDesktopIcons(): void {
  mkdirSync(ICONS_DIR, { recursive: true })
  const png16 = renderProbeStationIcon(16)
  const png32 = renderProbeStationIcon(32)
  const png48 = renderProbeStationIcon(48)
  const png128 = renderProbeStationIcon(128)
  const png256 = renderProbeStationIcon(256)

  writeFileSync(join(ICONS_DIR, '32x32.png'), png32)
  writeFileSync(join(ICONS_DIR, '128x128.png'), png128)
  writeFileSync(join(ICONS_DIR, '128x128@2x.png'), png256)
  writeFileSync(join(ICONS_DIR, 'icon.png'), png256)
  writeFileSync(join(ICONS_DIR, 'icon.ico'), encodeIcoFromPngs([
    { size: 16, png: png16 },
    { size: 32, png: png32 },
    { size: 48, png: png48 },
    { size: 256, png: png256 },
  ]))
}

function packageRootName(specifier: string): string {
  if (specifier.startsWith('@')) {
    const parts = specifier.split('/')
    return parts.length >= 2 ? `${parts[0]}/${parts[1]}` : specifier
  }
  return specifier.split('/')[0]
}

function isNonWin32PlatformOptional(pkgName: string): boolean {
  const lower = pkgName.toLowerCase()
  const nonWinMarkers = ['-darwin-', '-linux-', '-freebsd-', '-android-', '-sunos-', '-openbsd-', '-win32-arm64', '-win32-ia32']
  return nonWinMarkers.some(marker => lower.includes(marker))
}

function resolvePackageDir(pkgName: string, searchBases: string[]): string | null {
  for (const base of searchBases) {
    const candidate = join(base, ...pkgName.split('/'))
    if (existsSync(candidate) && existsSync(join(candidate, 'package.json'))) {
      return candidate
    }
  }
  return null
}

function isIgnoredRuntimePackage(pkgName: string): boolean {
  if (pkgName.startsWith('@types/')) return true
  if (pkgName === 'typescript' || pkgName === 'react' || pkgName === 'react-dom' || pkgName === 'vite' || pkgName === 'esbuild') return true
  return isNonWin32PlatformOptional(pkgName)
}

function readPackageDeps(pkgDir: string): string[] {
  try {
    const pkg = JSON.parse(readFileSync(join(pkgDir, 'package.json'), 'utf8')) as {
      dependencies?: Record<string, string>
      optionalDependencies?: Record<string, string>
      peerDependencies?: Record<string, string>
    }
    const names = new Set<string>()
    for (const dep of Object.keys(pkg.dependencies ?? {})) {
      if (!isIgnoredRuntimePackage(dep)) names.add(dep)
    }
    for (const dep of Object.keys(pkg.optionalDependencies ?? {})) {
      if (!isIgnoredRuntimePackage(dep)) names.add(dep)
    }
    for (const dep of Object.keys(pkg.peerDependencies ?? {})) {
      if (!isIgnoredRuntimePackage(dep)) names.add(dep)
    }
    return [...names]
  } catch {
    return []
  }
}

function copyPackageFiltered(srcDir: string, destDir: string, pkgName: string): void {
  const realSrc = realpathSync(srcDir)
  mkdirSync(dirname(destDir), { recursive: true })
  cpSync(realSrc, destDir, {
    recursive: true,
    dereference: true,
    filter: (sourcePath: string) => {
      const normalized = sourcePath.replace(/\\/g, '/')
      // Keep only Windows x64 prebuilds for serialport native bindings
      if (pkgName === '@serialport/bindings-cpp' && normalized.includes('/prebuilds/')) {
        const idx = normalized.indexOf('/prebuilds/')
        const rest = normalized.slice(idx + '/prebuilds/'.length)
        if (!rest) return true
        const firstSeg = rest.split('/')[0]
        return firstSeg === 'win32-x64'
      }
      // Exclude nested .git or huge test suites inside third-party packages
      const segs = normalized.split('/')
      const base = segs[segs.length - 1]
      if (base === '.git' || base === '.github') return false
      return true
    },
  })
}

function collectAndCopyRuntimeNodeModules(rootExternals: Set<string>, destNodeModules: string): number {
  const copied = new Set<string>()
  const queue: Array<{ name: string; searchBases: string[] }> = []

  for (const pkg of rootExternals) {
    queue.push({ name: pkg, searchBases: [ROOT_NODE_MODULES] })
  }

  while (queue.length > 0) {
    const item = queue.shift()!
    if (copied.has(item.name)) continue
    if (item.name.startsWith('@probebench/')) continue
    if (isNonWin32PlatformOptional(item.name)) continue

    const srcDir = resolvePackageDir(item.name, item.searchBases)
    if (!srcDir) continue

    copied.add(item.name)
    const destDir = join(destNodeModules, ...item.name.split('/'))
    copyPackageFiltered(srcDir, destDir, item.name)

    // Traverse transitive dependencies (checking nested node_modules first, then root)
    const nestedNm = join(srcDir, 'node_modules')
    const nextBases = existsSync(nestedNm) ? [nestedNm, ROOT_NODE_MODULES] : [ROOT_NODE_MODULES]
    for (const dep of readPackageDeps(srcDir)) {
      if (!copied.has(dep)) queue.push({ name: dep, searchBases: nextBases })
    }

    // Also traverse dependencies of any nested node_modules directories that were copied along
    const copiedNestedNm = join(destDir, 'node_modules')
    if (existsSync(copiedNestedNm) && lstatSync(copiedNestedNm).isDirectory()) {
      for (const entry of readdirSync(copiedNestedNm)) {
        if (entry.startsWith('.')) continue
        if (entry.startsWith('@')) {
          const scopeDir = join(copiedNestedNm, entry)
          if (!statSync(scopeDir).isDirectory()) continue
          for (const sub of readdirSync(scopeDir)) {
            const subDir = join(scopeDir, sub)
            if (existsSync(join(subDir, 'package.json'))) {
              for (const dep of readPackageDeps(subDir)) {
                if (!copied.has(dep)) queue.push({ name: dep, searchBases: [join(subDir, 'node_modules'), copiedNestedNm, ROOT_NODE_MODULES] })
              }
            }
          }
        } else {
          const subDir = join(copiedNestedNm, entry)
          if (existsSync(join(subDir, 'package.json'))) {
            for (const dep of readPackageDeps(subDir)) {
              if (!copied.has(dep)) queue.push({ name: dep, searchBases: [join(subDir, 'node_modules'), copiedNestedNm, ROOT_NODE_MODULES] })
            }
          }
        }
      }
    }
  }
  return copied.size
}

async function bundleBackend(outFile: string): Promise<Set<string>> {
  const externalPackages = new Set<string>()
  const workspacePlugin: Plugin = {
    name: 'probestation-workspace-bundle',
    setup(buildApi) {
      buildApi.onResolve({ filter: /^[^.\/\\]/ }, args => {
        if (args.kind === 'entry-point' || /^[a-zA-Z]:[\\/]/.test(args.path)) {
          return null
        }
        if (args.path.startsWith('node:') || isBuiltin(args.path)) {
          return { path: args.path, external: true }
        }
        if (args.path.startsWith('@probebench/')) {
          const rest = args.path.slice('@probebench/'.length)
          const [pkg, ...sub] = rest.split('/')
          const pkgRoot = join(ROOT_DIR, 'packages', pkg)
          if (sub.length === 0) {
            const entry = join(pkgRoot, 'src', 'index.ts')
            if (existsSync(entry)) return { path: entry }
          } else {
            const subPath = join(pkgRoot, ...sub)
            for (const candidate of [subPath, `${subPath}.ts`, join(subPath, 'index.ts')]) {
              if (existsSync(candidate) && statSync(candidate).isFile()) return { path: candidate }
            }
          }
        }
        externalPackages.add(packageRootName(args.path))
        return { path: args.path, external: true }
      })
    },
  }

  await build({
    entryPoints: [join(ROOT_DIR, 'apps', 'cli', 'src', 'main.ts')],
    outfile: outFile,
    bundle: true,
    platform: 'node',
    format: 'esm',
    target: 'node22',
    sourcemap: false,
    logLevel: 'warning',
    plugins: [workspacePlugin],
  })

  return externalPackages
}

function dirSizeBytes(dir: string): number {
  let total = 0
  if (!existsSync(dir)) return 0
  for (const entry of readdirSync(dir, { withFileTypes: true })) {
    const p = join(dir, entry.name)
    if (entry.isDirectory()) total += dirSizeBytes(p)
    else if (entry.isFile()) total += statSync(p).size
  }
  return total
}

async function main() {
  console.log('[desktop:stage] 生成 Windows 应用图标…')
  generateDesktopIcons()
  if (iconsOnly) {
    console.log(`[desktop:stage] 图标已生成：${ICONS_DIR}`)
    return
  }

  if (!skipWebBuild) {
    console.log('[desktop:stage] 构建前端静态资源 (apps/web/dist)…')
    execSync('npm run build:web', { cwd: ROOT_DIR, stdio: 'inherit' })
  }
  if (!existsSync(join(WEB_DIST_DIR, 'index.html'))) {
    throw new Error(`未找到前端构建产物：${WEB_DIST_DIR}`)
  }

  if (bundleOnly && existsSync(join(BACKEND_OUT_DIR, 'node_modules'))) {
    console.log('[desktop:stage] 仅重新打包后端 server.mjs…')
    await bundleBackend(join(BACKEND_OUT_DIR, 'server.mjs'))
    if (!skipWebBuild) {
      execSync('npm run build:web', { cwd: ROOT_DIR, stdio: 'inherit' })
      rmSync(join(BACKEND_OUT_DIR, 'web-dist'), { recursive: true, force: true })
      cpSync(WEB_DIST_DIR, join(BACKEND_OUT_DIR, 'web-dist'), { recursive: true })
    }
    console.log('[desktop:stage] 完成（增量更新 server.mjs）')
    return
  }

  console.log('[desktop:stage] 清理并重建桌面后端资源目录…')
  rmSync(BACKEND_OUT_DIR, { recursive: true, force: true })
  mkdirSync(BACKEND_OUT_DIR, { recursive: true })

  console.log('[desktop:stage] 打包后端入口与内部工作区包 (server.mjs)…')
  const externalPackages = await bundleBackend(join(BACKEND_OUT_DIR, 'server.mjs'))
  // Ensure DuckDB native win32-x64 binding, serialport cpp bindings, and lazy-loaded ExcelJS are always included
  externalPackages.add('@duckdb/node-bindings-win32-x64')
  externalPackages.add('@serialport/bindings-cpp')
  externalPackages.add('exceljs')

  writeFileSync(
    join(BACKEND_OUT_DIR, 'package.json'),
    JSON.stringify({ name: 'probestation-backend', version: '0.1.0', private: true, type: 'module' }, null, 2) + '\n',
    'utf8',
  )

  console.log('[desktop:stage] 复制便携 Node 运行时与前端构建产物…')
  const nodeExeDest = join(BACKEND_OUT_DIR, process.platform === 'win32' ? 'node.exe' : 'node')
  copyFileSync(process.execPath, nodeExeDest)
  cpSync(WEB_DIST_DIR, join(BACKEND_OUT_DIR, 'web-dist'), { recursive: true })

  console.log(`[desktop:stage] 收集运行时依赖 (${externalPackages.size} 个顶层外部包)…`)
  const copiedCount = collectAndCopyRuntimeNodeModules(externalPackages, join(BACKEND_OUT_DIR, 'node_modules'))

  const totalMb = (dirSizeBytes(BACKEND_OUT_DIR) / (1024 * 1024)).toFixed(1)
  console.log(`[desktop:stage] 完成：已打包 server.mjs、node.exe、web-dist 与 ${copiedCount} 个运行时依赖包（合计 ${totalMb} MB）`)
  console.log(`[desktop:stage] 输出目录：${BACKEND_OUT_DIR}`)
}

main().catch(err => {
  console.error('[desktop:stage] 失败：', err)
  process.exit(1)
})
