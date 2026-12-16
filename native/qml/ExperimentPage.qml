import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ProbeStation 1.0

Item {
    id: page
    objectName: "experimentPage"
    Theme { id: skin }
    property bool ready: false
    readonly property var members: archive.comparedRecords
    readonly property var record: archive.records[archive.selectedRecord] || null
    function activate() {
        if (visible && ready)
            archive.loadExperiments()
    }
    Component.onCompleted: { ready = true; activate() }
    onVisibleChanged: activate()
    ArchiveDialog { id: edit }

    ColumnLayout {
        anchors.fill: parent
        spacing: 7

        // Header bar
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                text: "全部实验"
                color: skin.text; font.pixelSize: 15; font.weight: Font.DemiBold
            }
            Rectangle {
                implicitHeight: 20; radius: 10
                implicitWidth: recCount.implicitWidth + 14
                color: skin.accentSoft
                Text {
                    id: recCount
                    anchors.centerIn: parent
                    text: archive.records.length
                    color: skin.accent; font.pixelSize: 11; font.family: "Consolas"; font.weight: Font.DemiBold
                }
            }
            Text {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                color: skin.muted; font.pixelSize: 12; elide: Text.ElideRight
                text: page.width < 720 || !page.record ? "" :
                      page.members.length > 1 ? "已选 " + page.members.length + " 次实验 · 编辑和导出仅针对当前实验"
                                             : "点击其他行的「＋ 对比」叠加实验"
            }
            ActionButton {
                text: "显示曲线"; compact: true
                visible: !!page.record && !archive.comparisonVisible
                onClicked: archive.comparisonVisible = true
            }
            ActionButton { text: "刷新"; compact: true; onClicked: archive.loadExperiments() }
            ActionButton { text: "编辑与锁定"; compact: true; enabled: !!page.record; onClicked: edit.edit(page.record) }
            ActionButton { text: "导出数据"; compact: true; enabled: !!page.record; onClicked: archive.exportExperiment() }
            ActionButton {
                text: "删除实验"
                compact: true
                danger: true
                enabled: !!page.record && !page.record.locked
                ToolTip.visible: tip.hovered && !!page.record && page.record.locked
                ToolTip.text: "先通过编辑解除锁定"
                HoverHandler { id: tip; enabled: true }
                onClicked: archive.removeExperiment()
            }
        }

        // Empty state card
        Rectangle {
            color: skin.surface
            border.color: skin.stroke; radius: 12
            Layout.fillHeight: true; Layout.fillWidth: true
            visible: !page.record
            ColumnLayout {
                anchors.centerIn: parent
                spacing: 12
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: "还没有实验记录"; font.pixelSize: 17; color: skin.text; font.weight: Font.DemiBold
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: "在历史数据页查询一个已结束的时段，点击「存为实验」即可归档并对比。"
                    font.pixelSize: 13; color: skin.muted
                }
                ActionButton {
                    Layout.alignment: Qt.AlignHCenter
                    primary: true; text: "前往历史数据"; onClicked: station.go(2)
                }
            }
        }

        // Experiment list card
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: skin.surface
            border.color: skin.stroke; radius: 11
            visible: !!page.record
            clip: true

            ColumnLayout {
                anchors.fill: parent
                spacing: 0

                // Subtle column header bar (mirrors delegate columns)
                Rectangle {
                    visible: page.height >= 175
                    Layout.fillWidth: true
                    implicitHeight: 30
                    color: skin.inset
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 16; anchors.rightMargin: 13
                        spacing: 10
                        Text {
                            Layout.preferredWidth: 21
                            text: "#"
                            horizontalAlignment: Text.AlignHCenter
                            color: skin.muted; font.pixelSize: 11; font.family: "Consolas"; font.weight: Font.DemiBold
                        }
                        Text {
                            Layout.fillWidth: true; Layout.minimumWidth: 80
                            text: "实验名称"
                            color: skin.muted; font.pixelSize: 11; font.weight: Font.DemiBold
                        }
                        Text {
                            visible: page.width >= 780
                            Layout.preferredWidth: Math.min(168, page.width * 0.15)
                            text: "设备"
                            color: skin.muted; font.pixelSize: 11; font.weight: Font.DemiBold
                        }
                        Text {
                            visible: page.width >= 575
                            Layout.preferredWidth: page.width < 950 ? 176 : 303
                            text: "采样时段（本地时间）"
                            color: skin.muted; font.pixelSize: 11; font.weight: Font.DemiBold
                        }
                        Text {
                            visible: page.width >= 505
                            Layout.preferredWidth: 64
                            horizontalAlignment: Text.AlignHCenter
                            text: "保护状态"
                            color: skin.muted; font.pixelSize: 11; font.weight: Font.DemiBold
                        }
                        Text {
                            Layout.preferredWidth: 90
                            horizontalAlignment: Text.AlignHCenter
                            text: "对比操作"
                            color: skin.muted; font.pixelSize: 11; font.weight: Font.DemiBold
                        }
                    }
                    Rectangle {
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                        height: 1; color: skin.strokeSubtle
                    }
                }

                ListView {
                    id: list
                    objectName: "experiments"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.margins: 6
                    clip: true
                    spacing: 2
                    model: archive.records
                    currentIndex: archive.selectedRecord
                    onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                    ScrollBar.vertical: SlimScrollBar {}
                    delegate: Rectangle {
                        id: card
                        required property int index
                        required property var modelData
                        readonly property int order: page.members.indexOf(index)
                        readonly property bool current: index === archive.selectedRecord
                        height: page.height < 200 ? 32 : 39; width: list.width - (list.contentHeight > list.height ? 8 : 0); radius: 8
                        color: current ? skin.accentSoft : over.hovered ? skin.raised : "transparent"
                        border.width: current ? 1 : 0
                        border.color: skin.accentStroke

                        Item {
                            anchors.fill: parent
                            anchors.rightMargin: 100
                            HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: archive.selectRecord(card.index) }
                        }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10; anchors.rightMargin: 7
                            spacing: 10
                            Item {
                                implicitWidth: 21; implicitHeight: 21
                                Rectangle {
                                    anchors.fill: parent; radius: 6
                                    color: card.order >= 0 ? archive.comparisonColor(card.order) : skin.strokeSubtle
                                    visible: card.order >= 0
                                    Text {
                                        anchors.centerIn: parent; text: card.order + 1
                                        color: "#0c1826"; font.pixelSize: 12; font.weight: Font.Bold
                                    }
                                }
                            }
                            Text {
                                Layout.fillWidth: true; Layout.minimumWidth: 80
                                font.pixelSize: 13; font.weight: Font.DemiBold
                                text: card.modelData.title; textFormat: Text.PlainText
                                color: card.current ? skin.accent : skin.text
                                elide: Text.ElideRight
                                ToolTip.visible: truncated && over.hovered
                                ToolTip.delay: 500; ToolTip.text: text
                            }
                            Text {
                                visible: page.width >= 780
                                Layout.preferredWidth: Math.min(168, page.width * 0.15)
                                text: card.modelData.device; textFormat: Text.PlainText
                                font.pixelSize: 12; color: skin.textSecondary; elide: Text.ElideRight
                            }
                            Text {
                                visible: page.width >= 575
                                Layout.preferredWidth: page.width < 950 ? 176 : 303
                                readonly property string period: card.modelData.period
                                text: page.width < 950 ? period.slice(0, 23) :
                                      period.slice(0, 10) === period.slice(-23, -13) ?
                                          period.slice(0, 23) + "  →  " + period.slice(-12) : period; font.pixelSize: 12; font.family: "Consolas"
                                color: skin.muted; elide: Text.ElideRight
                                ToolTip.visible: (truncated || period !== text) && periodHover.hovered
                                ToolTip.delay: 500; ToolTip.text: period
                                HoverHandler { id: periodHover }
                            }
                            Rectangle {
                                visible: page.width >= 505
                                implicitHeight: 22; radius: 11
                                Layout.preferredWidth: 64
                                color: card.modelData.locked ? skin.goodSoft : skin.inset
                                border.color: card.modelData.locked ? skin.goodStroke : skin.strokeSubtle
                                RowLayout {
                                    anchors.centerIn: parent
                                    spacing: 4
                                    Rectangle {
                                        implicitWidth: 5; implicitHeight: 5; radius: 2.5
                                        color: card.modelData.locked ? skin.good : skin.muted
                                    }
                                    Text {
                                        text: card.modelData.locked ? "已锁定" : "未锁定"
                                        color: card.modelData.locked ? skin.good : skin.muted
                                        font.pixelSize: 11; font.weight: Font.Medium
                                    }
                                }
                            }
                            Item {
                                implicitWidth: 90; implicitHeight: 28
                                Rectangle {
                                    visible: card.current
                                    anchors.centerIn: parent
                                    width: curBadgeText.implicitWidth + 16
                                    height: 22; radius: 11
                                    color: skin.surface
                                    border.color: skin.accentStroke
                                    Text {
                                        id: curBadgeText
                                        anchors.centerIn: parent
                                        text: "当前实验"
                                        color: skin.accent; font.pixelSize: 11; font.weight: Font.DemiBold
                                    }
                                }
                                ActionButton {
                                    objectName: "compareRecord" + card.index
                                    visible: !card.current
                                    anchors.fill: parent
                                    compact: true
                                    text: card.order > 0 ? "移出对比" : "＋ 对比"
                                    onClicked: archive.toggleComparison(card.index)
                                }
                            }
                        }
                    }
                }
            }
        }

        // Metadata info strip
        Rectangle {
            visible: !!page.record && page.height >= 170
            Layout.fillWidth: true
            implicitHeight: 32; radius: 8
            color: skin.inset
            border.color: skin.strokeSubtle
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12; anchors.rightMargin: 12
                spacing: 8
                Rectangle { implicitWidth: 6; implicitHeight: 6; radius: 3; color: skin.accent }
                Text {
                    Layout.fillWidth: true
                    text: page.record ? "备注   " + (page.record.notes || "暂无备注") + "    ·    " + page.record.period : ""
                    textFormat: Text.PlainText
                    font.pixelSize: 12; color: skin.textSecondary
                    elide: Text.ElideRight; maximumLineCount: 1
                    HoverHandler { id: noteHover }
                    ToolTip.visible: noteHover.hovered && truncated
                    ToolTip.delay: 500; ToolTip.text: text
                }
            }
        }

    }
}
