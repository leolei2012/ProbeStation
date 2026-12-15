---
name: probestation-operator
description: 使用 ProbeStation 操作 Modbus TCP/RTU 主站和从站，通过 MCP、REST 或 Web UI 配置设备角色、点位和告警，读取快照、查询历史、使用来源绑定协议写主站保持寄存器和诊断通信。适用于操作本软件，不用于一般前端开发。
---

# ProbeStation 操作指南

主站保持寄存器 GUI/MCP 已恢复来源绑定写入（TCP/RTU，FC06/FC16）：GUI 输入原始值，选择写入方式后直接点“写入”或按 Enter，程序自动准备、校验并发送。MCP 用 `write_register`，支持 `slave_id/register_id` 精确选点、`method: single/multiple` 和 `value_mode: raw/physical`，默认 multiple/physical；写原始开关值时明确传 raw。建议每条新指令传唯一 UUID `request_id`，结果丢失用 `get_register_write_result {operation_id: 原request_id}` 查询，不重发。重复 request_id 只返回原操作，即使 value 改变也不再发送；不同指令使用新 ID。`0x1000` 的 `0/1` 不需要改成写分组。歧义返回候选、不猜从站。新 REST 使用 `/api/registers/:id/write/prepare` 与 `/api/register-writes/:id/execute`，不得回退到禁用的旧 `/write`。尚未接纳的计划可通过 `/:id/cancel` 取消；已接纳的请求不受取消影响。完整请求和边界见[来源绑定写入](../develop/213-寄存器来源绑定写入.md)。

本指南按 2026-10-27 仓库源码核对。先确认用户要操作的服务地址和设备；优先复用运行中的服务。工具自动化优先使用 MCP，缺少 MCP 时使用 REST；界面操作或曲线交互使用 Web UI。

此目录是可独立分发的 skill。其他 agent 可直接读取本文件；仅放在 `docs` 下不会自动注册到客户端的技能列表。需要自动发现时，将整个 `probestation-operator` 目录复制到目标客户端的 skills 目录。

## 1. 接入与启动

| 服务 | 默认地址 | 用途 |
|---|---|---|
| Web / REST | `http://localhost:9090` | 页面及 `/api` 接口 |
| 健康检查 | `http://localhost:9090/health` | 服务存活，不代表设备通信成功 |
| MCP | `http://localhost:9091/mcp` | Streamable HTTP、有状态会话 |
| WebSocket | `ws://localhost:9090/ws` | 配置变化和采集结果推送 |
| 内置 Modbus 模拟器 | `127.0.0.1:8502` | 示例设备 |

远程使用时将 localhost 换成运行 ProbeStation 的主机地址。MCP 端点不是普通 REST，使用客户端的 MCP 连接流程，发现工具及其当前 schema；工具名前缀由客户端决定。

需要本地启动时，在仓库根目录执行：

```powershell
node --version
node -e "require('node:sqlite'); console.log('sqlite available')"
npm install
$env:PROBESTATION_DATA_DIR = Join-Path (Get-Location) 'data'
npm run start
```

使用支持 `node:sqlite` 的 Node（工程要求 >=22.19.0）。`npm run start` 会先构建前端再启动后端。数据目录应指向已有实例使用的位置，不要为了修复空列表随意切换目录。默认目录是**进程 cwd 下的 data**，`npm run dev` 的 workspace 工作目录可能不同；显式设置绝对数据目录可避免看似丢失配置。

数据目录包含 `config.db`、`poll.duckdb` 和 `firmware/`。更新或迁移前停止实例并备份整个目录；不要用删除目录解决普通启动故障，也不要让两个实例同时使用它。

**启动有实际副作用**：入口会开始轮询已启用设备。空配置首次启动还会创建 `192.168.90.176:8899` 的“测试从站”和本地模拟器；前者是真实网络目标，不能假设启动就是纯模拟。只做文档或 UI 验证时不必启动设备后端。创建或更新设备也可能开始轮询或重连，应限定在用户指定的设备范围内。

## 2. 先识别设备和点位，再读数

常用工作流：`list_devices` → 根据名称及连接信息确定 ID → `list_registers` → `get_device_snapshot`。不要照抄示例 ID，也不要只根据“已连接”判断数据新鲜度。

