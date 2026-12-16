import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: popup
    Theme { id: skin }
    signal picked(string value)
    property date selected: new Date()
    property date showing: new Date()
    function choose(value) {
        const date = value.slice(0, 10).split("-")
        const parsed = new Date(Number(date[0]), Number(date[1]) - 1, Number(date[2]), 12)
        selected = isNaN(parsed.getTime()) ? new Date() : parsed
        showing = selected
        clock.text = value.slice(11, 23)
        open()
        clock.forceActiveFocus()
        clock.selectAll()
    }
    function moveMonth(delta) {
        showing = new Date(showing.getFullYear(), showing.getMonth() + delta, 1, 12)
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 344
    modal: true
    focus: true
    padding: 18
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    Overlay.modal: Rectangle { color: skin.overlayDim }
    background: Rectangle {
        color: skin.dark ? "#24252a" : "#ffffff"
        border.color: skin.stroke
        radius: 14
    }
    contentItem: ColumnLayout {
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            ActionButton {
                id: prevMonthBtn
                compact: true; implicitWidth: 30; horizontalPadding: 0
                Accessible.name: "上个月"
                onClicked: popup.moveMonth(-1)
                contentItem: Item {
                    Canvas {
                        anchors.centerIn: parent; width: 12; height: 12
                        property color ink: prevMonthBtn.hovered ? skin.text : skin.muted
                        onInkChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d"); ctx.reset()
                            ctx.strokeStyle = ink; ctx.lineWidth = 1.6; ctx.lineCap = "round"; ctx.lineJoin = "round"
                            ctx.beginPath(); ctx.moveTo(7.5, 2.5); ctx.lineTo(4, 6); ctx.lineTo(7.5, 9.5); ctx.stroke()
                        }
                    }
                }
            }
            Text {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 15; font.weight: Font.DemiBold; color: skin.text
                text: Qt.formatDate(popup.showing, "yyyy 年 M 月")
            }
            ActionButton {
                id: nextMonthBtn
                compact: true; implicitWidth: 30; horizontalPadding: 0
                Accessible.name: "下个月"
                onClicked: popup.moveMonth(1)
                contentItem: Item {
                    Canvas {
                        anchors.centerIn: parent; width: 12; height: 12
                        property color ink: nextMonthBtn.hovered ? skin.text : skin.muted
                        onInkChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d"); ctx.reset()
                            ctx.strokeStyle = ink; ctx.lineWidth = 1.6; ctx.lineCap = "round"; ctx.lineJoin = "round"
                            ctx.beginPath(); ctx.moveTo(4.5, 2.5); ctx.lineTo(8, 6); ctx.lineTo(4.5, 9.5); ctx.stroke()
                        }
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: skin.strokeSubtle }
        DayOfWeekRow {
            Layout.fillWidth: true
            Layout.preferredHeight: 24
            locale: grid.locale
            delegate: Text {
                required property var model
                text: model.narrowName
                font.pixelSize: 12; font.weight: Font.Medium; color: skin.muted
                horizontalAlignment: Text.AlignHCenter
            }
        }
        MonthGrid {
            id: grid
            Layout.fillWidth: true
            Layout.preferredHeight: 188
            month: popup.showing.getMonth()
            year: popup.showing.getFullYear()
            locale: Qt.locale("zh_CN")
            delegate: Rectangle {
                required property var model
                readonly property bool active: model.year === popup.selected.getFullYear()
                    && model.month === popup.selected.getMonth() && model.day === popup.selected.getDate()
                radius: 8
                color: active ? skin.accent : over.hovered ? skin.hover : "transparent"
                border.width: !active && model.today ? 1 : 0
                border.color: skin.accentStroke
                Text {
                    anchors.centerIn: parent
                    text: parent.model.day
                    font.pixelSize: 13
                    font.weight: parent.active ? Font.DemiBold : Font.Normal
                    color: parent.active ? skin.accentText : parent.model.month === grid.month ? skin.text : skin.muted
                }
                HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
            }
            onClicked: date => popup.selected = date
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: skin.strokeSubtle }
        RowLayout {
            spacing: 8
            Text { text: "本地时间"; color: skin.muted; font.pixelSize: 12 }
            TextBox {
                id: clock
                Layout.fillWidth: true
                font.family: "Consolas"
                placeholderText: "HH:mm:ss.zzz"
                validator: RegularExpressionValidator { regularExpression: /([01][0-9]|2[0-3]):[0-5][0-9](:[0-5][0-9](\.[0-9]{1,3})?)?/ }
            }
        }
        RowLayout {
            spacing: 8
            Rectangle {
                implicitHeight: 24; radius: 6
                color: skin.accentSoft
                implicitWidth: pickedDateLabel.implicitWidth + 14
                Text {
                    id: pickedDateLabel
                    anchors.centerIn: parent
                    text: Qt.formatDate(popup.selected, "yyyy-MM-dd")
                    color: skin.accent; font.pixelSize: 12; font.family: "Consolas"; font.weight: Font.Medium
                }
            }
            Item { Layout.fillWidth: true }
            ActionButton { text: "取消"; onClicked: popup.close() }
            ActionButton {
                text: "确定"; primary: true; enabled: clock.acceptableInput
                onClicked: {
                    popup.picked(Qt.formatDate(popup.selected, "yyyy-MM-dd") + " " + clock.text)
                    popup.close()
                }
            }
        }
    }
}
