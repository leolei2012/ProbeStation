import QtQuick
import QtQuick.Controls

AbstractButton {
    id: control
    objectName: "softwareSettings"
    text: "设置"
    Accessible.name: "软件设置"
    implicitHeight: 35
    implicitWidth: 86
    leftPadding: 9
    rightPadding: 9
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    onClicked: station.action("settings")
    Keys.onReturnPressed: click()
    ToolTip.visible: hovered
    ToolTip.delay: 500
    ToolTip.text: "软件设置 (Ctrl+,)"

    Theme { id: skin }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
    background: Rectangle {
        radius: 7
        color: control.down ? skin.accentSoft : control.hovered ? skin.hover : "transparent"
        border.width: control.visualFocus ? 1 : 0
        border.color: skin.accent
    }
    contentItem: Item {
        Canvas {
            id: gear
            anchors.verticalCenter: parent.verticalCenter
            width: 18
            height: 18
            property color ink: control.hovered ? skin.text : skin.textSecondary
            onInkChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.translate(9, 9)
                ctx.strokeStyle = ink
                ctx.lineWidth = 1.4
                ctx.lineJoin = "round"
                ctx.beginPath()
                ctx.moveTo(-1.8, -5.9)
                for (let i = 0; i < 8; ++i) {
                    ctx.lineTo(-1.1, -7.6)
                    ctx.lineTo(1.1, -7.6)
                    ctx.lineTo(1.8, -5.9)
                    ctx.rotate(Math.PI / 4)
                    ctx.lineTo(-1.8, -5.9)
                }
                ctx.closePath()
                ctx.stroke()
                ctx.beginPath()
                ctx.arc(0, 0, 2.8, 0, 2 * Math.PI)
                ctx.stroke()
            }
        }
        Text {
            anchors.left: gear.right
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            text: control.text
            color: skin.text
            font.pixelSize: 13
        }
    }
}