三个概念必须区分：

- `device_id` / REST `object_id`：平台设备 ID。
- `register_id`：平台配置记录 ID，用于修改点位定义等操作。
- `address` / `start_address`：Modbus 协议地址，通常从 0 开始；不是数据库 ID，也不能直接把手册中的 40001 当协议地址。先核对手册约定。

同一地址在不同数据区是不同点位：

| area | 读取功能码 | 含义 |
|---|---|---|
| `coil` | 1 | 线圈 |
| `discrete-input` | 2 | 离散输入 |
| `holding-register` | 3 | 保持寄存器 |
| `input-register` | 4 | 输入寄存器 |

`read_register`、`query_history` 都要求 device_id/area/address；新增可选 slave_id 或 register_id 用于消除同址歧义，register_id 不能代替必需字段，双条件必须一致。旧示例若只传 register_id 仍不适用。以下是 MCP 工具参数示意，ID 和地址必须替换为发现结果：

```json
{"device_id": 1, "area": "holding-register", "address": 0}
```

`read_register` 读取采集缓存，并不主动发一次新的 Modbus 读取。报告值时同时报告 timestamp、quality、连接/暂停状态；null 或旧时间不能当作当前有效读数。可结合 `get_device_health`、`get_raw_frames` 诊断。多从站同设备/area 重复地址时，未精确选择会返回结构化 candidates；按用户已明确的来源传 slave_id，或从候选/list_registers 发现后传 register_id。同从站重复语义定义也需 register_id。不得为了查询成功任选第一个候选；所选 ID、从站、设备、area/address 必须一致，旧 NULL 来源不会因显式选择变为可信。

### 离线点表诊断（2026-11-06）

`diagnose_points {device_id}` 是只读结构检查，不连接/轮询设备、不查询历史或改变采样周期。报告 errors/warnings、位置和相关点位 ID；先区分确定错误与可能有意的重复/覆盖定义，不因警告自动扩组/删点或改配置。ok 仅表示本轮结构规则没有错误，不表示联机或 PASS/FAIL。默认被多字覆盖的 int16 占位行是兼容行为；quantity 元数据不决定字宽。同址不同从站不作物理冲突，但无来源语义导入仍可能警告。

不运行服务时可直接对用户指定 JSON 备份执行 `npm run diagnose:points -- "备份.json"`；只读，不导入或恢复配置，不打开配置/历史数据库。详细范围见仓库 docs/develop/05-离线点表诊断.md。

## 3. 配置和控制

新版本MCP配置编辑须使用条件：先`get_device_edit_snapshot {device_id}`核对expected，再`update_device {device_id, expected, ...变更}`。分组先`get_group_edit_snapshot {group_id}`读取revision及完整点位/告警，再用同一`expected_revision`调用`preview_group_update`核对原变更；更新时原条件和变更保持一致，涉及删除须显式传已核对的`confirmed_delete_register_ids`、`confirmed_delete_rule_ids`。读取/预览只读配置，不连接设备。

缺条件的旧更新调用返回`CONFIG_PRECONDITION_REQUIRED`（428），冲突返回409；不要自动重读新条件给旧草稿放行或改走无条件REST。先查看实际tools/list，缺新工具时报告版本限制。保存成功保留记录字段并新增configuration_saved/warnings；已保存但连接应用、通知或日志失败需核对运行状态，不重复保存。点位先`get_register_edit_snapshot {register_id}`核对，再`update_register {register_id, expected, ...旧变更字段}`携带原条件，禁止用新快照自动放行旧草稿。助手确认/撤销也使用提案及提交时原条件，旧提案缺条件须重新发起。旧REST、窄状态命令和录制等未统一具备条件更新，不能泛称全平台防并发覆盖。详见[最新迁移与剩余调用](../develop/38-点位调用与助手提案条件保护.md)。

