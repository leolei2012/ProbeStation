import QtQuick
import QtQuick.Layouts

Rectangle {
    id: pane
    objectName: "tilePreview"
    required property var draft
    required property var point
    required property color accent
    required property int columns
    required property bool active
    required property bool validRange
    readonly property bool note: draft.kind === "note"
    readonly property bool independent: note || (draft.kind === "timer" && !draft.writeOnFinish)
    readonly property var reading: (active && draft.key && board.values[draft.key]) || ({})
    readonly property bool example: !note && !!point && !reading.fresh
    readonly property int span: Math.max(1, Math.min(columns, draft.span))
    readonly property var sample: {
        if (note || !point) return {}
        if (!example) return reading
        // The sample lives only in this pane. It never enters the model, a trace or a write request.
        const isSwitch = draft.kind === "status" || (point.state && draft.kind !== "trend")
        const value = isSwitch ? 1 : draft.minimum + (draft.maximum - draft.minimum) * 0.64
        const text = Number(value.toPrecision(4)).toString()
        const trace = draft.kind === "trend"
            ? [18, 21, 19, 26, 40, 39, 45, 36, 39, 50, 48, 60, 55, 61, 64]
              .map(v => ({ valid: true, raw: v, physical: v })) : []
        return Object.assign({}, point, {
            valid: true, fresh: true, online: false, writable: false, alarm: "",
            number: value, physical: value, raw: text, status: "示例数据",
            display: text + (point.unit ? " " + point.unit : ""), trace: trace
        })
    }
    Theme { id: skin }
    color: skin.inset
    radius: 12
    border.color: skin.strokeSubtle
    implicitHeight: 354
    clip: true

    // Subtle engineering dot-grid canvas backdrop
    Canvas {
        anchors.fill: parent
        property bool dark: skin.dark
        onDarkChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.fillStyle = dark ? "rgba(255,255,255,0.05)" : "rgba(15,23,42,0.06)"
            for (let x = 14; x < width - 8; x += 18)
                for (let y = 44; y < height - 48; y += 18) {
                    ctx.beginPath()
                    ctx.arc(x, y, 1, 0, Math.PI * 2)
                    ctx.fill()
                }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            spacing: 7
            Rectangle { implicitWidth: 7; implicitHeight: 7; radius: 3.5; color: pane.accent }
            Text { text: "实时预览"; color: skin.text; font.pixelSize: 13; font.weight: Font.DemiBold }
            Item { Layout.fillWidth: true }
            Rectangle {
                visible: !!pane.point && !pane.note
                radius: 11
                implicitWidth: sourceRow.implicitWidth + 16
                implicitHeight: 22
                color: pane.example ? skin.surface : skin.goodSoft
                border.color: pane.example ? skin.strokeSubtle : skin.goodStroke
                RowLayout {
                    id: sourceRow
                    anchors.centerIn: parent
                    spacing: 5
                    Rectangle {
                        implicitWidth: 5; implicitHeight: 5; radius: 2.5
                        color: pane.example ? skin.muted : skin.good
                    }
                    Text {
                        id: source
                        objectName: "previewSource"
                        text: pane.example ? "示例数据" : "实时数据"
                        font.pixelSize: 11; font.weight: Font.Medium
                        color: pane.example ? skin.textSecondary : skin.good
                    }
                }
            }
        }
        Item { Layout.fillHeight: true }
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 220
            Loader {
                id: frame
                anchors.fill: parent
                active: pane.active && pane.validRange && (pane.independent || !!pane.point)
                sourceComponent: BoardTile {
                    objectName: "previewCard"
                    tile: pane.draft
                    pos: -1
                    preview: true
                    editing: false
                    dragged: false
                    accent: pane.accent
                    sample: pane.sample
                    series: pane.sample.trace || []
                    columns: pane.columns
                    tileUnit: width
                }
            }
            Rectangle {
                visible: !frame.active
                anchors.centerIn: parent
                height: 36; radius: 10
                width: Math.min(parent.width, emptyMsg.implicitWidth + 28)
                color: skin.surface
                border.color: skin.strokeSubtle
                Text {
                    id: emptyMsg
                    anchors.centerIn: parent
                    color: skin.muted
                    font.pixelSize: 12
                    text: !pane.validRange ? "请输入有效的量程范围" : "请选择要绑定的设备点位"
                }
            }
        }
        RowLayout {
            spacing: 5
            Layout.fillWidth: true
            Repeater {
                model: pane.columns
                Rectangle {
                    required property int index
                    Layout.fillWidth: true
                    implicitHeight: 5
                    radius: 2.5
                    color: index < pane.span ? pane.accent : skin.stroke
                }
            }
            Text {
                Layout.leftMargin: 6
                text: "占 " + pane.span + " / " + pane.columns + " 列"
                color: skin.muted; font.pixelSize: 11; font.family: "Consolas"
            }
        }
        Item { Layout.fillHeight: true }
        Text {
            Layout.fillWidth: true
            color: skin.muted
            wrapMode: Text.Wrap
            font.pixelSize: 12
            lineHeight: 1.35
            text: pane.note ? "说明文字会显示在 HMI 上，无需绑定点位。"
                  : pane.draft.kind === "timer" ? "预览不会启动计时或写入设备，保存后需手动开始计时。"
                  : ["control", "button"].includes(pane.draft.kind) ? "预览中无法发送写入指令。"
                  : !pane.point ? "试试其他点位名称、分组或地址。"
                  : pane.example ? "当前点位暂无实时读数；示例仅用于预览，不会写入设备或历史库。"
                  : "跟随所选点位实时更新，预览不会改变采集设置。"
        }
    }
}
