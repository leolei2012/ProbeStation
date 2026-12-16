import QtQuick

Item {
    id: root
    readonly property bool ranged: tileData.maximum > tileData.minimum
    readonly property real ratio: !tileData.valid || !ranged ? 0
        : Math.max(0, Math.min(1, (tileData.value - tileData.minimum) / (tileData.maximum - tileData.minimum)))
    readonly property color muted: tileData.dark ? "#8c94a3" : "#647082"
    readonly property color ink: !tileData.valid ? muted : tileData.alarm
                                 ? (tileData.dark ? "#f87171" : "#c82a36") : tileData.accent
    readonly property bool compact: width < 185

    Rectangle {
        id: tube
        x: Math.round(root.width * .045)
        y: 6
        width: Math.round(Math.min(48, root.width * .155))
        height: Math.max(0, root.height - 12)
        radius: 6
        color: tileData.dark ? "#2c2f36" : "#e6ebf2"
        border.color: tileData.dark ? "#3b3f4a" : "#cfd7e3"
        Rectangle {
            width: Math.max(0, parent.width - 6)
            height: Math.max(0, (parent.height - 6) * root.ratio)
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 3
            radius: 2
            color: root.ink
            Rectangle {
                visible: parent.height > 6
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: 3
                radius: 1
                color: "white"
                opacity: .38
            }
        }
    }
    Repeater {
        model: 9
        Rectangle {
            required property int index
            x: tube.x + tube.width + 4
            y: Math.round(tube.y + 3 + (tube.height - 6) * index / 8)
            width: index % 4 === 0 ? 9 : 4
            height: 1
            color: root.muted
            opacity: index % 4 === 0 ? 1 : .55
            Text {
                visible: !root.compact && (parent.index === 0 || parent.index === 8)
                x: parent.width + 4
                anchors.verticalCenter: parent.verticalCenter
                width: root.width * .18
                text: parent.index === 0 ? tileData.maximum : tileData.minimum
                font.pixelSize: 11
                font.family: "Consolas"
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 9
                color: root.muted
                elide: Text.ElideMiddle
            }
        }
    }
    Column {
        x: tube.x + tube.width + 17 + (root.compact ? 0 : root.width * .18)
        width: Math.max(0, root.width - x)
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        Text {
            width: parent.width
            verticalAlignment: Text.AlignBottom
            text: tileData.valid ? tileData.display : "—"
            textFormat: Text.PlainText
            font.family: "Consolas"
            font.weight: Font.DemiBold
            font.pixelSize: Math.max(16, Math.round(Math.min(root.height * .45, width * .32, 64)))
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 11
            elide: Text.ElideMiddle
            color: root.ink
            horizontalAlignment: Text.AlignHCenter
        }
        Text {
            width: parent.width
            text: !tileData.valid ? (tileData.online ? "暂无有效数据" : "离线")
                  : !root.ranged ? "量程无效"
                  : tileData.value > tileData.maximum ? "高于量程"
                  : tileData.value < tileData.minimum ? "低于量程" : tileData.unit
            textFormat: Text.PlainText
            font.pixelSize: root.compact ? 11 : 13
            horizontalAlignment: Text.AlignHCenter
            color: root.muted
            elide: Text.ElideRight
        }
    }
}