- 先检查设备 `mode`：`master` 主动读取外部设备，`slave` 在本机监听外部主站。`create_device` / `update_device` 支持 mode 和 transport；省略 mode 创建主站。切换角色会释放旧连接或监听，不能只把远端 IP 原样用于本地监听。
- TCP 从站填写本机监听地址（例如 `0.0.0.0`）和未占用端口；外部主站连接运行本软件的电脑实际 IP，不连接 `0.0.0.0`。RTU 从站占用独立串口，数据位必须为 8，从站号 1–247；不能与启用的主站设备共用该串口。
- 从站没有扫描间隔，等待外部主站读写。`get_device_health` 的 connected 对从站表示监听已启动，polling=false，poll_interval_ms=null；slave_service 提供 running、error、requests、connections 等状态。请求数/连接数为 0 是正常等待，不是“未连接”故障。端口占用或串口打不开才是服务异常。
- 每个从站设备拥有独立的四区内存，配置和点位持久保存；内存值在程序重启后清零。停用后再启用保留本次运行内存，切换角色或删除设备会释放其内存。
- TCP：核对 IP、端口、从站号。RTU：核对 `serial_path`、波特率、校验、停止位、数据位，避免其他进程占用串口。具体字段以 `create_device` / `update_device` 的 schema 为准。
- `create_group` 参数包括 device_id、name、function_code、start_address、quantity、slave_id。它会自动创建覆盖该范围的 int16 点位；创建后重新 list_registers，再 update_register，避免重复建点。
- 多字类型必须落在组读取范围内，例如 32 位值需要相邻两个 16 位字。按设备文档核对类型、字序及地址，不把“数据不足”改成 0。
- `set_device_active {device_id, active}` 控制主站连接与采集，或启动/停止从站监听；`set_group_active {group_id, active}` 暂停/恢复组的数据发布，不能视为禁止外部主站访问从站内存。优先用明确状态，避免重复调用 toggle 导致状态反转。
- `set_poll_interval` 只修改主站默认间隔。新设备默认整轮扫描（`cycle`），分组可用 `intervalMs` 覆盖默认值。旧库缺少调度模式时按逐组步进（`step`）轮转。读取 `GET /api/monitor_objects/:id/modbus-schedule` 核对计划，带 `?stats=1` 获取实测周期、成功率、响应时间、重试和读取负载。1 ms 是设置下限，实际采样取决于传输和响应耗时。
- `import_points` 支持 JSON/CSV 语义配置，逐点可提供slave_id/register_id；歧义行跳过并返回候选，不任选首项。缺字段/缺列保留原值，有列空值仍按旧规则清空/默认；检查updated/skipped/errors/details/warnings/parse，不把部分成功当全部成功。见 [语义导入规则](../develop/07-语义点表安全导入.md)。全量Excel点位表使用 `export_points_xlsx` / `import_points_xlsx`，按工具 schema 提供文件参数。先查看现有定义及导出结果，确认目标映射。

写入、OTA、删除配置、缩短历史保留时间都不是观测所必需的步骤。只在用户已授权的范围执行；目标或写值单位不清楚时先补齐信息，不重复索要已明确给予的授权。

MCP `write_register` 现在走来源绑定发送链路，支持主站保持寄存器 FC06/FC16；缺少新后台能力时返回 DEVICE_WRITE_BLOCKED。`ota_upgrade` 及无条件 REST 写值/从站内存/升级启动入口仍禁用。MCP value_mode 默认 physical 会反算 factor/offset，明确传 raw 才直接编码原始值；GUI/新 REST 的 value 始终为原始值。单字可选 single 或 multiple，多字只用 multiple。检查回执 state，acknowledged 仅表示协议确认，不证明设备实际动作；unknown 请查询原 ID 并核实，不盲目重复写入。

#### 通道写入状态

收到 REGISTER_WRITE_BLOCKED 时，用 `list_pending_register_writes {device_id}` 查询同一物理通道上仍处于 `sending` 的操作，包含同串口其他设备和点位的写入。GUI 在写入窗口显示相同信息，明细默认折叠。REST 可用 GET `/api/registers/:id/write/pending`，请求头为 `x-probestation-write:1`。查询不会发送指令。

超时、无有效回执和旧版 `reviewed-unknown` 记录已结束处理，按原 ID 查询结果为 `unknown`。这些历史回执不占通道，也不会自动重发。重用原请求 ID 只返回原回执。用户明确提交的新指令用新的请求 ID。

完整匹配的 Modbus 异常码 01 回执自动记为 `rejected`，表示设备拒绝本次功能码。旧版误记成 `unknown` 的同类回执在启动时自动修正并保留历史。

