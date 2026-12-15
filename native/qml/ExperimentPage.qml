import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ProbeStation 1.0

Item {
    id: page
    objectName: "experimentPage"
    Theme { id: skin }
    property bool ready: false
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
        spacing: 10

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
            Item { Layout.fillWidth: true }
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
            Layout.preferredHeight: Math.min(186, Math.max(92, page.height * 0.24))
            color: skin.surface
            border.color: skin.stroke; radius: 11
            visible: !!page.record
            clip: true
            ListView {
                id: list
                objectName: "experiments"
                anchors.fill: parent; anchors.margins: 6
                clip: true
                spacing: 4
                model: archive.records
                currentIndex: archive.selectedRecord
                onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                ScrollBar.vertical: SlimScrollBar {}
                delegate: Rectangle {
                    id: card
                    required property int index
                    required property var modelData
                    readonly property bool current: ListView.isCurrentItem
                    height: 44; width: list.width - 8; radius: 8
                    color: current ? skin.accentSoft : over.hovered ? skin.raised : "transparent"
                    border.width: current ? 1 : 0
                    border.color: skin.accentStroke

                    // Left active indicator
                    Rectangle {
                        visible: card.current
                        x: 4; anchors.verticalCenter: parent.verticalCenter
                        width: 3; height: 20; radius: 1.5
                        color: skin.accent
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14; anchors.rightMargin: 12
                        spacing: 12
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
                            Layout.preferredWidth: Math.min(186, page.width * 0.18)
                            text: card.modelData.device; textFormat: Text.PlainText
                            font.pixelSize: 12; color: skin.textSecondary; elide: Text.ElideRight
                        }
                        Text {
                            Layout.preferredWidth: page.width < 840 ? 170 : 350
                            text: card.modelData.period; font.pixelSize: 12; font.family: "Consolas"
                            color: skin.muted; elide: Text.ElideRight
                            ToolTip.visible: truncated && over.hovered
                            ToolTip.delay: 500; ToolTip.text: text
                        }
                        Rectangle {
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
                    }
                    HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: archive.selectRecord(card.index) }
                }
            }
        }

        // Metadata info strip
        Rectangle {
            visible: !!page.record
            Layout.fillWidth: true
            implicitHeight: 34; radius: 8
            color: skin.inset
            border.color: skin.strokeSubtle
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12; anchors.rightMargin: 12
                spacing: 8
                Rectangle { implicitWidth: 6; implicitHeight: 6; radius: 3; color: skin.accent }
                Text {
                    Layout.fillWidth: true
                    text: page.record ? page.record.period + "   ·   " + (page.record.notes || "暂无备注") : ""
                    textFormat: Text.PlainText
                    font.pixelSize: 12; color: skin.textSecondary
                    elide: Text.ElideRight; maximumLineCount: 1
                    HoverHandler { id: noteHover }
                    ToolTip.visible: noteHover.hovered && truncated
                    ToolTip.delay: 500; ToolTip.text: text
                }
            }
        }

        // Comparison selector bar
        RowLayout {
            visible: !!page.record
            Layout.fillWidth: true
            spacing: 8
            ChoiceBox {
                Layout.fillWidth: true; Layout.preferredWidth: 1
                model: archive.primaryFields
                currentIndex: archive.primaryIndex
                enabled: count > 0
                onActivated: index => archive.selectSignal(false, index)
                ToolTip.visible: hovered; ToolTip.text: currentText; ToolTip.delay: 450
            }
            ChoiceBox {
                Layout.fillWidth: true; Layout.preferredWidth: 1
                model: archive.comparisons
                currentIndex: archive.comparison
                onActivated: index => archive.compareWith(index)
                ToolTip.visible: hovered; ToolTip.text: currentText; ToolTip.delay: 450
            }
            ChoiceBox {
                Layout.fillWidth: true; Layout.preferredWidth: 1
                visible: archive.comparison > 0
                model: archive.secondaryFields
                currentIndex: archive.secondaryIndex
                enabled: count > 0
                onActivated: index => archive.selectSignal(true, index)
                ToolTip.visible: hovered; ToolTip.text: currentText; ToolTip.delay: 450
            }
        }

        // Comparison Plot card
        Rectangle {
            visible: !!page.record
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: skin.surface; radius: 11; border.color: skin.stroke
            clip: true

            ColumnLayout {
                anchors.fill: parent
                spacing: 0

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 34
                    color: skin.inset
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12; anchors.rightMargin: 8
                        spacing: 8
                        Rectangle { implicitWidth: 7; implicitHeight: 7; radius: 3.5; color: !archive.comparisonStatus ? skin.accent : skin.muted }
                        Text { text: "实验经过时间曲线"; color: skin.text; font.pixelSize: 12; font.weight: Font.DemiBold }
                        Item { Layout.fillWidth: true }
                        Text {
                            visible: page.width > 900
                            text: "横轴为实验经过时间 · 滚轮缩放 · 拖动平移 · 双击复位"
                            color: skin.muted; font.pixelSize: 11
                        }
                        CurveControls { targetPlot: chart }
                    }
                    Rectangle {
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                        height: 1; color: skin.strokeSubtle
                    }
                }

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Plot {
                        id: chart
                        objectName: "comparisonPlot"
                        anchors.fill: parent; anchors.margins: 4
                        visible: !archive.comparisonStatus
                        Component.onCompleted: archive.attachComparison(this)
                    }
                    Text {
                        anchors.centerIn: parent
                        text: archive.comparisonStatus
                        font.pixelSize: 13; color: skin.muted
                    }
                    TapHandler { onDoubleTapped: chart.resetView() }
                }
            }
        }

        Text {
            visible: !!page.record
            text: "横轴显示实验经过时间，叠加对比时请选择相同单位的物理量；双击曲线可快速复位缩放。"
            font.pixelSize: 11; color: skin.muted
        }
    }
}
