# 设计并检查 HMI

## 先读取，再设计

1. 用 `list_devices` 定位工程。向 `list_registers` 传 `device_id`，核对站号、地址、数据区、单位、枚举、量程和点位 `key`。不要猜测点位标识。
2. 用 `list_hmi_pages` 获取 `pages`、`current`、`editing`、`expected`。用 `get_hmi_page` 传入 `device_id` 和 `page_id` 读取完整设计。可以直接参考内置示例的源码。
3. 需要用户拖动、编辑卡片时用 `components`。需要自定义绘图、动画或复杂排版时用整页 `qml`。先预览，核对点位和视觉效果后再决定是否保存。

## 组件界面

查询 `list_hmi_widgets` 了解可用类型、字段与 QML 文件名。需要数据的组件用 `key` 或 `register_id` 其中一个绑定。卡片按数组顺序排布，`span` 取 1 到 4。`raw` 默认为 false，量程与所选数值模式一致。

| 场景 | 组件和要点 |
|---|---|
| 精确读数、运行状态 | `value` 显示数值，`status` 显示状态。状态同时给出文字和颜色 |
| 量程、变化趋势 | `gauge` 和 `level` 设置实际的 `minimum` 和 `maximum`，`trend` 留出足够宽度 |
| 说明或提醒 | `note` 填 `text`，仅提醒的 `timer` 填正整数 `seconds`，这两种都无需绑定点位 |
| 手动操作 | `control` 用于输入，`button` 对应指定的原始值。把控制区与反馈值区分开，注明动作与目标 |
| 单点自定义显示 | `kind: "qml"` 的 `widget` 取自 `qml_widgets` 中已有的文件名。字段见 [tileData 接口](probestation://docs/widgets) |

先放关键状态和告警，再放过程值与趋势。标题标明含义，单位跟随数值，保留无效或离线提示。不要用点位当前值推测仪表满量程。

以下是 `tools/call` 的 `params`。将所有示例编号、点位和量程替换为当前工程实际值。

```json
{"name":"preview_hmi","arguments":{"device_id":1,"type":"components","name":"运行概览","width":1080,"height":640,"tiles":[{"kind":"gauge","key":"转速点位key","title":"转速","minimum":0,"maximum":3000,"span":2},{"kind":"qml","widget":"数字读数.qml","key":"电压点位key"},{"kind":"status","key":"状态点位key","color":"green"},{"kind":"trend","key":"频率点位key","span":4}]}}
```

## 整页 QML

根元素用 Item 或 Rectangle。优先用 `probe.byKey` 和裸 `key`。数据刷新由程序驱动。实时显示前核对在线、采集、分组暂停和点位有效性。见 [整页 QML 代码及字段](probestation://docs/qml)。

```json
{"name":"preview_hmi","arguments":{"device_id":1,"type":"qml","name":"转速大屏","render":false,"source":"import QtQuick\nRectangle { color: '#102635'; readonly property var p: probe.byKey['转速点位key'] || ({}); Text { anchors.centerIn: parent; color: '#75e3cd'; font.pixelSize: 48; text: probe.running && probe.online && p.valid && !p.paused ? p.display + ' ' + p.unit : '—' } }"}}
```

## 预览和截图

- `preview_hmi` 不保存，`render: false` 只检查。组件页检查 `tiles`，整页 QML 检查 `bindings`，两者都检查 `warnings` 和 `requires_trust`。动态点位查询和模块依赖还需运行验证。
- 新 QML 或内容变化后，需要用户在桌面 HMI 的 **切换界面** 中选择已保存的界面，展开详细信息核对源码并确认信任。MCP 无法代替用户授权。未渲染时如实说明只完成了静态检查。
- `capture_hmi` 传已保存的 `page_id` 和 `device_id`。结果 `image_source` 为 `visible` 表示当前画面，为 `preview` 表示独立渲染。PNG 位于 `content` 中的图片块。检查标题、单位、越界和遮挡。
- 指定 `width` 和 `height` 可按不同尺寸独立渲染。长组件页按 `content_height` 改变 `scroll_y`。独立预览使用最新读数，不重放完整趋势和运行中的倒计时。