### 点位表和告警

使用 v2 XLSX：设备信息、每分组一个 sheet、独立“告警规则”sheet；旧版不兼容。无告警也保留告警表头。每条告警一行：分组、功能码、起始地址、告警条件、原始值阈值、告警提示；按分组名 + 功能码 + 地址定位，支持同一点多个规则，不填数据库 ID 或 JSON。分组表“告警数量”为派生统计。

`import_points_xlsx` 全量覆盖该设备的分组、点位和告警，导入后ID会重建，需重新发现。先完整校验再事务替换，错误保留原配置；没有分组页拒绝清空。现保留显式分组从站/范围、独立quantity及零倍率，检查dtype完整字宽且不补占位。检查errors/warnings：缺来源/FC的旧默认1/FC03、缺范围的推导和提交后通知/日志失败都有可能返回警告；不可直接当作已回滚并重试。其他格式限制见[字段规则](../develop/09-XLSX点表字段保真.md)，不承诺等同JSON完整备份。详细格式和模板见仓库 `docs/product/10-点位表xlsx规范与模板.md`、`docs/pointsheet-template-example.xlsx`。

点位页签可能经过清洗/截断/去重，原组名以B1为准。告警G引用实际页签，点位L/告警H可选“点位标识”引用全文件唯一标签，支持同页同址多定义各自告警。文件标识不是数据库register_id，导入不保存，不可用于读取/修改其他工具。修改页签/组名/标识时同步G/A/H，所有提供条件需一致；缺ID时只接受唯一匹配，失效/冲突/歧义不选首项。无法表示的组名仍明确拒绝。见[页签边界](../develop/10-XLSX工作表名称与告警定位.md)及[文件内点位标识](../develop/11-XLSX文件内点位标识.md)。

告警比较按点位类型解码后的原始值，支持 >、>=、==、<=、<、!=，不应用 factor/offset。界面在“配置”模式的具体点位“告警”入口设置；触发时顶部提示，原始值和物理值标红；旧值、暂停、错误或不完整数据不当作有效触发值。

MCP 用 `list_alarm_rules` 查询，`create_alarm_rule {register_id, operator, threshold, message?}` 新增，`update_alarm_rule {rule_id, operator?, threshold?, message?}` 编辑（省略保留，message=null 清空），`delete_alarm_rule {rule_id}` 删除。REST `/api/rules` 也支持管理（POST/PUT `/:id`：registerId、operator、threshold、message；DELETE `/:id`）。

`delete_device {device_id}` 删除设备及其分组、点位和告警，停止连接/监听，但保留历史；需要清理历史时单独指定范围，不将删除设备等同于删除数据。

### MBP/MBS文件导入（2026-11-06）

现有REST /api/monitor_objects/:id/import 在用户明确要求导入时才用。新代码按原始窗口索引追加组与点位，事务成功后一次通知，不覆盖已有配置或自动修复旧错配。返回“已提交但通知失败”警告时先核对，不能当作未执行而再次导入；写入失败且回滚失败会明确报结果不确定，应先调查。MBP仍按默认从站1及旧INI地址规则处理并提示，不能假称已从未知字段恢复真实来源；MBS头部已知编号会保留到组，不改变设备自身编号。只用合成文件完成过本轮测试，未实机或真实配置验收。

## 4. 历史查询和录制

`query_history` 示例：

```json
{"device_id": 1, "area": "holding-register", "address": 0, "start": "2026-09-28T00:00:00Z", "end": "2026-09-28T01:00:00Z", "limit": 2000, "offset": 0}
```

按用户指定的时区构造起止时间，使用带时区的 ISO 字符串，含起止两端。跨时区对齐用 MCP 的 `timestamp_ms` 或 REST 的 `timestampMs`。无时区的 `ts` 按服务器本地时间解释。

