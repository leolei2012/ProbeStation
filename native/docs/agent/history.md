# 历史、实验和录制

## 时间与分页

`query_history` 使用左闭右开区间。开始时间包含在内，结束时间不包含。传 UTC 毫秒或带时区的 ISO 8601 时间。中国时间带上 `+08:00`。没有时区的输入按运行 ProbeStation 的系统时区解析。导出文件里的 `local_time` 随系统时区显示，跨时区核对请用 `timestamp_ms`。跨午夜时请将结束日期设为次日。

以下为 `tools/call` 的 `params`，请替换设备编号和时间。

```json
{"name":"query_history","arguments":{"device_id":1,"start":"2026-12-04T23:37:01+08:00","end":"2026-12-05T03:20:00+08:00","limit":500,"offset":0}}
```

返回 `rows`、`hasMore` 和 `nextOffset`。若 `hasMore` 为真，保持筛选条件和时间不变，将 `offset` 改为返回的 `nextOffset`。每页默认 200 行，最多 10000 行。需要单点历史时传 `register_id`，或一起指定 `address`、`slave_id`、`area`。

同一时刻可能有多条点位记录。整理为宽表时按采样时间和批次核对，保留同名点位的站号和地址，缺测留空。交付时说明时区、实际首末样本、点位覆盖和缺口。

## 全量导出

```json
{"name":"export_history","arguments":{"device_id":1,"start":"2026-12-04T08:00:00+08:00","end":"2026-12-04T17:18:00+08:00","format":"csv"}}
```

`format` 可选 `csv` 或 `xlsx`。结果的 `base64` 是文件内容，需由客户端解码并保存。全量导出针对设备的整个时间段。数据量很大时按连续的半开区间分段，或用分页查询按需整理。

## 实验与录制

- `list_experiments({})` 返回 `experiments`，含设备、时间范围、备注和锁定状态。用该范围查询或导出历史。
- `list_recordings({})` 查询录制任务，`get_recording` 获取任务内容。已结束的任务可用 `get_recording_page`，按 `recording_id`、`offset` 和 `limit` 翻页。每次按返回的 `samples` 数量递增偏移，直至 `hasMore` 为假。
- `get_data_retention` 可查询保留策略。录制任务与工程中的历史、实验分别管理。录制任务仅保存在当前进程中，退出前请取回。
