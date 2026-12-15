import QtQuick
import QtQuick.Controls.Basic

CheckBox {
    id: control
    Theme { id: skin }
    property bool compact: false
    implicitHeight: compact ? 28 : 32
    font.pixelSize: compact ? 12 : 13
    padding: 5
    spacing: 7
    hoverEnabled: true
    opacity: enabled ? 1 : 0.45

    indicator: Rectangle {
        width: 16; height: 16
        radius: 5
        x: control.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        color: control.checked ? skin.accent : skin.inset
        border.width: control.checked ? 0 : 1
        border.color: control.hovered || control.visualFocus ? skin.accent : skin.stroke
        Canvas {
            anchors.fill: parent
            visible: control.checked
            onVisibleChanged: if (visible) requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = "#ffffff"
                ctx.lineWidth = 1.9
                ctx.lineCap = "round"
                ctx.lineJoin = "round"
                ctx.beginPath()
                ctx.moveTo(4, 8.2)
                ctx.lineTo(6.8, 11)
                ctx.lineTo(12.2, 5.2)
                ctx.stroke()
            }
        }
    }

    contentItem: Text {
        leftPadding: control.indicator.width + control.spacing
        text: control.text
        textFormat: Text.PlainText
        color: skin.text
        font: control.font
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        radius: 7
        color: control.hovered && control.enabled ? skin.raised : "transparent"
    }

    HoverHandler { cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
}