- limit 默认 2000，上限 200000；需要完整数据时通过 offset 分页，直到返回数量小于请求数量。不要将首批数据声称为整个区间。
- 读取每条的 `register_id`、`version_id`、`alias`、`slave_id` 和 `verification`。同一地址的名称、类型、从站和系数可能随时间变化，通过 `versions` 核对有效期，含 `valid_from_ms`、不含 `valid_to_ms`。多个版本共用地址时，顶层名称或字宽可能为空。重叠候选需使用 `slave_id` 或 `register_id` 明确选择。
- 单字的 `raw_value` 保留原始 16 位字，已核实的 `value` 含语义换算。早于 `legacy_before_ms` 的兼容解码仅供参考。找不到生效版本的采样保留原始字，`reason=no-active-point-version`。多字值需按 `register_width` 从 REST 历史获取相邻字，核对设备、从站、数据区、毫秒时间、批次和质量后组合。
- `get_device_stats` 检查历史覆盖区间；`get_data_retention` 检查保留规则。保留 0 表示永久，设备覆盖优先全局。
- `export_history {device_id,start,end,format?,register_ids?,tz_offset_min?,value_mode?}` 生成 CSV（默认）或 XLSX。把 `b64` 解码保存到用户指定位置，核对 `bytes`。`tz_offset_min` 只影响时间展示，中国填 480。`value_mode` 可选 `raw`（默认，按类型解码）、`physical`（物理值）或 `both`。使用正的点位 ID，一次选取即可导出该时间范围内的多个版本。省略点位时导出区间内所有适用点位。
- MCP 和网页下载每次最多读取 20 万条原始记录。结果以时间戳为行、版本为列。需要逐条原始数据或超出容量时，用 `/api/data/object/page` 逐页读取直到 `hasMore=false`。按不同时间戳数量核对 `total`，另报实际记录行数、首末采样时间及缺口。
- `delete_history {device_id,start,end,dry_run?}` 只清理指定设备和包含两端的时间范围。默认 dry_run=true 返回可删除行数 affected_rows 和锁定实验保护行数 protected_rows。用户授权的范围明确后才传 false 执行。执行时按最新数据重新计算，保留锁定时段、点位配置和实时缓存。可通过已删除设备的 ID 清理遗留历史。
- `start_recording` 和 `start_trigger_recording` 会临时改变设备采样周期，不是只读查询；用户需要录制时使用。addresses 是 `{area,address,slave_id?}` 数组；可选顶层 slave_id 设默认录制源，每项 slave_id 可覆盖。未筛选时保留全部来源；指定地址省略来源只在当前配置唯一时接受，歧义需显式选择。触发记录还需要 trigger_area，可选 trigger_slave_id 独立选择触发源，否则继承 slave_id 或唯一配置；条件比较原始16位单字。回放保留 slaveId/batchId/sourceVerified，缺来源不猜测，sourceVerified 不表示完整/有效多字或 PASS/FAIL。用返回的 recording_id 调用 get_recording / stop_recording，报告实际状态和采样时间，不承诺绝对采样频率。

无 MCP 时，REST 只读入口如下（查询参数需 URL 编码）：

| GET 路径 | 参数或结果 |
|---|---|
| `/api/monitor_objects` | 设备列表 |
| `/api/monitor_objects/:id/groups` | 分组列表 |
| `/api/groups/:gid/registers` | 点位定义 |
| `/api/monitor_objects/:id/latest` | 该设备所有数据区的原始快照 |
| `/api/monitor_objects/:id/diagnostics` | 通信诊断 |
| `/api/monitor_objects/:id/slave` | 从站监听状态、错误、请求数和连接数；只用于从站 |
| `/api/monitor_objects/:id/frames` | limit，最近 TX/RX 报文 |
| `/api/data/query` | object_id、area、address、start、end、可选 limit |
| `/api/data/object/page` | object_id、start、end、page（从 0 起）、page_size。可传逗号分隔的 register_ids 获取 pointVersions，原始 points 仍包含设备全量地址 |
| `/api/export/csv`、`/api/export/xlsx` | object_id、start、end，可选 register_ids、tz、value_mode。HTTP 413 时缩小范围或改用分页 |
| `/api/data/object/series` | object_id、start、end、register_ids（逗号分隔）、max_points（5–25000，每点位显示预算）；解码后峰谷保留采样，实际毫秒时间戳；series、sourceSamples、displayedSamples、downsampled、complete |

PowerShell 首次只读检查：

