import { copyFileSync, cpSync, existsSync, mkdirSync, rmSync, writeFileSync } from 'node:fs'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const __dirname = dirname(fileURLToPath(import.meta.url))
const ROOT_DIR = resolve(__dirname, '..')
const TAURI_DIR = join(ROOT_DIR, 'apps', 'desktop', 'src-tauri')
const RELEASE_EXE = join(TAURI_DIR, 'target', 'release', 'probestation-desktop.exe')
const STAGED_BACKEND = join(TAURI_DIR, 'resources', 'backend')
const OUT_DIR = join(ROOT_DIR, 'apps', 'desktop', 'dist-portable', 'ProbeStation-Portable')

if (!existsSync(RELEASE_EXE)) {
  console.error(`[desktop:portable] 未找到 Release 可执行文件：${RELEASE_EXE}`)
  console.error('请先执行：npm run build:desktop（或 cargo build --release --manifest-path apps/desktop/src-tauri/Cargo.toml）')
  process.exit(1)
}
if (!existsSync(join(STAGED_BACKEND, 'server.mjs'))) {
  console.error(`[desktop:portable] 未找到后端资源目录：${STAGED_BACKEND}`)
  console.error('请先执行：npm run stage:desktop')
  process.exit(1)
}

rmSync(OUT_DIR, { recursive: true, force: true })
mkdirSync(join(OUT_DIR, 'resources'), { recursive: true })

copyFileSync(RELEASE_EXE, join(OUT_DIR, 'ProbeStation.exe'))
cpSync(STAGED_BACKEND, join(OUT_DIR, 'resources', 'backend'), { recursive: true })
writeFileSync(
  join(OUT_DIR, 'portable.flag'),
  'Presence of this file switches ProbeStation Desktop to portable mode (storing data in ./data).\n',
  'utf8',
)
writeFileSync(
  join(OUT_DIR, 'README-使用说明.txt'),
  [
    'ProbeStation 绿色便携版',
    '========================',
    '1. 双击 ProbeStation.exe 即可启动（无需安装，无需预先安装 Node.js）。',
    '2. 同目录下存在 portable.flag，所有配置、SQLite 与 DuckDB 历史数据会自动保存在本目录 ./data 下。',
    '3. 若要切换回默认系统目录（%LOCALAPPDATA%\\ProbeStation），删除 portable.flag 即可。',
    '4. 关闭主窗口会自动最小化到右下角系统托盘，保持 Modbus 采集、局域网 Web 面板与 MCP 服务持续运行；如需完全退出，请右键托盘图标选择「退出 ProbeStation」。',
    '5. 可在主界面左下角「设置 → 网络与服务」中修改 Web / MCP / 模拟从站端口与局域网只读保护。',
    '',
  ].join('\r\n'),
  'utf8',
)

console.log(`[desktop:portable] 绿色便携版已生成：${OUT_DIR}`)
