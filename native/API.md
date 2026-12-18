# ProbeStation Qt 原生 API

在窗口的 **REST · MCP** 入口启用服务。REST、WebSocket 与 MCP 直接按地址连接，客户端不需要发送 `Authorization`，可以删除旧的认证请求头。首次使用默认关闭，开启后默认仅本机只读。服务启用状态、端口、局域网和写权限会在下次启动时恢复。

开启局域网访问后，所有能连接端口的客户端都能读取工程和采样数据。如果同时允许修改，这些客户端还可以直接写设备、修改配置和删除数据。服务使用明文 HTTP，仅在可信网络中开启局域网访问。带 `Origin` 或 `Sec-Fetch-Site: cross-site` 的请求会被拒绝。

## 只读示例

以下 PowerShell 示例不会启动采集或发出设备指令。

```powershell
$api = 'http://127.0.0.1:9090/api'
Invoke-RestMethod -Uri "$api/routes" | ForEach-Object { $_ } | Format-Table method,path,action
$devices = Invoke-RestMethod -Uri "$api/devices"
$devices | Format-Table id,name,endpoint,status,active
if ($devices.Count -gt 0) {
    $id = $devices[0].id
    Invoke-RestMethod -Uri "$api/devices/$id/latest"
    $end = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
    $start = $end - 3600000
    $offset = 0
    do {
        $page = Invoke-RestMethod -Uri "$api/history?device_id=$id&start=$start&end=$end&offset=$offset"
        $page.rows | Select-Object timestampMs,alias,raw,physical,alarm
        $offset = $page.nextOffset
    } while ($page.hasMore)
}
```

### 请求和响应

以下路径均相对 `/api`。GET 使用查询参数，其他请求使用 JSON 对象，包括需要版本或确认值的 DELETE。路径里的 `:device_id` 等占位符用查询得到的实际标识代替，正文或查询参数不可重复指定。成功返回 JSON 对象或数组。400 表示参数、版本或当前状态不满足要求，响应中的 `error` 包含原因。403 表示来源受限或权限不足，404 表示无此路由，405 表示方法错误。

- `GET /routes` 列出当前来源和权限允许的路由。若路由的 action 出现在 `GET /tools` 中，可以在对应工具的 `inputSchema` 查找参数。工具也可通过 `POST /tools/:tool` 传完整参数调用。以 `rest.` 开头的 action 仅用于说明路由，无法通过工具或 MCP 直接调用。
- 修改配置、控制设备、写文件、删除、付费请求均须在桌面开启写权限。只有桌面设置可以改变修改权限和局域网开关。HTTP 返回成功仅表示请求已完成或任务已受理，异步任务仍需检查状态。
- MCP 使用 `http://127.0.0.1:9091/mcp`，通过 JSON-RPC 2.0 调用 `initialize`、`notifications/initialized`、`tools/list`、`tools/call` 和下述资源方法。无需会话 ID。检查 JSON-RPC 的 `error`、工具结果的 `isError` 以及 `content` 中的文本或图片。
- WebSocket 使用 `ws://127.0.0.1:9090/ws`，可直接发起握手。每条 `samples` 包含 `device_id` 和 `data` 数组。慢客户端可能丢帧，完整记录请查历史。
- `GET /services` 查看两端口、读写模式、局域网和 WebSocket 连接数。仅本机可调用 `POST /services/restart` 或 `POST /services/stop`，必须传 `confirm:true`。重启可传 `rest_port`、`mcp_port`，新端口监听成功后保存，绑定失败时尝试恢复原端口。显式停止会关闭自动恢复，需要从桌面重新开启。启动软件时遇到端口冲突会每 5 秒重试，手动关闭服务可停止重试。

### Agent 使用文档

MCP 在 `initialize` 的 `instructions` 中给出使用提示。完整指南随程序内置，客户端按需读取。Agent 可以先调用只读工具 `get_documentation`，无需访问服务器的文件系统。此工具仅通过 MCP 提供，不会启动采集或触发设备操作。