```powershell
$probeBase = 'http://localhost:9090'
Invoke-RestMethod "$probeBase/health"
Invoke-RestMethod "$probeBase/api/monitor_objects"
```

## 5. Web UI 操作

「设备总览」使用 GET `/api/overview` 批量读取分组、点位和告警规则，结合当前设备与实时样本判断。卡片可选多个关键点位，选择保存在当前浏览器。告警按设备全部规则判断，过期、异常、缺字或混批点位归入待定。主站可在「后台设置 → 通信时序与轮询」调整计划并核对实测。

配置备份入口为「设置 → 数据管理」。GET `/api/config/backup` 导出 JSON v1，包含设备时序、分组计划、点位显示设置、枚举、告警和已保存的可视化看板。用户要求恢复时先 POST `/api/config/backup/preview` 校验备份、数量及同名设备，核对目标后 POST `/api/config/backup/restore` 事务新增配置。两次请求均使用备份 JSON 请求体及 `x-probestation-config: 1` 请求头。恢复后新增设备暂停，同名设备也会另建。迁移历史、固件、API 密钥和聊天需另行备份实际数据目录。

历史曲线缩放或平移后自动加载对应区间的细节，顶部注明当前视窗原始采样数及显示点数；峰谷读数使用实际采样时间，降采样不表示仅查询区间开头。桌面大分组使用可见行渲染，查找靠后的点位需滚动表格或使用点位搜索；不能用当前 DOM 行数推断实际点位总数。

本机访问时，历史导出窗口可直接分批保存到本机目录。选择原始值、物理值或两者。要保留批次状态和自动使用资格，取消勾选「精简表格」。本机导出使用同一数据库快照核对原始记录数和时间点数，任务完成后可打开所在文件夹。

在左侧选设备，再按任务选择标签：

- **实时数据**：观测模式查看点位，配置模式修改组及点位；可搜索名称/地址、只看异常或过期。更新时间与数据状态在组标题上方，时间按组内最早样本汇总，旧值不等于当前值。
- **实时曲线**：最多选择 8 个数值点位，时间窗 30 秒至 10 分钟；冻结只固定显示，后台仍收集；清空清除当前曲线缓存。该曲线是页面内存缓存，刷新或离开设备不能保证保留，不代替历史库或录制。
- **数据管理** 支持检查采样空档、实验曲线对比、多设备导出、分设备保留与清理，以及本机备份和恢复。操作前按 ID 核对设备。网页时段默认北京时间，包含开始、不含结束。完整导出优先选原始字长表。锁定实验会保护整段设备数据，MCP 清理返回的 `protected_rows` 为跳过行数。不要为完成清理自行解锁。见[数据管理与实验记录](../数据管理与实验记录.md)。
- **历史数据 → 曲线**：选择寄存器，使用快捷时间或精确起止时间查询。横向拖动缩放时间，纵向拖动缩放 Y 轴，斜向框选同时缩放两轴；也可用按钮缩放/移动。Y 轴自适应只恢复 Y 轴，双击图表或重置缩放恢复两轴。
- 时间放大后点击 **查询放大区间**，重新获取该区间更细的数据。单纯缩放画面不会增加数据点。
- 点击图例隐藏/显示曲线；悬停显示最近真实样本及其实际时间。相对量程将各曲线映射至 0–100% 方便比较趋势，恒定值显示在 50%；读数仍为原始数值。
- 曲线支持选择原始值或物理值，先核对当前显示模式和工程单位。历史曲线每桶每地址保留末值，Min/Max 仅针对显示点，可能漏掉瞬时峰值；验证峰值时缩短区间并查询原始历史或录制。
- **历史数据 → 表格 / 导出**：核对时间范围和已选寄存器，导出 CSV/XLSX。**通信诊断**页主站查看 TX/RX，可暂停画面；从站查看监听服务状态，当前不提供从站报文缓冲。设备角色在编辑设备中切换，从站服务状态显示在设备概况与标签页之间。
- 左侧“调整顺序”支持拖动/箭头排序，侧栏边缘可拖动宽度、双击恢复。排序和宽度属于浏览器本地偏好，不会同步到另一台电脑。
- AI 聊天上下文不按固定字符数或消息条数限制。目录模型接近自身窗口容量时自动压缩较早对话；自定义接口可在设置中填写窗口 tokens，留空时由 API 判定容量，使用 `/compact` 手动压缩。最新完整一轮和界面历史保留；自动压缩按 token 估算而非精确分词。工具次数/轮数、请求超时、附件数量/大小和 AI 查询点数/区间不设固定限额。

