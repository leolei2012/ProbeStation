# @probebench/cli

ProbeStation 启动入口：装配全部插件并启动完整应用。

## 运行

```bash
# 构建前端 + 启动完整应用（http://localhost:9090）
npm run start

# 不重建前端，直接启动（若 dist 已存在）
npm run dev
```

## 主要服务

1. `config`（SQLite 元数据 → `data/config.db`）
2. `store`（DuckDB 时序 → `data/poll.duckdb`，2s 定期 flush）
3. `modbus`（jsmodbus 驱动）
4. `mcp`（可选，默认端口 9091）
5. `slave`（内置模拟从站默认端口 8502）
6. `poller`（按设备和分组设置轮询）
7. `api`（Fastify REST + WS 与前端静态托管，默认端口 9090）

## 启动逻辑

- 没有设备配置时，不创建设备、分组或点位，不自动轮询局域网或回环地址；只向本机模拟器内存写入五个合成初值（地址 1、2、4096–4098），不使用定时器覆盖。
- 已有配置原样保留（包括旧版保存的演示设备），不重写模拟器初值。`poller.startAll()` 仍轮询配置中启用的设备。
- CLI 检查 Web 和 MCP 的实际监听地址与端口后，再打开数据库并启动服务。需要预览模拟界面时，可用 `npm run preview:picker`。

## 端口、重启和退出

- CLI 默认使用当前工作目录下的 `data/`。Windows 桌面安装版默认使用 `%LOCALAPPDATA%\ProbeStation`，便携版使用程序旁的 `data/`。指定 `PROBESTATION_DATA_DIR` 可覆盖目录。
- 网络设置保存在数据目录的 `runtime-config.json`。可在本机设置页保存并重启服务。CLI 先等待原服务停止和采样写入完成，再重新监听。桌面版由托盘程序拉起新进程。
- 启动页的“恢复默认端口并重启”只重置 Web、MCP 和内置模拟从站的端口，保留监听范围、MCP 开关和令牌、局域网权限及管理口令。CLI 可用 `node --import tsx apps/cli/src/main.ts --reset-network-ports` 执行相同操作。环境变量指定的端口仍优先。
- 如果配置文件损坏或无法读取，启动会提示错误。通过桌面托盘的“打开数据目录”修复该文件后重试。
- CLI 按 Ctrl+C 退出。桌面版关闭窗口会继续后台采集，选择托盘菜单中的“退出 ProbeStation”可停止服务并等待缓存写入。
