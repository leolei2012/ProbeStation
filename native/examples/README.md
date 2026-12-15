# 制作自己的 QML 界面

需要导入单个小组件时，请看[小组件教程](../widgets/README.md)和[组件式 HMI 示例](WidgetsDemo/WidgetsDemo.psproj)。

## 先运行示例

1. 按 **Ctrl+O** 打开 [DriveDemo/DriveDemo.psproj](DriveDemo/DriveDemo.psproj)，再打开 [OverviewDemo/OverviewDemo.psproj](OverviewDemo/OverviewDemo.psproj)。分别点击左侧两个工程名旁的播放图标。
2. 两个示例第一次打开时分别显示 **驱动仪表** 和 **点位总览**。按 **F11** 切换全屏。程序会把上次查看的页面记在每个工程自己的 `layout.json` 里。要保留原始示例，可先通过 **文件 → 工程另存为** 创建独立的工程文件夹。
3. 复制本目录的 `DriveConsole.qml` 或 `Overview.qml` 到自己的工作目录，用文本编辑器修改并保存为 UTF-8。
4. 在 HMI 页点击 **视图 → 导入 QML 界面…**，导入修改后的 `.qml` 文件。还没有 HMI 的工程可右键工程名，从 **工程设置** 中首次导入。成功后即可在该工程名下选择 **HMI**。QML 可以执行代码，确认来源可信并检查内容后再允许加载。
5. 按 **Ctrl+S** 保存。工程的 `layout.json` 记录视图设置和界面索引。分组和点位单独存放在 [points.json](DriveDemo/points.json)，入口文件 `.psproj` 引用同目录的这两个文件。每个整页界面的 `HMI/<界面名称>.json` 都指向一个 `HMI/qml/*.qml` 文件，例如[驱动仪表的界面描述](DriveDemo/HMI/驱动仪表.json)和[整页源码](DriveDemo/HMI/qml/驱动仪表.qml)。
6. 在 HMI 页使用 **视图 → 打开目录 → 工程 HMI**，编辑工程里的 QML 副本，再选 **视图 → 管理界面 → 重新加载界面**。复制工程时请带上整个文件夹，在另一台电脑上选择其中的 `.psproj` 打开。导入时只复制主文件，不收集外部依赖。移除界面会移除工程内对应的页面文件，原始导入文件保留。

驱动仪表适合演示设备，默认使用以下点位。其他设备请先核对地址、站号、功能码、量程和工程单位。点位总览自动读取全部点位，支持搜索、仅看告警、原始值和物理值切换。

| 演示点位 | 十六进制地址 | 十进制地址 | 工程单位 |
| --- | --- | --- | --- |
| 实际频率 | 0x3000 | 12288 | Hz |
| 电机转速 | 0x3001 | 12289 | rpm |
| 母线电压 | 0x3002 | 12290 | V |
| 运行状态 | 0x3003 | 12291 | 0 停止、1 运行 |

<!-- mcp-reference -->

## 从一个数字开始

将下面的内容保存为 `MySpeed.qml` 后导入。可以把 `12289` 改成自己设备上的唯一地址。该示例在停采、断线或分组暂停时隐藏旧读数，恢复采集后按当前点位显示。

```qml
import QtQuick

Rectangle {
    id: page
    color: probe.dark ? "#181b1e" : "#f4f6f8"
    readonly property var speed: probe.byAddress["12289"] || ({})
    readonly property bool live: probe.running && probe.online
                                 && speed.valid === true && !speed.paused
    Column {
        anchors.centerIn: parent
        spacing: 12
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            textFormat: Text.PlainText
            text: page.speed.name || "找不到唯一的点位"
            color: probe.dark ? "#acb9bf" : "#4f6068"
            font.pixelSize: 18
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            textFormat: Text.PlainText
            text: page.live ? page.speed.display + " " + page.speed.unit : "—"
            color: page.live && page.speed.alarm ? "#e15247"
                : probe.dark ? "#7ae2c8" : "#096752"
            font.pixelSize: Math.max(24, Math.min(84, page.width / 9))
        }
    }
}
```

使用 `Item` 或 `Rectangle` 作为根元素。程序负责根元素大小，内部可用 `anchors` 和 `QtQuick.Layouts` 适配窗口。请勿以 `Window` 或 `ApplicationWindow` 作为根元素。优先使用单文件的 `QtQuick`、`QtQuick.Layouts` 和 `QtQuick.Controls.Basic` 组件。外部图片、字体、脚本和子组件不会随主文件一起复制。

## 读取设备与点位

程序会为当前设备注入 `probe`，绑定表达式会随数据刷新。请避免在高频定时器里主动轮询。切换设备后使用对应设备的 HMI。

| 表达式 | 含义 |
| --- | --- |
| `probe.deviceName` | 当前设备名称 |
| `probe.dark` | 是否使用深色主题 |
| `probe.running`、`probe.online` | 采集或监听已启动、当前通道在线 |
| `probe.points` | 按分组及点位配置顺序排列的数组 |
| `probe.byName["电机转速"]` | 仅在名称唯一时返回点位 |
| `probe.byAddress["12289"]` | 仅在十进制地址唯一时返回点位 |
| `probe.byKey["点位标识"]` | 通过点位的 `key` 精确绑定 |

不同站号或数据区可以使用相同地址，名称和地址重复时，请使用 `byKey` 或结合站号、功能码和地址一起查找。以下表达式可以代替示例的 `speed` 绑定。

```qml
readonly property var speed: probe.points.find(p =>
    p.slave === 1 && p.fc === 3 && p.address === 12289) || ({})
```

| 点位字段 | 含义 |
| --- | --- |
| `key`、`name`、`group` | 点位唯一标识、点位名称、分组名称 |
| `slave`、`fc`、`address` | 站号、读取功能码、十进制地址 |
| `raw` | 原始值文本，保留十六进制等显示格式 |
| `value` | 换算后的物理数值，无有效数据时为 `null`，适用于绘制仪表和曲线 |
| `display`、`unit` | 格式化的物理值或枚举文字、单独的工程单位 |
| `valid`、`paused` | 上次读数是否有效、当前分组是否暂停 |
| `time`、`alarm` | 上次采样的北京时间、告警消息 |

设备停止时仍可能保留上次读数。显示实时值时请同时检查连接状态、点位有效性和分组暂停状态，并根据需要显示采样时间。

## 请求写入

两个随附示例都只显示数据。如果要给自定义 HMI加写入入口，请在用户主动点击按钮时调用 `probe.requestWrite(point.key)`。它只请求打开程序的写入窗口，仍需用户核对设备、站号、地址和目标值并提交。不要在绑定、页面载入或定时器里自动触发该方法。