```json
{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"get_documentation","arguments":{}}}
```

返回的 `content[0].text` 是 Markdown 正文。再次调用时可以按下面的表格传入 `arguments`，也可把完整文档 URI 作为 `topic`。

| 参数 | 适用场景 |
|---|---|
| `{}` | 浏览当前权限、任务导航和示例 |
| `{"topic":"standards"}` | 操作前核对授权、设备与点位，处理版本冲突和回执不确定的情况，按证据报告结果 |
| `{"topic":"tips"}` | 查常用工具组合、重名点位、单位换算、跨天导出和界面检查技巧 |
| `{"topic":"readings"}`、`{"topic":"history"}` | 读取实时值、历史、实验和录制，分页或导出 |
| `{"topic":"hmi"}`、`{"topic":"qml"}`、`{"topic":"widgets"}` | 设计 HMI，查整页的 `probe` 和小组件的 `tileData` 字段 |
| `{"topic":"tools"}`、`{"topic":"preview_hmi"}` | 列出可用工具，或按工具名查用途、权限和实际 `inputSchema` |
| `{"topic":"configuration"}`、`{"topic":"actions"}` | 修改工程、告警、写值和数据管理，需修改权限 |
| `{"topic":"debug"}` | 本机回环连接可查的调试方法 |

支持 MCP 资源的客户端可以用 `resources/list` 枚举主题，用 `resources/read` 读取 `probestation://docs/index` 或具体主题。通过 `resources/templates/list` 可发现工具参考模板 `probestation://docs/tools/{name}`。例如单独读取操作规范的请求如下。

```json
{"jsonrpc":"2.0","id":2,"method":"resources/read","params":{"uri":"probestation://docs/standards"}}
```

正文位于 `contents[0].text`。两种入口都按连接来源和当前权限过滤。服务升级或权限变化后，请让客户端重新连接并刷新工具列表。Agent 是否自动阅读完整指南取决于客户端，也可以直接要求它「先读 standards 和 tips，再根据任务读取对应主题」。

### 本机 MCP 调试

启用服务后，向本机的 `/mcp` 发起只读请求。

```json
{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"get_debug_snapshot","arguments":{"limit":30}}}
```

工具返回当前构建标识、设备编号、页面、弹窗与工程菜单状态、底栏各项文字及坐标宽度、存储队列、近期事件和可用的上次崩溃摘要。底栏通信状态按钮对应 `footer.connection`，不再单列 `footer.modbus`。事件按新到旧排列，默认 30 条，最多返回 100 条。软件重启并恢复服务后可直接重新连接。仅回环地址可发现和调用该工具，局域网客户端、REST 工具入口和内置助手均不提供。接口不接受文件路径，不返回原始 Qt 消息或内存转储。查看设备通信报文仍使用 `get_logs` 和 `device_id`。

### 用 MCP 设计 HMI

先在桌面打开目标工程，在左下角 **设置 → API 和 MCP 服务** 启用服务。MCP 地址默认为 `http://127.0.0.1:9091/mcp`。列出、读取、检查与截图可以在只读模式下使用。新增和更新界面需要开启修改权限。设计操作不会启动采集、写入点位或启动计时器。

可以直接给已连接的 Agent 这样的任务。

> 在“压缩机”工程里先查点位，做一个叫“运行概览”的组件界面，显示转速仪表、母线电压、运行状态和频率趋势。预览 1080 和 800 两种宽度，检查后保存。再用同一组点位做一页深色 QML 大屏。必要时提示我在桌面审阅源码，确认后截图。保留其他页面，不操作设备。

所有工具都需要 `device_id`。用 `list_devices` 找出目标工程，再用 `list_registers` 获取点位的 `key`、`register_id`、名称、站号、地址和单位。可以编辑已打开的后台工程，前台工程保持不变。文件工程保存到自身的 `HMI/` 和 `layout.json`。临时工程返回 `storage: "local"`，可在桌面另存为工程。

