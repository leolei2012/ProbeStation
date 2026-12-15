import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: field
    Theme { id: skin }
    property bool searchable: false
    implicitHeight: 32
    leftPadding: searchable ? 31 : 11
    rightPadding: searchable && text.length > 0 ? 28 : 11
    font.pixelSize: 13
    color: skin.text
    placeholderTextColor: skin.muted
    selectedTextColor: skin.accentText
    selectionColor: skin.accent
    selectByMouse: true
    hoverEnabled: true

    background: Rectangle {
        implicitWidth: 136
        implicitHeight: 32
        radius: 8
        color: field.activeFocus ? skin.surface : skin.inset
        border.width: 1
        border.color: field.activeFocus ? skin.accent
                    : field.hovered ? (skin.dark ? "#464a54" : "#c5cedb") : skin.stroke
    }

    // Optional leading vector search magnifier
    Canvas {
        visible: field.searchable
        x: 10
        anchors.verticalCenter: parent.verticalCenter
        width: 14; height: 14
        property color ink: field.activeFocus ? skin.accent : skin.muted
        onInkChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.strokeStyle = ink
            ctx.lineWidth = 1.45
            ctx.lineCap = "round"
            ctx.beginPath()
            ctx.arc(6, 6, 4.1, 0, Math.PI * 2)
            ctx.moveTo(9.1, 9.1)
            ctx.lineTo(12.2, 12.2)
            ctx.stroke()
        }
    }

    // Optional clear button when searchable and non-empty
    Rectangle {
        visible: field.searchable && field.text.length > 0
        anchors.right: parent.right
        anchors.rightMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        width: 18; height: 18; radius: 9
        color: clearHover.hovered ? skin.hover : "transparent"
        Text {
            anchors.centerIn: parent
            text: "×"
            color: clearHover.hovered ? skin.text : skin.muted
            font.pixelSize: 13
        }
        HoverHandler { id: clearHover; cursorShape: Qt.PointingHandCursor }
        TapHandler {
            onTapped: {
                field.text = ""
                field.textEdited()
                field.forceActiveFocus()
            }
        }
    }
}
