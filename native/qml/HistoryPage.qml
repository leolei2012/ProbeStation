import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    objectName: "historyPage"
    Theme { id: skin }
    property bool ready: false
    property bool pickingEnd: false
    readonly property var presetMinutes: [15, 60, 360, 1440]
    function activate() {
        if (visible && ready && station.selected > 0)
            archive.openHistory()
    }
    Component.onCompleted: { ready = true; activate() }
    onVisibleChanged: activate()
    Connections {
        target: archive
        function onExperimentSaved() { station.go(3) }
    }

    TimePicker {
        id: clockPicker
        onPicked: value => {
            if (page.pickingEnd) archive.editRange(archive.beginText, value)
            else archive.editRange(value, archive.endText)
            archive.query()
        }
    }
    ArchiveDialog { id: saveDialog }

    OverlayPointPicker {
        id: overlayPicker
        points: visible ? archive.pointOptions : []
        selection: archive.selectedFields
        hint: "勾选后同步更新曲线和采样明细"
        onSelectionEdited: indices => archive.setSelectedFields(indices)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        // Unified Query & Controls Card
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: controlsCol.implicitHeight + 20
            radius: 11
            color: skin.surface
            border.color: skin.stroke

            ColumnLayout {
                id: controlsCol
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 10 }
                spacing: 9

                GridLayout {
                    Layout.fillWidth: true
                    columns: page.width < 744 ? 1 : 2
                    columnSpacing: 7; rowSpacing: 7
                    RowLayout {
                        Layout.fillWidth: page.width < 744
                        spacing: 7
                        Text { visible: page.width > 570; text: "本地时间"; color: skin.muted; font.pixelSize: 12; font.weight: Font.Medium }
                        TextBox {
                            id: beginField
                            objectName: "historyBegin"
                            Layout.preferredWidth: 190
                            Layout.minimumWidth: 80
                            Layout.fillWidth: page.width < 744
                            font.family: "Consolas"
                            text: archive.beginText
                            placeholderText: "YYYY-MM-DD HH:mm:ss"
                            onTextEdited: archive.editRange(text, endField.text)
                            onAccepted: archive.query()
                        }
                        Rectangle {
                            implicitWidth: 32; implicitHeight: 32; radius: 8
                            color: calBeginHover.hovered ? skin.raised : skin.surface
                            border.color: calBeginHover.hovered ? (skin.dark ? "#464a54" : "#c5cedb") : skin.stroke
                            Canvas {
                                anchors.centerIn: parent; width: 14; height: 14
                                property color ink: calBeginHover.hovered ? skin.accent : skin.muted
                                onInkChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d"); ctx.reset()
                                    ctx.strokeStyle = ink; ctx.lineWidth = 1.3; ctx.lineCap = "round"; ctx.lineJoin = "round"
                                    ctx.beginPath()
                                    ctx.roundedRect(1.5, 3, 11, 9.5, 1.8, 1.8)
                                    ctx.moveTo(1.5, 6.2); ctx.lineTo(12.5, 6.2)
                                    ctx.moveTo(4.5, 1.5); ctx.lineTo(4.5, 3.8)
                                    ctx.moveTo(9.5, 1.5); ctx.lineTo(9.5, 3.8)
                                    ctx.stroke()
                                }
                            }
                            HoverHandler { id: calBeginHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: { page.pickingEnd = false; clockPicker.choose(archive.beginText) } }
                            ToolTip.visible: calBeginHover.hovered; ToolTip.delay: 400; ToolTip.text: "选择开始时间"
                        }
                        Text { text: "至"; color: skin.muted; font.pixelSize: 12 }
                        TextBox {
                            id: endField
                            objectName: "historyEnd"
                            Layout.preferredWidth: 190
                            Layout.minimumWidth: 80
                            Layout.fillWidth: page.width < 744
                            font.family: "Consolas"
                            text: archive.endText
                            placeholderText: "YYYY-MM-DD HH:mm:ss"
                            onTextEdited: archive.editRange(beginField.text, text)
                            onAccepted: archive.query()
                        }
                        Rectangle {
                            implicitWidth: 32; implicitHeight: 32; radius: 8
                            color: calEndHover.hovered ? skin.raised : skin.surface
                            border.color: calEndHover.hovered ? (skin.dark ? "#464a54" : "#c5cedb") : skin.stroke
                            Canvas {
                                anchors.centerIn: parent; width: 14; height: 14
                                property color ink: calEndHover.hovered ? skin.accent : skin.muted
                                onInkChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d"); ctx.reset()
                                    ctx.strokeStyle = ink; ctx.lineWidth = 1.3; ctx.lineCap = "round"; ctx.lineJoin = "round"
                                    ctx.beginPath()
                                    ctx.roundedRect(1.5, 3, 11, 9.5, 1.8, 1.8)
                                    ctx.moveTo(1.5, 6.2); ctx.lineTo(12.5, 6.2)
                                    ctx.moveTo(4.5, 1.5); ctx.lineTo(4.5, 3.8)
                                    ctx.moveTo(9.5, 1.5); ctx.lineTo(9.5, 3.8)
                                    ctx.stroke()
                                }
                            }
                            HoverHandler { id: calEndHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: { page.pickingEnd = true; clockPicker.choose(archive.endText) } }
                            ToolTip.visible: calEndHover.hovered; ToolTip.delay: 400; ToolTip.text: "选择结束时间"
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 7
                        ChoiceBox {
                            Layout.preferredWidth: 104
                            model: ["近 15 分钟", "近 1 小时", "近 6 小时", "近 24 小时"]
                            currentIndex: page.presetMinutes.indexOf(archive.preset)
                            displayText: currentIndex >= 0 ? currentText : "自定义"
                            onActivated: index => archive.recent(page.presetMinutes[index])
                        }
                        ActionButton {
                            objectName: "historyQuery"
                            text: archive.querying ? "查询中…" : "查询"
                            primary: true
                            enabled: !archive.querying
                            horizontalPadding: 16
                            onClicked: archive.query()
                        }
                        Item { Layout.fillWidth: true }
                        Rectangle {
                            visible: archive.summary.length > 0 && (page.width > 860 || (page.width < 744 && page.width > 440))
                            implicitHeight: 24; radius: 12
                            implicitWidth: Math.min(sumText.implicitWidth + 16, Math.max(0, page.width - (page.width < 744 ? 242 : 760)))
                            clip: true
                            color: skin.inset
                            border.color: skin.strokeSubtle
                            Text {
                                id: sumText
                                anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8
                                verticalAlignment: Text.AlignVCenter
                                text: archive.summary
                                font.pixelSize: 11; font.family: "Consolas"; color: skin.textSecondary
                                elide: Text.ElideRight
                            }
                        }
                    }
                }

                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: skin.strokeSubtle }

                GridLayout {
                    Layout.fillWidth: true
                    columns: page.width < 620 ? 1 : 2
                    columnSpacing: 7; rowSpacing: 7
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 7
                        ActionButton {
                            objectName: "overlay"
                            text: "选择点位  " + archive.selectedFields.length + " / " + archive.fields.length
                            enabled: archive.fields.length > 0
                            primary: enabled && !archive.selectedFields.length
                            onClicked: overlayPicker.open()
                        }
                        ArchiveCheck {
                            objectName: "historyRaw"
                            text: "原始值"; compact: true
                            checked: archive.raw
                            onToggled: archive.setRaw(checked)
                        }
                        Item { Layout.fillWidth: true }
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignRight
                        spacing: 7
                        Rectangle { visible: page.width >= 620; implicitWidth: 1; implicitHeight: 18; color: skin.strokeSubtle }
                        ActionButton { text: "存为实验"; compact: true; enabled: archive.validRange && archive.fields.length > 0; onClicked: saveDialog.edit(null) }
                        ActionButton { text: "批量导出"; compact: true; enabled: archive.validRange; onClicked: station.action("batchExport") }
                        ActionButton { text: "导出全部"; compact: true; enabled: archive.validRange; onClicked: archive.exportRange() }
                    }
                }
            }
        }

        SampleTable {
            id: sampleTable
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 100
        }

        // Footer hint strip (matches ExperimentPage metadata bar)
        Rectangle {
            Layout.fillWidth: true
            visible: archive.hasData && page.height >= 220
            implicitHeight: 28
            radius: 8
            color: skin.inset
            border.color: skin.strokeSubtle
            RowLayout {
                anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
                spacing: 7
                Rectangle {
                    implicitWidth: 6; implicitHeight: 6; radius: 3
                    color: sampleTable.hasSelection ? skin.accent : skin.muted
                }
                Text {
                    Layout.fillWidth: true
                    text: sampleTable.hint
                    font.pixelSize: 11; color: sampleTable.hasSelection ? skin.textSecondary : skin.muted
                    elide: Text.ElideRight
                }
            }
        }
    }
}
