# 设备、分组、点位与告警

## 先定位对应的版本

| 修改对象 | 读取工具 | 提交参数 |
|---|---|---|
| 设备配置 | `get_device_edit_snapshot` | `device_id`、`expected` |
| 分组编辑 | `get_group_edit_snapshot` | `group_id`、`expected_revision` |
| 点位编辑 | `get_register_edit_snapshot` | `register_id`、`expected` |
| 告警规则 | `get_alarm_edit_context` | 新增用 `register_id`，编辑或删除用 `rule_id`，均带 `expected_context` |

配置工具需要目标设备停止采集或监听。先核对任务是否允许中断采集。只修改 HMI 布局不要求停采。

## 设备与分组

- `create_device` 创建设备，默认停止，`transport` 可用 `tcp` 或 `rtu`，`mode` 用 `master` 或 `slave`。主站主动采集，从站等待外部主站。用 `list_serial_ports` 查端口。
- `update_device` 仅传需要修改的字段和版本。改变连接目标后重新查询点位。`delete_device` 归档设备并保留历史。
- 用 `list_registers` 找 `group_id`。空分组可在设备快照中查 `configuration.groups`，分组标识由设备编号和从零开始的分组序号组成，例如 `1:0`。变更分组后重新查标识。
- `create_group` 需要名称、起始地址和数量。先用 `preview_group_update` 核对现有分组与拟变更字段，再用 `update_group` 提交。预览不会写入。删除分组用 `delete_group` 和 `expected`。
- 主站分组的 `frameLimit` 是单帧读取上限。0 表示自动，FC01/02 可设 1 到 2000 位，FC03/04 可设 1 到 125 个寄存器。按设备手册调小上限时保留 `quantity` 和点位。用 `preview_group_update` 查看 `frameCount` 和按顺序排列的 `frameSizes`。单个多字点位必须在同一帧中读完。
- 主站分组的 `chunkGap` 控制收到一帧回复后到下一帧请求之间的最短等待。-1 跟随工程，0 到 5000 表示自定义毫秒数。只影响同组连续读取，保留 RTU 静默时间。预览中的 `effectiveChunkGapMs` 是生效的最小值，只有一帧或模拟设备时为 null。

## 点位与枚举

`create_register` 传 `group_id` 和 `start_address`。用 `update_register` 调整已有点位。下面的 `tools/call` 参数示范如何只改枚举。请替换为当前点位和快照版本。

```json
{"name":"update_register","arguments":{"register_id":"设备编号:点位key","expected":"快照版本","enum":{"0":"停止","1":"运行"}}}
```

`alias` 是显示名称，`data_type` 是数据类型，物理值等于原始值乘 `factor` 再加 `offset`。`decimals` 控制显示。枚举按解码后的原始值匹配。修改类型、单位、系数或偏移会生成新 `key`，完成后核对 HMI 绑定及历史查询范围。批量修改已有点位用 `import_points`，传设备版本和 `points` 数组，优先按 `register_id` 唯一匹配。

## 原始值告警

`list_alarm_rules` 可查现有规则。新增用 `create_alarm_rule`，修改用 `update_alarm_rule`，移除用 `delete_alarm_rule`。阈值 `threshold` 按原始数值比较，运算符支持 `>`、`>=`、`<`、`<=`、`==`、`=`、`!=`。若需求是物理量，先核对换算系数和偏移，负系数还要反转不等号。提交后重新列出规则，核对点位、比较符和阈值。
