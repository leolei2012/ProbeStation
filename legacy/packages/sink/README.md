# @probebench/sink

数据导出（CSV / XLSX）。注入 `config` 和 `store`，提供 `ctx.sink`。

## 服务 `ctx.sink`

```ts
interface Sink {
  exportCsv(objectId, start, end, registerIds?, tzOffsetMin?, valueMode?): Promise<string>
  exportXlsx(objectId, start, end, registerIds?, tzOffsetMin?, valueMode?): Promise<Buffer>
  estimateExport(objectId, start, end, registerIds?): Promise<{ rawRows; timestamps; pointCount; deviceName }>
  exportToFile(options): Promise<{ filePath; exportedTimestamps; exportedRawRows; bytesWritten; sheets }>
  exportPointSheet(objectId): Promise<{ buffer: Buffer; filename: string }>
  importPointBook(objectId, buffer, replace?): Promise<{ groups; registers; errors; warnings }>
}
```

`registerIds` 使用设备内的正数点位 ID。省略时导出区间内所有生效的点位版本。`start`、`end` 均含在内，使用带时区的 ISO 字符串。`tzOffsetMin` 只影响时间展示，默认 UTC，中国为 480。

| valueMode | 列内容 |
|---|---|
| `raw`（默认） | 按点位数据类型解码的原始值。hex/bin 逐字显示，多字类型仅合并同一采样时间的完整字组 |
| `physical` | 原始值 × 系数 + 偏移，按物理小数位显示，列名含工程单位。hex/bin 和精度不安全的换算留空 |
| `both` | 每个版本并排显示原始值、物理值 |

导出按采样时间匹配点位版本。版本有效期含起点、不含终点。每个版本独立分列，其他版本的值留空。只有缺少版本接口的旧配置服务才使用当前定义。重叠地址按并集获取，数据库中的真实重复记录仍参与完整性校验。缺字、混批、同时间重复字、来源歧义或质量无效时值留空。早于版本追踪时间的读数仅供查看。

## 点表 xlsx（分组=sheet）

`exportPointSheet` 把一台设备的**点位定义**（不是历史采样）导成一个 xlsx：
- Sheet「设备信息」记录设备连接参数；
- 其余每个 sheet = 一个寄存器分组（分组名即 sheet 名），每行一个寄存器；
- 每分组 sheet 的布局固定（前两行分组头「分组/从站/功能码/起始地址/数量」，第4行数据列头 `别名|数据类型|单位|系数|偏移|枚举|功能码|起始地址|数量`），可供该文件的 `importPointBook` 对称回导（`importPointBook` replace=true 会全量重建该设备分组/寄存器）。

端到端往返验证：`npx tsx scripts/test-pointsheet.ts` → `POINTSHEET ROUNDTRIP OK`。

现整次替换/追加在一个配置事务内执行，已有校验发现任意行错误则回滚，返回groups/registers=0及errors；写入异常同样回滚，无部分通知。没有分组页不能清空设备。成功后一次point-book-import通知，提交后通知/日志失败只返回warnings，请核对而非自动重试。当前Web检查errors但未新增warnings展示。

pointbook.ts现先校验完整计划，原样保留分组从站/显式范围、点位quantity及零倍率。完整dtype字宽不得越出显式范围；范围两项同时空才推导并提示。缺从站/FC保留旧默认1/FC03并提示，缺quantity默认1。只建文件明确的点，稀疏/有范围空组不补占位。字段往返和错误隔离回归及v2未定义的mode/启用字段、枚举分隔符限制见[字段保真](../../docs/develop/09-XLSX点表字段保真.md)。

名称分配保留B1原始组名，告警G列可引用唯一页签；原组名/FC/地址和所有显式条件需一致，不在失效引用后任选归属。现点位L/告警H可选“点位标识”使用全文件唯一、非数据库ID的标签，支持同页同址多定义的各自告警；旧无标识时仍需唯一匹配。空/无法保真表示的名称仍拒绝。37组安全回归覆盖[页签](../../docs/develop/10-XLSX工作表名称与告警定位.md)及[文件内身份/旧格式边界](../../docs/develop/11-XLSX文件内点位标识.md)。

## 历史文件格式

每行对应一个时间戳，同一时刻所有点位放在同一行。每个点位版本有一或两个值列，完整模式另含 `__batch_status` 和 `__automatic_eligible`。校验列区分已验证、未验证、未知。仅已核实版本、来源、批次及质量的采样可供自动消费。需要逐条原始字和批次 ID 时，使用 REST `/api/data/object/page`。

重名点位会追加从站和点位标识。XLSX 的「历史身份说明」（网页）或「点位信息」（本机）记录数据列、点位、从站、地址、类型、版本生效区间、系数、偏移、单位、小数位和枚举。版本时间使用 UTC。旧客户端省略 `valueMode` 时沿用原始值列名。

XLSX 每张表最多 16,384 列，首列为时间。完整模式每个版本使用 3 列，双值使用 4 列，分别最多 5,461 和 4,095 个版本。精简模式分别为 1 和 2 列。超过列数时减少点位或改用 CSV。

## 网页下载与 MCP 导出

`GET /api/export/csv` 和 `GET /api/export/xlsx` 使用 `object_id`、`start`、`end`，可选 `register_ids`（逗号分隔）、`tz`、`value_mode`。MCP `export_history` 对应字段为 `device_id`、`register_ids`（数组）、`tz_offset_min`、`value_mode`，返回 base64 文件。

单次最多读取 **200,000 条原始采样记录**。数据库按设备、从站、数据区、地址和版本时间筛选，多字点位的每个字均计入。超过原始行或列数限制时，网页返回 HTTP 413 JSON，错误码分别为 `HISTORY_EXPORT_LIMIT` 和 `HISTORY_EXPORT_COLUMN_LIMIT`。按时间拆分或减少所选点位后重新导出。

## 本机直接写盘

从本机回环连接访问。任务会冲刷已有采样缓冲，在同一 DuckDB 事务中统计并按时间顺序流式读取，保存前核对原始行数和时间点数。支持超过 20 万原始行的导出，XLSX 每 100 万个数据行新建工作表。每个任务分配独立文件名，目标已存在时拒绝覆盖。

| 方法 | 路径 | 用途 |
|---|---|---|
| GET | `/api/export/local/info` | 检查本机支持情况和默认目录 |
| GET | `/api/export/local/estimate` | 使用网页下载的对象、时间、点位参数预估数据量。最终数量以任务快照为准 |
| POST | `/api/export/local/start` | JSON 提交 objectId、start、end、format，可选 registerIds、valueMode、tzOffsetMin、outputDir、clean。默认 clean=true 省略校验列 |
| GET | `/api/export/local/jobs/:id` | 查看 running、done、cancelled 或 error，以 done 和 filePath 确认成功 |
| POST | `/api/export/local/jobs/:id/cancel` | 请求取消，等待任务完成清理 |
| POST | `/api/export/local/jobs/:id/reveal` | Windows 下打开已完成文件所在目录 |

使用 `node --import tsx scripts/test-local-export.ts` 验证流式输出、版本切换、并发删除、文件冲突、取消和行数核对。
