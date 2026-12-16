import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    objectName: "storagePage"
    Theme { id: skin }
    property bool ready: false
    function refresh() {
        if (visible && ready && station.selected > 0)
            archive.info()
    }
    Component.onCompleted: { ready = true; refresh() }
    onVisibleChanged: refresh()
    Connections {
        target: archive
        function onDeviceReset() { page.refresh() }
    }

    component Section: Rectangle {
        implicitHeight: content.implicitHeight + 36
        Layout.fillWidth: true
        color: skin.surface
        border.color: skin.stroke
        radius: 12
        default property alias inner: content.data
        ColumnLayout {
            id: content
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 18 }
            spacing: 12
        }
    }
    component Title: RowLayout {
        property alias text: titleLabel.text
        property color dotColor: skin.accent
        spacing: 8
        Rectangle { implicitWidth: 7; implicitHeight: 7; radius: 3.5; color: dotColor }
        Text {
            id: titleLabel
            font.pixelSize: 15
            font.weight: Font.DemiBold
            color: skin.text
            textFormat: Text.PlainText
        }
    }
    component Caption: Text {
        font.pixelSize: 12
        color: skin.muted
        textFormat: Text.PlainText
        Layout.fillWidth: true
        wrapMode: Text.Wrap
    }

    Flickable {
        id: scroller
        anchors.fill: parent
        contentWidth: width
        contentHeight: stack.implicitHeight + 12
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: SlimScrollBar {}

        ColumnLayout {
            id: stack
            width: scroller.width - 10
            spacing: 12

            // Section 1: Local Storage Overview with KPI sub-cards
            Section {
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Title { text: projects.path ? "工程存储" : "本机存储"; dotColor: skin.accent }
                    Item { Layout.fillWidth: true }
                    ActionButton { text: "刷新"; compact: true; onClicked: archive.info() }
                    ActionButton { text: "打开目录"; compact: true; onClicked: station.action("folder") }
                    ActionButton { text: "整理空间"; compact: true; onClicked: archive.checkpoint() }
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: page.width < 680 ? 2 : 4
                    columnSpacing: 10
                    rowSpacing: 10
                    Repeater {
                        model: [
                            { label: "历史库大小", value: archive.stats.size, dot: skin.accent, icon: 0 },
                            { label: "磁盘可用空间", value: archive.stats.free, dot: skin.good, icon: 1 },
                            { label: "当前设备采样", value: archive.stats.count, dot: "#a78bfa", icon: 2 },
                            { label: "锁定实验覆盖", value: archive.stats.protectedRows, dot: skin.warn, icon: 3 }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            Layout.fillWidth: true; Layout.preferredWidth: 1
                            implicitHeight: 82
                            radius: 10
                            color: skin.inset
                            border.color: skin.strokeSubtle
                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 13
                                spacing: 6
                                RowLayout {
                                    spacing: 7
                                    Rectangle {
                                        implicitWidth: 22; implicitHeight: 22; radius: 6
                                        color: Qt.rgba(Qt.color(modelData.dot).r, Qt.color(modelData.dot).g, Qt.color(modelData.dot).b, skin.dark ? 0.16 : 0.12)
                                        Canvas {
                                            anchors.centerIn: parent; width: 12; height: 12
                                            property int kind: modelData.icon
                                            property color ink: modelData.dot
                                            onInkChanged: requestPaint()
                                            onPaint: {
                                                const ctx = getContext("2d"); ctx.reset()
                                                ctx.strokeStyle = ink; ctx.lineWidth = 1.3; ctx.lineCap = "round"; ctx.lineJoin = "round"
                                                ctx.beginPath()
                                                if (kind === 0) {
                                                    ctx.ellipse(2, 1.5, 8, 2.8)
                                                    ctx.moveTo(2, 2.9); ctx.lineTo(2, 9.2)
                                                    ctx.moveTo(10, 2.9); ctx.lineTo(10, 9.2)
                                                    ctx.moveTo(2, 6.2); ctx.bezierCurveTo(2, 7.6, 10, 7.6, 10, 6.2)
                                                    ctx.moveTo(2, 9.2); ctx.bezierCurveTo(2, 10.6, 10, 10.6, 10, 9.2)
                                                } else if (kind === 1) {
                                                    ctx.roundedRect(1.5, 3, 9, 6.5, 1.5, 1.5)
                                                    ctx.moveTo(1.5, 7); ctx.lineTo(10.5, 7)
                                                    ctx.moveTo(8, 8.3); ctx.lineTo(8.5, 8.3)
                                                } else if (kind === 2) {
                                                    ctx.moveTo(1, 6.5); ctx.lineTo(3.3, 6.5); ctx.lineTo(4.8, 2.5)
                                                    ctx.lineTo(7.2, 9.8); ctx.lineTo(8.8, 5.2); ctx.lineTo(11, 5.2)
                                                } else {
                                                    ctx.roundedRect(2.5, 5.5, 7, 5, 1.2, 1.2)
                                                    ctx.moveTo(4, 5.5); ctx.lineTo(4, 3.8)
                                                    ctx.arc(6, 3.8, 2, Math.PI, 0, false)
                                                    ctx.lineTo(8, 5.5)
                                                }
                                                ctx.stroke()
                                            }
                                        }
                                    }
                                    Text {
                                        text: modelData.label
                                        font.pixelSize: 11; font.weight: Font.Medium; color: skin.muted
                                        elide: Text.ElideRight; Layout.fillWidth: true
                                    }
                                }
                                Text {
                                    text: modelData.value || "—"
                                    color: skin.text
                                    font.family: "Consolas"
                                    font.pixelSize: page.width < 840 ? 17 : 21
                                    font.weight: Font.Bold
                                    Layout.fillWidth: true; elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: metaGrid.implicitHeight + 18
                    radius: 8
                    color: skin.inset
                    border.color: skin.strokeSubtle
                    GridLayout {
                        id: metaGrid
                        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 12; rightMargin: 12 }
                        columns: 2
                        columnSpacing: 14; rowSpacing: 5
                        Text { text: "采样范围"; color: skin.muted; font.pixelSize: 12 }
                        Text {
                            Layout.fillWidth: true
                            text: archive.stats.coverage || "—"
                            color: skin.textSecondary; font.pixelSize: 12; font.family: "Consolas"
                            elide: Text.ElideRight
                        }
                        Text { text: "数据库文件"; color: skin.muted; font.pixelSize: 12 }
                        Text {
                            Layout.fillWidth: true
                            text: archive.stats.path || "—"
                            textFormat: Text.PlainText
                            color: skin.textSecondary; font.pixelSize: 12; font.family: "Consolas"
                            elide: Text.ElideMiddle
                        }
                    }
                }
            }

            // Section 2: Time Range Management
            Section {
                Title { text: "时段管理"; dotColor: "#a78bfa" }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: rangeText.implicitHeight + 16
                    radius: 8
                    color: archive.validRange ? skin.accentSoft : skin.inset
                    border.color: archive.validRange ? skin.accentStroke : skin.strokeSubtle
                    Text {
                        id: rangeText
                        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 12; rightMargin: 12 }
                        text: archive.validRange
                              ? station.deviceName + "   ·   " + archive.beginText + "   →   " + archive.endText + "（本地时间）"
                              : "请在历史数据页选择有效的时间范围。"
                        textFormat: Text.PlainText
                        color: archive.validRange ? skin.accent : skin.muted
                        font.pixelSize: 12; font.family: archive.validRange ? "Consolas" : Qt.application.font.family
                        wrapMode: Text.Wrap
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    ActionButton { text: "选择时段"; onClicked: station.go(2) }
                    ActionButton { text: "导出数据"; enabled: archive.validRange; onClicked: archive.exportRange() }
                    ActionButton { text: "预览清理范围"; danger: true; enabled: archive.validRange; onClicked: archive.cleanup() }
                    Caption { text: "清理时自动跳过已锁定的实验。"; horizontalAlignment: Text.AlignRight }
                }
            }

            // Section 3: Project Backup
            Section {
                Title { text: "工程备份"; dotColor: skin.good }
                Caption { text: "备份包含已打开工程的设备配置、采样和实验。恢复时会打开独立副本。" }
                RowLayout {
                    spacing: 8
                    ActionButton { text: "立即备份"; primary: true; onClicked: station.action("backup") }
                    ActionButton { text: "打开备份副本"; onClicked: station.action("restore") }
                    ActionButton { text: "自动备份与保留"; onClicked: station.action("maintenance") }
                }
            }

            // Section 4: Device Config JSON
            Section {
                Title { text: "设备配置"; dotColor: skin.warn }
                Caption { text: "JSON 文件仅包含设备与点位配置。导入会追加新设备，设备保持停止状态。" }
                RowLayout {
                    spacing: 8
                    ActionButton { text: "导入配置"; onClicked: station.action("import") }
                    ActionButton { text: "导出配置"; onClicked: station.action("export") }
                }
            }
        }
    }
}
