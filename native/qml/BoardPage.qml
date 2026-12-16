import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    objectName: "boardPage"
    Theme { id: skin }
    readonly property bool customPanel: panels.current > 0
    readonly property bool fullScreen: station.fullScreen

    Component.onCompleted: panels.attach(panelHost)
    Component.onDestruction: panels.detach()

    ColumnLayout {
        anchors.fill: parent
        spacing: page.fullScreen ? 0 : 8

        ActionButton {
            id: switcher
            objectName: "hmiSwitcherButton"
            visible: !page.fullScreen && !board.editing
            Layout.alignment: Qt.AlignLeft
            Layout.maximumWidth: Math.min(page.width, 320)
            compact: true
            text: page.customPanel ? (panels.names[panels.current] || "") : board.title
            Accessible.name: "切换界面，当前为" + text
            ToolTip.visible: hovered && currentName.truncated
            ToolTip.text: text
            ToolTip.delay: 500
            contentItem: RowLayout {
                spacing: 9
                Text {
                    text: "切换界面"
                    font.pixelSize: 12
                    color: skin.muted
                }
                Rectangle { implicitWidth: 1; implicitHeight: 13; color: skin.stroke }
                Text {
                    id: currentName
                    Layout.fillWidth: true
                    text: switcher.text
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: skin.text
                    font.pixelSize: 13
                    font.weight: Font.Medium
                }
                Canvas {
                    Layout.preferredWidth: 10; Layout.preferredHeight: 10
                    property color ink: switcher.hovered ? skin.accent : skin.muted
                    onInkChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d"); ctx.reset()
                        ctx.strokeStyle = ink; ctx.lineWidth = 1.5; ctx.lineCap = "round"; ctx.lineJoin = "round"
                        ctx.beginPath(); ctx.moveTo(1.5, 3.5); ctx.lineTo(5, 6.8); ctx.lineTo(8.5, 3.5); ctx.stroke()
                    }
                }
            }
            onClicked: station.showHmiSwitcher(mapToItem(null, 0, height + 4))
        }

        // Error banner
        Rectangle {
            visible: panels.error.length > 0 && !page.fullScreen
            Layout.fillWidth: true
            implicitHeight: issueRow.implicitHeight + 16
            color: skin.badSoft
            border.color: skin.badStroke
            radius: 10
            RowLayout {
                id: issueRow
                anchors.fill: parent
                anchors.margins: 8
                anchors.leftMargin: 12; anchors.rightMargin: 10
                spacing: 10
                Text {
                    Layout.fillWidth: true
                    text: panels.error
                    textFormat: Text.PlainText
                    color: skin.bad
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
                ActionButton {
                    text: "关闭"
                    compact: true
                    subtle: true
                    onClicked: panels.dismiss()
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Dashboard {
                anchors.fill: parent
                visible: !page.customPanel
            }
            Item {
                id: panelHost
                objectName: "panelHost"
                anchors.fill: parent
                visible: page.customPanel
                clip: true
            }
        }
    }
}