| 工具 | 用法 |
|---|---|
| `list_hmi_pages` | 获取 `pages`、当前界面、是否正在编辑及版本 `expected`。未启用 HMI 时也能查看默认组件页和内置模板 |
| `get_hmi_page` | 传 `page_id` 读取完整的 `tiles` 或 `source` 和版本 |
| `list_hmi_widgets` | 查询内置类型、工程和软件提供的 QML 小组件、信任状态与组件字段 |
| `preview_hmi` | 传草稿或已保存的 `page_id`。校验绑定、量程和 QML 语法。默认渲染已信任的内容，`render: false` 只检查，不写工程 |
| `create_hmi_page` | 传 `name`、`type` 及 `tiles` 或 `source`。可带 `expected` 防止使用过期设计。采用返回的 `page.page_id` |
| `update_hmi_page` | 传 `page_id` 和最新 `expected`，可改名或整体替换该页的 `tiles` 或 `source`。字段省略时保留原内容。冲突后重新读取并合并，避免覆盖桌面编辑 |
| `capture_hmi` | 传已保存的 `page_id`，优先截取当前可见的 HMI 画面。其他页面或指定尺寸时使用独立视口重新渲染，不切换工作区 |

**组件界面**　将下面的参数中的编号和点位替换成目标工程的数据。先调用 `preview_hmi`，检查后把相同的设计参数传给 `create_hmi_page`。组件顺序由数组决定，宽度 `span` 取 1 到 4。也可用 `register_id` 代替 `key`。

```json
{
  "device_id": 1,
  "name": "电机监控",
  "type": "components",
  "tiles": [
    {"kind":"gauge","key":"转速点位的key","title":"电机转速","minimum":0,"maximum":3000,"span":2,"color":"green"},
    {"kind":"qml","key":"频率点位的key","widget":"数字读数.qml"},
    {"kind":"trend","key":"转速点位的key","span":3},
    {"kind":"timer","seconds":60,"title":"一分钟提醒"}
  ]
}
```

**整页 QML**　把下面的点位替换为 `list_registers` 返回的 `key`，不要带 `register_id` 的设备前缀。更多用法见 [probe 接口](examples/README.md)。

```json
{
  "device_id": 1,
  "type": "qml",
  "name": "转速大屏",
  "source": "import QtQuick\nRectangle { color: '#102635'; readonly property var speed: probe.byKey['转速点位的key'] || ({}); Text { anchors.centerIn: parent; color: '#75e3cd'; font.pixelSize: 48; text: probe.running && probe.online && speed.valid && !speed.paused ? speed.display + ' ' + speed.unit : '—' } }"
}
```

语法检查不执行代码。它会检查直接使用字面量的 `probe.byKey`、`byName`、`byAddress`。动态查找、模块依赖、属性和运行时行为仍需在渲染时核对。返回 `requires_trust: true` 时，先保存页面，在桌面 **HMI → 切换界面** 选择它，展开详细信息审阅源码，再决定是否信任。源码更改后需重新确认。MCP 不提供授权工具。

**检查画面**　MCP 响应的 `content` 包含文本报告，成功渲染时另有 `type: "image"` 的 PNG。REST 工具调用使用 `png_base64` 字段。独立渲染默认 1080 × 640，可指定 `width`（240–4096）、`height`（160–4096）及组件页的 `scroll_y`。报告中的 `image_source` 为 `visible` 时是当前实际画面，为 `preview` 时是基于最新采样的独立渲染，后者不重放趋势历史和运行中的倒计时。按 `content_height` 改变偏移量可检查长页面。内置 AI 助手的工具结果目前只支持文本，可检查和保存设计，图片预览与截图请使用支持图片的 MCP 客户端。

## 设备、采集和点位

### 通过 MCP 修改点位