### 通过 MCP 咨询软件配置的 AI

`ask_ai {question,context?,device_id?,provider?,model?,effort?}` 向软件“设置 → AI 助手”中已保存的 API 提问。省略模型选项使用当前配置，effort 默认 default；自定义接口需在设置中启用推理参数协议后才能指定等级。提供商必须已配置，密钥留在服务端，工具不返回密钥。

可附带文本参考 context，或指定 device_id 自动附带设备配置和全部点位的缓存快照；这些内容会发送给选定提供商并消耗 API 额度。只附带本次任务需要的信息。单次咨询没有工具执行，不修改设备、不自动执行回答中的建议、不加入界面聊天历史；调用方负责后续上下文。返回 answer、provider、model、effort、elapsedMs，模型分析不能当成真实设备读回或已完成操作。优先用软件工具取事实，再在需要解释或第二意见时调用 ask_ai，避免递归调用。

需要运行 REST/AI 服务。只启用 MCP 时该工具返回服务未启动；API 未配置、提供商异常或超时也返回明确错误。

## 6. 排查与完成标准

| 现象 | 优先核对 |
|---|---|
| Web 无法打开 / 端口占用 | 现有实例、启动输出、9090；不要重复启动占用同一数据库的实例 |
| 页面能打开但数据不更新 | 设备启用、组暂停、更新时间、IP/串口/从站号和诊断报文；WS 失败时 UI 可能使用 REST 兜底 |
| 有值但明显不对 | area、地址基准、类型/字序、多字范围、factor/offset |
| 历史为空 | 时间及服务器时区、是否曾采集、保留策略、实际数据目录；入库有批量刷新延迟 |
| 曲线不可见 | 数值类型、点位选择、图例隐藏、缩放范围；先恢复自适应或重置 |
| MCP 工具参数被拒绝 | 重新读取服务的 schema；不要沿用旧 README 参数 |

完成任务时说明目标设备、执行操作、实际观察到的值/时间/质量，以及仍未验证的部分。区分“接口调用成功”“已配置”“实际采样已更新”“真实设备读回已确认”，不把这些状态混为一谈。

需要追查实现时，在仓库查看 `apps/cli/src/main.ts`（启动）、`packages/mcp/src/index.ts`（工具 schema）、`packages/api/src/index.ts`（REST）、`packages/core/src/paths.ts`（目录/时区）、`apps/web/src/App.tsx`（UI）。仓库路径相对项目根目录；随软件更新以运行中 schema 和对应源码为准。

AI 助手不设工具次数/轮数、请求超时、输入/响应长度、附件数量/大小、查询区间/点数或并发咨询数量限额。可手动停止；配置修改仍需确认。已知模型窗口接近容量时仍自动压缩较早上下文，实际容量和 API 配额由服务商决定。

### 录制结束后的间隔核对

新版本get/list_recordings返回intervalRestore/warnings，stop/delete_recording返回interval_restore/warnings；ok或done只表示会话结束，不保证周期已恢复。restored表示事务已恢复；shared仍有其他会话；preserved保留当前值；uncertain须人工核实。遇到用户同值写入、ABA、设备编辑变化或外部SQLite提交，不得强制写回旧间隔。其他连接写日志也会保守取消自动恢复，可能留下短周期，须核对当前pollIntervalMs。开始已有ID但附通知/日志警告时勿重复开始。无自动重试、跨进程调度或崩溃恢复；旧REST仍无条件，不能当成有保护接口。详见[录制间隔保护](../develop/39-录制间隔归还与并发修改保护.md)。

### 发现和处理录制间隔核对记录

优先只读`get_recording_interval_status {device_id}`检查本次checkedAt/current、活动录制及notices；Web设备概要也有“录制间隔核对”。删除样本不清核对记录，但仅保留当前进程当前配置最近100条，dropped是全局移出计数，重开/重启不保留。available=false或读取失败不能当作没有问题，current=null不能选同编号替代设备。先人工确认当前间隔符合预期；需要变更时使用现有设备编辑原快照条件，不盲目写回notices的originalIntervalMs，不用旧REST绕过。没有强制恢复或自动已解决能力，详见[提示与限制](../develop/40-录制间隔核对提示与只读检查.md)。

