import QtQuick
import QtQuick.Controls.Basic

ComboBox {
    id: box
    Theme { id: skin }
    implicitHeight: 32
    leftPadding: 11
    rightPadding: 28
    font.pixelSize: 13
    opacity: enabled ? 1 : 0.42
    palette.text: skin.text
    palette.windowText: skin.text
    palette.buttonText: skin.text
    palette.window: skin.surface
    palette.base: skin.surface
    palette.button: skin.surface
    palette.highlight: skin.accentSoft
    palette.highlightedText: skin.accent

    background: Rectangle {
        implicitWidth: 96
        implicitHeight: 32
        color: box.down ? skin.hover : box.hovered ? skin.raised : skin.surface
        radius: 8
        border.width: 1
        border.color: box.visualFocus || box.popup.visible ? skin.accent
                    : box.hovered ? (skin.dark ? "#464a54" : "#c5cedb") : skin.stroke
    }

    contentItem: Text {
        leftPadding: 0
        rightPadding: 4
        text: box.displayText
        textFormat: Text.PlainText
        font: box.font
        color: skin.text
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Canvas {
        id: chevron
        x: box.width - width - 10
        anchors.verticalCenter: parent.verticalCenter
        width: 10
        height: 10
        property color ink: box.popup.visible ? skin.accent : box.hovered ? skin.text : skin.muted
        property bool open: box.popup.visible
        onInkChanged: requestPaint()
        onOpenChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.strokeStyle = ink
            ctx.lineWidth = 1.5
            ctx.lineCap = "round"
            ctx.lineJoin = "round"
            ctx.beginPath()
            if (open) {
                ctx.moveTo(1.5, 6.5)
                ctx.lineTo(5, 3.2)
                ctx.lineTo(8.5, 6.5)
            } else {
                ctx.moveTo(1.5, 3.5)
                ctx.lineTo(5, 6.8)
                ctx.lineTo(8.5, 3.5)
            }
            ctx.stroke()
        }
    }

    popup: Popup {
        y: box.height + 5
        width: Math.max(140, box.width)
        implicitHeight: Math.min(contentItem.implicitHeight + 12, 340)
        padding: 6
        margins: 6
        background: Rectangle {
            radius: 10
            color: skin.dark ? "#25262b" : "#ffffff"
            border.color: skin.stroke
        }
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            spacing: 2
            currentIndex: box.highlightedIndex
            model: box.popup.visible ? box.delegateModel : null
            ScrollBar.vertical: SlimScrollBar {}
        }
    }

    delegate: ItemDelegate {
        id: choiceItem
        required property int index
        readonly property bool selected: box.currentIndex === index
        width: ListView.view.width
        implicitHeight: 32
        highlighted: box.highlightedIndex === index
        leftPadding: 12
        rightPadding: 10
        contentItem: Text {
            text: box.textAt(choiceItem.index)
            textFormat: Text.PlainText
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
            color: choiceItem.selected ? skin.accent : skin.text
            font.pixelSize: 13
            font.weight: choiceItem.selected ? Font.DemiBold : Font.Normal
        }
        background: Rectangle {
            color: choiceItem.selected ? skin.accentSoft : (choiceItem.highlighted || choiceItem.hovered ? skin.hover : "transparent")
            radius: 6
            Rectangle {
                visible: choiceItem.selected
                x: 3; anchors.verticalCenter: parent.verticalCenter
                width: 3; height: 14; radius: 1.5
                color: skin.accent
            }
        }
    }

    HoverHandler { cursorShape: box.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
}