在工程栏底部的 **设置 → API 和 MCP 服务** 开启修改权限，并停止目标工程的采集或监听。分组和点位修改会自动写回目标工程的 `points.json`。设备通信配置保存在 `.psproj`，工程视图保存在 `layout.json`。修改点位定义不会向设备发送寄存器写入指令。

1. 用 `list_devices` 确认设备，再用 `list_registers(device_id)` 读取 `group_id` 和 `register_id`。
2. 新增用 `create_register(group_id, start_address, ...)`，点位所需的寄存器必须在分组范围内。
3. 编辑或删除前，用 `get_register_edit_snapshot(register_id)` 获取最新的 `expected`。将它传给 `update_register(register_id, expected, ...)` 或 `delete_register(register_id, expected)`。
4. 可编辑 `alias`、`data_type`、`unit`、`factor`、`offset`、`decimals` 和 `enum`。更改类型、单位、系数或偏移会生成新的点位标识，请重新列出点位并核对绑定。批量修订已有点位可用 `import_points`。

### REST 接口

| 路径 | 方法和输入 |
|---|---|
| `/devices` | GET 列表。POST 传 name 和连接信息，默认停止，带一个空的禁用分组 |
| `/devices/:device_id` | GET 配置快照。PATCH 传 expected 和修改字段，archived=false 可恢复。DELETE 传 expected 归档并保留历史 |
| `/devices/:device_id/clone-preview`、`/clone` | POST 预览或复制，可传 name，执行复制传 expected |
| `/devices/:device_id/active` | PUT 传 active 布尔值，主站启停采集，从站启停服务 |
| `/devices/:device_id/health`、`/schedule`、`/slave` | GET 设备状态、主站计划与计时统计、从站请求与连接数 |
| `/devices/:device_id/dashboard` | GET 设备状态、最近采样、告警数与无效点位数 |
| `/devices/:device_id/groups` | GET 含 group_id、paused 等。POST 传 name、start_address、quantity，可传 function_code、slave_id、enabled、interval、priority、frameLimit、chunkGap |
| `/groups/:group_id` | GET 快照。PATCH 传 expected_revision 和修改字段。DELETE 传 expected |
| `/groups/:group_id/preview`、`/paused` | POST 提交分组修改草案获取原配置及 proposed。PUT 传 paused 对运行中的主站分组暂停或恢复，持久化用 enabled |
| `/groups/:group_id/registers` | GET 列表。POST 传 start_address 等新增。PUT 传 expected、points 替换全组点位，采用设备快照中的原生格式，生成新点位 ID，可先 dry_run=true 预览 |
| `/devices/:device_id/registers` | GET 所有点位，PATCH 传 expected、points 批量修订，数组元素含 register_id 或 address、slave_id 和修改字段 |
| `/registers/:register_id` | GET 快照。PATCH 带 expected 和 alias、data_type、unit、factor、offset、decimals、enum 等。DELETE 传 expected |
| `/alarms`、`/alarms/:rule_id` | GET 规则列表或详情。PATCH、DELETE 指定规则并提交 expected_context |
| `/registers/:register_id/alarms` | GET 当前规则与版本。POST 传 expected_context、operator、threshold，可加 message，按解码后的原始值判断 |

对正在运行的 RTU、TCP 主站，`get_device_health` 和 `GET /devices/:device_id/health` 分开返回端口状态 `transport_status`、是否已打开或连接 `transport_ready`、协议状态 `modbus_status`、出错组数 `failed_groups` 和启用组数 `enabled_groups`。端口已打开时仍可能有 Modbus 超时，`status` 包含具体失败组及原因。

