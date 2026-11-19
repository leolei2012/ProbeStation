# @probebench/cli

ProbeStation 启动入口：装配全部插件并启动完整应用。

## 运行

```bash
# 构建前端 + 启动完整应用（http://localhost:9090）
npm run start

# 不重建前端，直接启动（若 dist 已存在）
npm run dev
```

## 装配的插件（按依赖顺序）

1. `config`（SQLite 元数据 → `data/config.db`）
2. `store`（DuckDB 时序 → `data/poll.duckdb`，2s 定期 flush）
3. `modbus`（jsmodbus 驱动）
4. `api`（Fastify REST+WS + 前端静态托管，监听 9090）
5. `poller`（循环轮询，1s 间隔）

## 启动逻辑

- 没有设备配置时，不创建设备、分组或点位，不自动轮询局域网或回环地址；只向本机模拟器内存写入五个合成初值（地址 1、2、4096–4098），不使用定时器覆盖。
- 已有配置原样保留（包括旧版保存的演示设备），不重写模拟器初值。`poller.startAll()` 仍轮询配置中启用的设备。
- `app.listen(9090)` 提供 REST + WS + 前端。
- CLI 仍会打开数据文件、装配采集插件并启动监听，不是离线测试入口。本轮验收只使用注入的假配置与内存，不执行 CLI。纯 mock 界面可用仓库的 `npm run preview:picker` 等入口。

## 数据目录

- `data/`（gitignore）：运行时 SQLite + DuckDB 文件，删掉即重置。
