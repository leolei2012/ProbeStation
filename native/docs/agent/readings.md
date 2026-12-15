# 读取设备和点位

## 确认目标

1. 用 `list_devices({})` 获取已打开的设备。对照名称、`endpoint`、`mode`、`active` 和归档状态，记下数字 `device_id`。遇到同名设备，先核对串口或 IP 和角色。
2. 调用 `list_registers`，在返回的数组中按分组、站号、数据区、地址和名称确定点位。设备没有点位时，读取 `get_device_edit_snapshot` 的 `configuration.groups`。
3. 单点用 `read_register`，全设备用 `get_device_snapshot`。两者读取缓存。若尚无采样，核对通道和分组状态，不要把缺失值当作零。

以下为 `tools/call` 的 `params`。请将示例中的编号、地址和站号替换为实际值。

```json
{"name":"list_registers","arguments":{"device_id":1}}
```

```json
{"name":"read_register","arguments":{"device_id":1,"address":12289,"slave_id":1,"area":"holding-register"}}
```

## 标识与数值

- `key` 用于当前工程的 HMI 绑定。`register_id` 含设备前缀，供工具精确匹配。即便传入 `register_id`，单点读取仍需 `device_id` 和十进制 `address`。
- 数据区 `area` 依次为 FC1 `coil`、FC2 `discrete-input`、FC3 `holding-register`、FC4 `input-register`。例如 0x3001 对应数字 12289。
- `raw` 保留原始显示格式，`rawValue` 用于原始数值比较，`physical` 是换算后的数值，`display` 是格式化结果或枚举。单位和系数可在点位配置中查到。
- 核对每个点位的 `quality`、`timestampMs` 和 `alarm`。不同分组可能在不同时间采样。用 `list_alarm_rules` 核对原始值告警条件。

## 通信诊断

先查 `get_device_health` 和 `get_logs`。主站查看轮询统计，从站查看监听状态和请求计数。从站正在监听且没有主站连接时，请求数可以为零。用 `get_stats` 查看全局采集和待写入数量。查看趋势或跨时段数据请读 [历史指南](probestation://docs/history)。