连接字段包括 `transport`（tcp、rtu、demo）、`mode`（master、slave）、`ip`、`port`、`serial_path`、`baud_rate`、`parity`、`stop`、`bits`、`slave_id`、`timeout`。主站配置 `poll_interval_ms`、`pollMode`（cycle、step）、`frameGap`、`readRetries`、`retryDelay`、`connectRetry`、`autoResetFailThreshold`、`autoResetCooldown` 和 `readbackAfterWrite`。时长按毫秒，分组 interval=0 继承设备周期，priority 从 1 到 3 依次降低。主站分组的 `frameLimit` 表示每帧读取上限，0 为自动。FC01/02 可设置 1 到 2000 位，FC03/04 可设置 1 到 125 个寄存器。分组的 `quantity` 仍填写整个连续地址区间的长度。修改配置前停止目标设备。版本冲突需重新读取并核对变更。分组变动和点位类型、换算信息变动后需重新查询标识。

`POST /api/groups/:group_id/preview` 与 MCP 的 `preview_group_update` 接受 `expected_revision` 和拟修改字段。主站预览返回 `frameCount` 和按地址顺序排列的 `frameSizes`，拆包时会避开多字点位内部。核对后用 PATCH 或 `update_group` 提交同一组参数。省略 `frameLimit` 时保留原设置，传 0 恢复自动。

主站分组的 `chunkGap` 以毫秒为单位。新建分组时默认为 -1（跟随工程），更新时省略该字段会保留原值。跟随工程时，整轮扫描取工程最小帧间隔，逐组步进取工程最小帧间隔与采集周期的较大值。设为 0 到 5000 可覆盖同一分组内连续读取的等待时间。0 表示不额外等待，RTU 仍保留总线静默时间。分组预览的 `effectiveChunkGapMs` 返回生效的最小间隔，单帧或模拟设备返回 null。组间轮询、失败重试和写入不受该字段影响。

### 读写与诊断

- `GET /devices/:device_id/latest` 取最近缓存。用 `GET /devices/:device_id/reading` 传 address，可传 area、slave_id、register_id 唯一定位。检查 active、时间、quality 和告警，停止后缓存可能过期。
- `POST /devices/:device_id/write` 使用相同定位参数，必须传 value。默认工程值，原始值传 raw=true，十六进制建议用带 0x 的字符串。method 支持 auto、single、multiple。仅可对运行中的目标设备操作，从站写入更新本机内存。结果未知时勿自动重发，设备应答后另行核对实际读回。
- `GET /stats`、`GET /serial-ports` 查询运行概况和串口。`GET /diagnostics`、`GET /issues` 查通信记录、异常或告警，前缀加 `/devices/:device_id` 可缩至单台。DELETE 诊断需带 confirm=true 清空内存记录。
- `GET /diagnostics/paused` 查看诊断开关，PUT 同一路径传 paused 布尔值可暂停或恢复所有设备的诊断日志记录。不会停止采集。
- `GET /recordings`、`POST /recordings` 查看及启动定时录制，传 device_id、interval_ms、duration_ms。触发录制用 `POST /recordings/trigger`，具体条件见 start_trigger_recording 参数。GET 单项 `/recordings/:recording_id`，后缀 `/page` 分页读取结束的记录，`POST /recordings/:recording_id/stop` 停止。录制在本次运行内按间隔抓取缓存。设备录制状态见 `GET /devices/:device_id/recording`。

## 历史、实验与备份

时段以 device_id、start、end 指定，起点包含，终点不含。使用 Unix 毫秒或带时区 ISO 时间。无时区时按运行 ProbeStation 的电脑的系统时区解析。明确带有时区偏移或 Z 的时间按该时刻解析。历史导出的 CSV 和 Excel 中，`local_time` 为采样时的系统本地时间，末列 `timestamp_ms` 为 UTC 毫秒。跨页读取请选定已结束且不会被清理的时段。

