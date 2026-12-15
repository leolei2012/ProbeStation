import QtQuick

Item {
    id: root
    // 如仅某个状态码表示开启，可将下面的条件改为 tileData.value === 1。
    readonly property bool lit: tileData.valid && tileData.value !== 0
    readonly property bool alarm: tileData.valid && tileData.alarm !== ""
    readonly property color muted: tileData.dark ? "#aab2bd" : "#626c78"
    readonly property color ink: alarm ? (tileData.dark ? "#ff827d" : "#c82a36")
                                      : lit ? tileData.accent : muted
    readonly property int diameter: Math.round(Math.min(94, height * .73, width * .31))

    Item {
        id: lamp
        x: Math.round(root.width * .05)
        width: root.diameter
        height: width
        anchors.verticalCenter: parent.verticalCenter
        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: root.ink
            opacity: root.lit || root.alarm ? .12 : .06
        }
        Rectangle {
            anchors.centerIn: parent
            width: Math.round(parent.width * .76)
            height: width
            radius: width / 2
            border.color: root.ink
            color: "transparent"
            opacity: .65
        }
        Rectangle {
            anchors.centerIn: parent
            width: Math.round(parent.width * .56)
            height: width
            radius: width / 2
            color: root.ink
            opacity: root.lit ? 1 : .23
        }
        Rectangle {
            visible: !tileData.valid
            anchors.centerIn: parent
            width: Math.round(parent.width * .27)
            height: 2
            radius: 1
            color: root.muted
        }
    }
    Column {
        x: lamp.x + lamp.width + 10
        width: Math.max(0, root.width - x)
        anchors.verticalCenter: parent.verticalCenter
        spacing: 4
        Text {
            width: parent.width
            verticalAlignment: Text.AlignBottom
            text: !tileData.valid ? "—" : tileData.display + (tileData.unit ? " " + tileData.unit : "")
            textFormat: Text.PlainText
            color: root.ink
            font.pixelSize: Math.max(14, Math.round(Math.min(46, root.height * .36, width * .28)))
            font.weight: Font.DemiBold
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 11
            elide: Text.ElideRight
        }
        Text {
            width: parent.width
            text: !tileData.valid ? (tileData.online ? "暂无有效数据" : "离线")
                  : root.alarm ? tileData.alarm : root.lit ? "亮  ·  非零" : "灭  ·  零值"
            textFormat: Text.PlainText
            color: root.alarm ? root.ink : root.muted
            font.pixelSize: root.width < 160 ? 11 : 12
            elide: Text.ElideRight
        }
    }
}
