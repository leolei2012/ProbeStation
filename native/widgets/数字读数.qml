import QtQuick

Item {
    id: root
    readonly property color muted: tileData.dark ? "#8c94a3" : "#647082"
    readonly property color ink: !tileData.valid ? muted : tileData.alarm
                                 ? (tileData.dark ? "#f87171" : "#c82a36") : tileData.accent
    readonly property int size: Math.round(Math.max(16, Math.min(72, height * .60, width * .27)))

    TextMetrics {
        id: measure
        font.family: "Consolas"
        font.pixelSize: root.size
        font.weight: Font.DemiBold
        text: number.text
    }
    TextMetrics {
        id: measureUnit
        font.pixelSize: Math.max(12, Math.round(root.size * .38))
        text: tileData.unit
    }
    Column {
        anchors.centerIn: parent
        spacing: 3
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: unit.visible ? 6 : 0
            Text {
                id: number
                readonly property real available: Math.max(0, root.width - unit.width - parent.spacing)
                width: Math.min(implicitWidth, available)
                textFormat: Text.PlainText
                text: tileData.valid ? tileData.display : "—"
                color: root.ink
                font.family: "Consolas"
                font.pixelSize: Math.max(12, Math.floor(root.size * Math.min(1, available / Math.max(1, measure.advanceWidth))))
                font.weight: Font.DemiBold
                elide: Text.ElideMiddle
            }
            Text {
                id: unit
                visible: tileData.valid && tileData.unit.length > 0
                anchors.baseline: number.baseline
                width: visible ? Math.min(Math.ceil(measureUnit.advanceWidth) + 1, root.width * .29) : 0
                textFormat: Text.PlainText
                text: tileData.unit
                color: root.muted
                font.pixelSize: Math.max(12, Math.round(root.size * .38))
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                elide: Text.ElideRight
            }
        }
        Text {
            visible: !tileData.valid
            anchors.horizontalCenter: parent.horizontalCenter
            width: root.width
            textFormat: Text.PlainText
            text: tileData.online ? "暂无有效数据" : "离线"
            color: root.muted
            font.pixelSize: root.width < 160 ? 11 : 12
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideMiddle
        }
    }
}