| 路径 | 用途 |
|---|---|
| `GET /history` | 按采样行分页，可用 register_id、address、slave_id、area 过滤。limit 取 1 至 10000，默认 200，offset 从 0 开始 |
| `GET /history/series`、`GET /history/curve` | 时段内的点位清单和曲线。曲线传 register_id，可选 raw=true。points 以毫秒和值组成，绘图用降采样，完整数据请导出 |
| `GET /history/alarms` | 时段内告警采样，支持 limit 和 offset |
| `GET /history/export` | 时段全量导出，format 为 csv 或 xlsx，结果见 base64 |
| `POST /history/cleanup` | 默认预览，核对 affected_rows 和 protected_rows，再传相同时段、dry_run=false 和预览返回的 expected。锁定实验内记录保留 |
| `GET /database`、`/database/coverage`、`/database/storage` | 全库或指定设备概况、时段覆盖统计、待保存及写入失败状态 |
| `GET /database/retention`、`PUT /database/retention` | 读取或设置 retention_seconds，必须为整天的秒数，0 永久。省略 device_id 表示默认值 |
| `POST /database/checkpoint` | 请求持久化检查点 |
| `GET /database/backups`、`POST /database/backups` | 备份清单与进度、启动备份。包含配置和历史。PUT 到子路径 `/schedule` 传 enabled 设置每日备份 |
| `POST /database/backups/:backup_id/restore` | 仅本机，传 confirm=true，创建独立恢复副本，可用 --data-dir 指向返回的 directory |
| `GET /experiments`、`POST /experiments` | 列出或创建实验。提交已结束且有数据的时段和 title，可选 notes、locked，默认锁定 |
| `/experiments/:experiment_id` | GET 详情，PATCH 修改 title、notes 或 locked，DELETE 移除已解锁实验。GET 子路径 `/export` 按实验范围导出 |

批量导出用 `POST /exports/estimate` 预估行数，`POST /exports` 提交相同的 devices 编号数组、start、end、format。GET `/exports` 或 `/exports/:job_id` 查看本次运行的任务。文件写入工程 exports 下的任务目录，GET `/exports/:job_id/:device_id` 取已完成文件的 base64。仅本机可 POST `/exports/:job_id/reveal` 打开目录。DELETE `/exports/:job_id` 在当前文件写完后取消，已完成的文件保留。

配置导出用 `GET /config`。将返回的 devices 数组原样提交 `POST /config/preview` 核对，再向 `POST /config/import` 提交数组及 confirm=true 以事务方式添加新设备。点位表用 `GET /devices/:device_id/points/book` 下载 XLSX。向 `POST /devices/:device_id/points/import` 提交 format（xlsx、mbp）、base64，先用 dry_run=true 核对，正式替换时提交 expected。服务不接受客户端指定的文件路径。

## 固件和助手

- GET `/firmware` 列出固件。POST 同一路径传 file 和 base64 上传 BIN。GET `/firmware/:file` 查看长度和 SHA-256，DELETE 需传同一 sha256。
- 升级需停止同通道采集，核对硬件、固件和站号。POST `/upgrade` 传 device_id、expected、slave_id、file、sha256、confirm=true，可指定 chunk 为 1 至 128。GET `/upgrade` 查状态和进度，DELETE 请求中止后续发送。中止无法撤销已经发送的块。结果未知时先核实设备，禁止自动重发。
- `/ai` 下的接口仅限本机。GET `/ai/providers` 查询目录和已有配置，PUT 或 DELETE `/ai/providers/:id` 管理配置。保存时传 provider、name、protocol、url、model、apiKey、effort、stream 等。GET `/ai/models` 可按 provider 查询，POST 同一路径传自定义 API 的 id 主动请求模型清单。GET、PUT `/ai/settings` 查看或切换 id、model、effort。
- POST `/ai/test`、`/ai/ask` 单次调用模型，可指定 id、model、effort，提问传 prompt。GET、DELETE `/ai/session` 读取或清空桌面当前会话。POST 子路径 `/messages` 传 prompt 发起对话，`/compact` 压缩，`/stop` 停止。会话操作提交后通过 GET 查看结果。MCP 的 ask_ai 另使用 question，可选 context、device_id，会把相关数据发送给模型，按提供商计费。
