# 编写 HMI 小组件

一个 `.qml` 文件显示一个点位。同一个文件可以添加多次，每张卡片单独选点位、颜色和量程。

## 先试已有的组件

1. 在 HMI 工作区左上角点击 **切换界面**，选择上方的组件界面，再使用 **视图 → 添加小组件** 或按 **Ctrl+Shift+A**，也可先打开 [WidgetsDemo.psproj](../examples/WidgetsDemo/WidgetsDemo.psproj) 并点击工程名旁的播放图标。
2. 在 **QML 组件** 下选择已有组件，或点 **导入 QML 文件…** 选择自己的文件。
3. 绑定点位，设置量程、标题和颜色。选择原始值时，量程也使用原始值。右侧预览在没有新读数时会使用示例数据。
4. 点击 **添加到 HMI**。如在编辑界面，完成拖动和调宽后点击 **保存界面**。组件界面保存在工程的 `HMI/<界面名称>.json` 中，引用的组件保存在 `HMI/widgets` 目录。如果同时修改了设备配置，按 **Ctrl+S** 一起保存。

<!-- mcp-reference -->

| 文件 | 适合的场景 |
| --- | --- |
| `数字读数.qml` | 大字显示读数和单位，长读数自动缩小字号 |
| `圆弧仪表.qml` | 转速、频率或压力，弧线表示在量程中的位置 |
| `液位柱.qml` | 液位、电量或进度，柱高按量程换算 |
| `状态灯.qml` | 开关、运行标志或枚举。零值灭灯，非零亮灯，告警标红 |

仪表和液位柱的图形限制在量程两端，读数仍显示实际值。仅当状态码为 1 时才应亮灯的设备，可复制 `状态灯.qml`，把 `tileData.value !== 0` 改为 `tileData.value === 1`。

## 写一个最小示例

将以下代码保存为 UTF-8 文件 `我的读数.qml`，在组件设置中点击 **导入 QML 文件…**，再选择点位。也可以把文件放在程序旁的 `widgets` 文件夹，点击 **刷新** 后选用。QML 可以执行代码和访问本机资源，请先检查文件内容，只运行可信文件。

```qml
import QtQuick

Item {
    Text {
        anchors.fill: parent
        textFormat: Text.PlainText
        text: tileData.valid
              ? tileData.display + (tileData.unit ? " " + tileData.unit : "")
              : (tileData.online ? "暂无有效数据" : "离线")
        color: tileData.valid ? tileData.accent : (tileData.dark ? "#ababab" : "#626c78")
        font.pixelSize: 48
        fontSizeMode: Text.Fit
        minimumPixelSize: 11
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
}
```

卡片负责标题、告警边框和采样时间，组件只绘制中间区域。用 `Item` 或 `Rectangle` 作为根元素，由程序设置尺寸。建议在 130 × 75 和 230 × 100 两种尺寸下检查效果。用 `import QtQuick` 和单个源文件完成绘制，避免引用相邻图片、其他 QML 文件或脚本。

## 用 tileData 读取当前点位

程序提供只读对象 `tileData`。在属性表达式中引用下面的字段，数据变化时界面会自动更新，无需定时查询。

| 字段 | 用法 |
| --- | --- |
| `valid`、`online` | 先检查 `valid`，只有新鲜且有效的数据才能用于实时显示。仅凭通道在线无法判断当前点位是否有效 |
| `display`、`unit` | 显示文字和独立的单位。枚举可能显示“运行”等文字 |
| `value`、`raw` | `value` 是用于绘图或判断的数字，`raw` 是保留原始格式的字符串 |
| `useRaw` | 启用时 `display` 和 `value` 使用原始值，`unit` 为空 |
| `minimum`、`maximum` | 量程上下限。计算比例前检查 `maximum > minimum` |
| `dark`、`accent` | 深色主题开关和当前强调色 |
| `alarm`、`time` | 告警信息和采样时间文本，无告警时 `alarm` 为空字符串 |
| `title`、`name`、`group`、`address` | 卡片标题、点位名、分组名和数字地址 |

自制组件请使用独立文件名。工程优先加载自己的 `HMI/widgets` 副本。换电脑时请复制整个工程文件夹。打开工程时选择其中的 `.psproj`。导入同名且内容不同的文件时程序会自动改名，请在组件设置里核对选中的版本。
