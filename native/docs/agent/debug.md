# 本机调试

`get_debug_snapshot` 仅在本机 MCP 连接可用。下面的 `tools/call` 参数读取近期事件和当前页面。

```json
{"name":"get_debug_snapshot","arguments":{"limit":20}}
```

先确认构建版本、当前设备和页面，再检查是否有模态窗口、工程菜单、未完成的写盘或错误状态。发生崩溃时，记录最近一次崩溃摘要以及此前的界面事件。事件时间接近只表示先后关系，定位根因还需要复现或对照本机日志。

- 用户反映启动后没有新数值时，对照 `get_device_health`、`get_device_snapshot` 的每个点位时间以及 `get_logs` 返回的通信记录。
- 用户反映 HMI 画面异常时，先查 `list_hmi_pages`，再对照 `capture_hmi` 的 `image_source` 和页面绑定。独立预览不包含当前桌面的所有运行状态。
- 调试摘要不包含任意文件、原始日志全文或内存转储。不要把正在运行的构建等同于源码目录里的最新编译结果。