### 录制容量与部分结果

录制默认单段20万、服务实例保留总量50万个原始样本；开始返回sample_storage，容量已满时先list_recordings核对并经用户意图删除完成录制，不能为了重试静默删数据。读取结果必须检查completionReason/quotaTruncated/discardedSamples；done只表示停止，不能声称完成时长或完整触发窗口。discardedSamples仅为最后事件已知未保留数，不含未来未录数据；最后事件可能截断多字，不能补零或跨批。configuration-changed表示旧配置会话已终结，新设备不可继承其样本。未新增硬件写或提高限额参数，见[容量保护说明](../develop/41-录制样本容量与提前结束说明.md)。

### 分页读取录制结果

先list_recordings确认状态；已结束大段结果优先get_recording_page，默认200/最多1000条。首读offset=0，后续保留同一recording_id和原snapshot_id，使用nextOffset，不猜起点。活动录制拒绝时查看进度，不为了分页擅自停止；删除/淘汰404时报告不可用，不重录/换ID补齐。hasMore=false不证明此前页或请求时长完整，仍检查完成原因、容量截断、来源与多字批次。configurationScopeCurrent为false时不得用当前同编号点表解释，为true也不证明点表未变。旧get_recording仍全量，不能假称自动分页。snapshotId仅用于分页，采样批次仍取各样本batchId，不得跨时间/批次拼值。见[分页读取说明](../develop/42-录制结果稳定分页读取.md)。

### 录制来源条件提前结束

source-changed/source-unverified表示旧录制已停止追加或触发，保留的仅为之前样本；不能声称请求时长/窗口完整。旧间隔不会自动写回，先核对当前连接来源与周期，再使用现有设备编辑原条件保存。不要自动重录、改选从站、恢复原周期或把新来源拼接进旧记录。连接配置匹配不是物理认证，外部ABA与新会话迟到旧帧仍有边界，见[来源条件说明](../develop/43-录制连接来源条件保护.md)。

### 告警编辑的点位及来源条件

新增前用get_alarm_edit_context(register_id)读取条件，更新/删除前用rule_id读取原规则与条件；不能同时指定两个ID。新增传原expected_context，编辑/删除同时传expected_rule与expected_context，检查成功响应protection=rule-and-context及后续warnings文本。条件冲突时保留原草稿，不自动重读条件来强行覆盖；需要新的明确编辑意图并核对dtype/地址/有效从站与连接。旧调用兼容警告表示没有验证之前快照，不能声称已有来源保护；警告不代表操作未执行，不自动重放。新增没有幂等键，响应不明先只读核对。此为配置值条件，不是持久修订或物理认证，见[详细契约](../develop/46-告警点位与来源上下文保护.md)。

### 区分实时读数与历史落盘

排查历史缺数据时，可在数据管理页或已授权的REST连接只读读取/api/storage/persistence-status，按object_id过滤待写计数。stateScope=service是共享写入状态；selected待写0不能覆盖全服务失败，ready/上次提交时间也不是某点已落库证明。未核实/unsupported时不要断言保存正常。待写计数仅为已进入内存缓冲的原始行，不含拒写后的样本，也不是丢失总数。本接口不提供重试或恢复操作；不得据此自动flush、清空、重开、重启或更改保留策略，先报告后端日志需排查的事实。见[落盘状态边界](../develop/47-采样落盘状态与设备缓冲计数.md)。

### 只读核对设备保留配置

设备stats.retention.retention_seconds仍为全局默认；不能据此断言所选设备继承。新policy需匹配version=1和所选objectId，source=global/device且seconds有效，才表示该设备当前配置；0永久，NULL覆盖继承全局。旧响应、非法值和不匹配范围均未核实，不自动改策略或清理。配置时长不保证历史完整，也不能恢复已清理行；此轮未改助手/MCP保留工具，读取设备配置时仍需核对覆盖字段，见[详细范围](../develop/48-设备保留策略准确显示.md)。
