# 写值、采集与数据管理

## 区分三种操作

- 调整点位的名称、类型或单位，请用 [配置工具](probestation://docs/configuration)。
- 在 HMI 上添加按钮或定时器，请用 [HMI 设计工具](probestation://docs/hmi)。验证布局不需要触发按钮。
- 只有任务明确要求改变设备数值时才调用 `write_register`。先核对目标、原始值或物理值、设备状态与点位用途。

## 写入点位

1. 从 `list_registers` 获取 `register_id`、`area`、`slave_id` 和十进制地址。用 `get_device_health` 确认设备处于运行状态。
2. `write_register` 需要 `device_id`、`address` 和 `value`。一并提供实际的站号、数据区及点位标识。默认值按物理量换算，`raw: true` 表示按原始格式编码。十六进制等类型要核对进制。
3. `method` 默认 `auto`，可选 `single`、`multiple`。多字数据需要多写。确认目标点位可写，避免把反馈值当作命令。
4. 检查错误、回执和后续采样。响应丢失时结果可能未知，先核对状态，尤其避免重复触发脉冲和一次性动作。

## 启停与录制

- `set_device_active` 的 `active` 为布尔值，控制主站采集或从站监听。按需检查其他任务是否仍依赖该通道。
- 用 `get_recording_interval_status` 核对设备采样间隔。定时录制使用 `start_recording`，传 `device_id`、`interval_ms`、`duration_ms`。录制按间隔读取缓存，更短的录制间隔可能重复同一采样。
- `start_trigger_recording` 按原始值触发。传 `device_id` 和 `interval_ms`，指定 `trigger_address`、`trigger_area` 和必要的 `trigger_slave_id`，`operator` 为 `changed` 或数值比较符。数值比较须给 `threshold`。用 `before_ms` 和 `after_ms` 指定前后窗口。
- 保存返回的 `recording_id`，可通过 `stop_recording` 手动结束。见 [录制分页与导出](probestation://docs/history)。

## 保留策略与模型调用

- `set_data_retention` 的 `retention_seconds` 使用整天对应的秒数，零表示永久。省略 `device_id` 会更改全局策略。
- `delete_history` 默认预览。先核对起止时间、`affected_rows` 和 `protected_rows`，确认任务确实要求清理，再用同一范围、返回的 `expected` 和 `dry_run: false` 执行。导出任务无需删除历史。
- `ask_ai` 向已配置的模型发送 `question` 和可选 `context`。提供 `device_id` 会附带当前读数，可能产生费用。请按任务范围选择数据，勿发送令牌或密钥。
