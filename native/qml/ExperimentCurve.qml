import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ProbeStation 1.0

Rectangle {
    id: pane
    objectName: "experimentCurves"
    Theme { id: skin }
    color: skin.bg
    readonly property var members: archive.comparedRecords
    readonly property int total: members.length
    readonly property int charts: archive.comparisonPlots.length
    readonly property bool shifted: archive.offsets.some(v => v !== 0)
    readonly property bool compact: width < 740
    readonly property bool narrow: width < 545
    property bool adjusting: false
    property bool picking: false
    property bool outside: false
    property int target: 0
    readonly property real shift: archive.offsets[target] || 0
    readonly property color ink: archive.comparisonColor(target)
    function updateTarget(index) {
        target = index
        picking = false
        outside = false
    }
    onAdjustingChanged: updateTarget(target)
    onVisibleChanged: if (!visible) adjusting = false
    Connections {
        target: archive
        function onComparisonSelectionChanged() {
            pane.adjusting = false
            pane.updateTarget(pane.total > 1 ? 1 : 0)
        }
        function onAlignmentChanged() {
            if (archive.timeAlignment === 2) pane.adjusting = false
            pane.outside = false
        }
    }
    OverlayPointPicker {
        id: picker
        prefix: "experiment"
        showCoverage: true
        title: pane.width < 520 ? "选点" : "选择点位"
        points: visible ? archive.comparisonPoints : []
        selection: archive.selectedComparisonFields
        hint: "每个点位一张图，按编号和颜色区分实验"
        onSelectionEdited: indices => archive.setComparisonFields(indices)
    }

    // Tinted framed backdrop behind manualPair row (keeps pairRow a direct ColumnLayout child)
    Rectangle {
        visible: archive.manualPair
        x: mainCol.x + pairRow.x - 8
        y: mainCol.y + pairRow.y - 3
        width: pairRow.width + 16
        height: pairRow.height + 6
        radius: 8
        color: skin.inset
        border.color: skin.strokeSubtle
    }

    // Accented framed backdrop behind adjustRow (keeps adjustRow a direct ColumnLayout child)
    Rectangle {
        visible: pane.adjusting
        x: mainCol.x + adjustRow.x - 8
        y: mainCol.y + adjustRow.y - 3
        width: adjustRow.width + 16
        height: adjustRow.height + 6
        radius: 8
        color: skin.dark ? "#1b2434" : "#eef4fe"
        border.color: skin.accentStroke
    }

    ColumnLayout {
        id: mainCol
        anchors.fill: parent
        anchors.leftMargin: 12; anchors.rightMargin: 12; anchors.bottomMargin: 8
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            ActionButton {
                objectName: "pickExperimentPoints"
                primary: true; compact: true
                visible: !archive.manualPair
                enabled: archive.comparisonPoints.length > 0
                text: "选择点位" + (archive.selectedComparisonFields.length ? " · " + archive.selectedComparisonFields.length : "")
                onClicked: picker.open()
            }
            ActionButton {
                objectName: "pairExperiments"
                visible: pane.total === 2
                enabled: archive.primaryIndex >= 0
                horizontalPadding: pane.narrow ? 5 : 10
                compact: true; checked: archive.manualPair
                text: archive.manualPair ? "返回同点位" : "分别选点"
                ToolTip.visible: hovered; ToolTip.delay: 300
                ToolTip.text: "两次实验的点位标识不同时，可以分别选择同单位的点位"
                onClicked: archive.setManualPair(!archive.manualPair)
            }
            Text {
                visible: !pane.compact
                text: "时间对齐"
                Layout.leftMargin: 8
                font.pixelSize: 12; color: skin.muted
            }
            ChoiceBox {
                objectName: "compareAlignment"
                implicitHeight: 28
                Layout.preferredWidth: pane.narrow ? 88 : pane.compact ? 99 : 118
                model: ["起点对齐", "终点对齐", "本地时间"]
                currentIndex: archive.timeAlignment
                onActivated: index => archive.timeAlignment = index
                ToolTip.visible: hovered; ToolTip.delay: 350
                ToolTip.text: currentIndex === 0 ? "实验开始为 0，向右为经过时间" :
                              currentIndex === 1 ? "实验结束为 0，负值表示距结束还有多久" :
                              "按系统时区显示真实时间，忽略所有相对偏移"
            }
            ActionButton {
                objectName: "adjustExperiment"
                compact: true; checked: pane.adjusting || pane.shifted
                visible: archive.timeAlignment !== 2
                text: pane.adjusting ? "完成调整" : pane.shifted ? "已调整" : "调整位置"
                onClicked: pane.adjusting = !pane.adjusting
            }
            Text {
                Layout.fillWidth: true; Layout.minimumWidth: 0
                horizontalAlignment: Text.AlignRight; elide: Text.ElideRight
                text: pane.width < (plots.overflow ? 820 : 660) ? "" :
                      pane.total + " 次实验   ·   " + archive.comparisonCurveCount + " 条曲线"
                color: skin.muted; font.pixelSize: 12
            }
            RowLayout {
                visible: plots.overflow && (pane.width > 650 || pane.total !== 2 && pane.width > 530)
                spacing: 4
                readonly property int firstRow: Math.round(plots.contentY / (plots.cardHeight + plots.spacing))
                ActionButton {
                    id: prevChartBtn
                    compact: true
                    implicitWidth: 28; horizontalPadding: 0
                    enabled: !plots.atYBeginning
                    Accessible.name: "上一张图"
                    onClicked: plots.positionViewAtIndex(Math.max(0, parent.firstRow - 1), ListView.Beginning)
                    contentItem: Item {
                        Canvas {
                            anchors.centerIn: parent; width: 12; height: 12
                            property color ink: prevChartBtn.hovered ? skin.text : skin.muted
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
                    text: (parent.firstRow + 1) + (plots.perScreen > 1 ? "–" +
                        Math.min(plots.count, parent.firstRow + plots.perScreen) : "") + " / " + plots.count
                    color: skin.textSecondary; font.pixelSize: 12; font.family: "Consolas"
                }
                ActionButton {
                    id: nextChartBtn
                    compact: true
                    implicitWidth: 28; horizontalPadding: 0
                    enabled: !plots.atYEnd
                    Accessible.name: "下一张图"
                    onClicked: plots.positionViewAtIndex(Math.min(plots.count - 1, parent.firstRow + 1), ListView.Beginning)
                    contentItem: Item {
                        Canvas {
                            anchors.centerIn: parent; width: 12; height: 12
                            property color ink: nextChartBtn.hovered ? skin.text : skin.muted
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
            ActionButton {
                objectName: "clearComparison"
                visible: pane.total > 1
                text: pane.narrow ? "退出" : "退出对比"
                horizontalPadding: pane.narrow ? 5 : 10
                compact: true
                onClicked: archive.clearComparisons()
            }
        }

        RowLayout {
            id: pairRow
            visible: archive.manualPair
            Layout.fillWidth: true
            Layout.leftMargin: 8; Layout.rightMargin: 8
            Layout.topMargin: 2; Layout.bottomMargin: 2
            spacing: 10
            Repeater {
                model: 2
                RowLayout {
                    id: pairItem
                    required property int index
                    Layout.fillWidth: true; Layout.preferredWidth: 1
                    spacing: 6
                    Rectangle {
                        implicitWidth: 18; implicitHeight: 18; radius: 5
                        color: archive.comparisonColor(pairItem.index)
                        Text {
                            anchors.centerIn: parent
                            text: pairItem.index + 1
                            color: "#0c1826"; font.pixelSize: 11; font.weight: Font.Bold
                        }
                    }
                    Text {
                        text: "实验 " + (pairItem.index + 1)
                        color: skin.textSecondary
                        font.pixelSize: 12; font.weight: Font.Medium
                    }
                    ChoiceBox {
                        Layout.fillWidth: true; Layout.minimumWidth: 60; Layout.preferredWidth: 1
                        implicitHeight: 28
                        readonly property bool other: pairItem.index === 1
                        readonly property int choice: other ? archive.secondaryIndex : archive.primaryIndex
                        model: other ? archive.secondaryFields : archive.primaryFields
                        onModelChanged: Qt.callLater(restoreChoice)
                        function restoreChoice() { currentIndex = Qt.binding(() => choice) }
                        enabled: count > 0
                        displayText: model[choice] || (count ? "选择同单位点位" : "无同单位点位")
                        onActivated: i => archive.selectSignal(other, i)
                        ToolTip.visible: hovered; ToolTip.text: currentText; ToolTip.delay: 350
                    }
                }
            }
        }

        RowLayout {
            id: adjustRow
            visible: pane.adjusting
            Layout.fillWidth: true
            Layout.leftMargin: 8; Layout.rightMargin: 8
            Layout.topMargin: 3; Layout.bottomMargin: 3
            spacing: 5
            Rectangle { implicitWidth: 8; implicitHeight: 8; radius: 4; color: pane.ink }
            ChoiceBox {
                objectName: "shiftTarget"
                Layout.fillWidth: true; Layout.minimumWidth: 55; Layout.maximumWidth: 350; Layout.preferredWidth: 180
                implicitHeight: 28
                model: pane.members.map((row, i) => (i + 1) + " · " + (archive.records[row]?.title || ""))
                // ComboBox resets its index to zero when the list is replaced.
                // Use the selected experiment for both the caption and the adjustment.
                displayText: model[pane.target] || ""
                onModelChanged: Qt.callLater(restoreTarget)
                function restoreTarget() { currentIndex = Qt.binding(() => pane.target) }
                onActivated: index => pane.updateTarget(index)
                ToolTip.visible: hovered; ToolTip.text: currentText; ToolTip.delay: 350
            }
            ActionButton {
                visible: !pane.compact
                text: "−1 s"; compact: true
                onClicked: archive.setOffset(pane.target, pane.shift - 1000)
            }
            TextBox {
                id: offsetInput
                objectName: "shiftSeconds"
                implicitHeight: 28
                Layout.preferredWidth: pane.compact ? 75 : 99
                font.family: "Consolas"
                horizontalAlignment: TextInput.AlignRight
                validator: RegularExpressionValidator { regularExpression: /[+-]?[0-9]{1,10}(\.[0-9]{1,3})?/ }
                text: (pane.shift > 0 ? "+" : "") + (pane.shift / 1000).toFixed(3)
                onEditingFinished: {
                    if (acceptableInput) archive.setOffset(pane.target, Number(text) * 1000)
                    text = Qt.binding(() => (pane.shift > 0 ? "+" : "") + (pane.shift / 1000).toFixed(3))
                }
                ToolTip.visible: hovered; ToolTip.text: "输入偏移秒数，正值右移，负值左移"
            }
            Text { text: "秒"; color: skin.muted; font.pixelSize: 12 }
            ActionButton {
                visible: !pane.compact
                text: "+1 s"; compact: true
                onClicked: archive.setOffset(pane.target, pane.shift + 1000)
            }
            ActionButton {
                objectName: "pickZero"
                compact: true; checked: pane.picking
                text: pane.picking ? "取消取点" : "点选零点"
                onClicked: { pane.picking = !pane.picking; pane.outside = false }
            }
            ActionButton {
                text: "复位"; compact: true; visible: !pane.narrow || pane.total === 1
                enabled: pane.shift !== 0
                onClicked: archive.setOffset(pane.target, 0)
            }
            ActionButton {
                text: "全部复位"; compact: true; visible: pane.total > 1
                enabled: pane.shifted
                onClicked: archive.resetOffsets()
            }
            Item { Layout.fillWidth: true; Layout.preferredWidth: 0 }
        }

        Item {
            Layout.fillWidth: true; Layout.fillHeight: true
            Layout.minimumHeight: 0
            Rectangle {
                visible: plots.count === 0
                anchors.fill: parent
                radius: 11
                color: skin.surface
                border.color: skin.stroke
                Canvas {
                    anchors.fill: parent
                    property color gridCol: skin.strokeSubtle
                    onGridColChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d"); ctx.reset()
                        ctx.strokeStyle = gridCol; ctx.lineWidth = 1
                        ctx.beginPath()
                        for (let r = 1; r <= 3; r++) {
                            const y = Math.round(height * r / 4) + 0.5
                            ctx.moveTo(16, y); ctx.lineTo(width - 16, y)
                        }
                        for (let c = 1; c <= 7; c++) {
                            const x = Math.round(width * c / 8) + 0.5
                            ctx.moveTo(x, 12); ctx.lineTo(x, height - 12)
                        }
                        ctx.stroke()
                    }
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 32, statusMsg.implicitWidth + 36)
                    height: statusMsg.implicitHeight + 20
                    radius: 10
                    color: skin.inset
                    border.color: skin.strokeSubtle
                    Text {
                        id: statusMsg
                        anchors.centerIn: parent
                        width: Math.min(implicitWidth, parent.width - 24)
                        text: archive.comparisonStatus
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        color: skin.muted; font.pixelSize: 13
                    }
                }
            }
            ListView {
                id: plots
                objectName: "comparisonGraphs"
                anchors.fill: parent
                model: archive.comparisonPlots
                clip: true
                spacing: 7
                boundsBehavior: Flickable.StopAtBounds
                readonly property int perScreen: Math.max(1, Math.min(count, Math.floor((height + spacing) / 186)))
                readonly property int cardHeight: Math.max(162, Math.floor((height + spacing) / perScreen) - spacing)
                readonly property bool overflow: count * (cardHeight + spacing) > height + spacing
                ScrollBar.vertical: SlimScrollBar {
                    policy: plots.overflow ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                    implicitWidth: 13; minimumSize: 0.08
                }
                delegate: Rectangle {
                    id: card
                    required property var modelData
                    required property int index
                    width: plots.width - (plots.overflow ? 13 : 0)
                    height: plots.cardHeight
                    radius: 11; color: skin.surface
                    border.color: pane.adjusting ? skin.accentStroke : skin.stroke
                    clip: true
                    Rectangle {
                        id: headingBar
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 1 }
                        height: 31
                        radius: 10
                        color: skin.inset
                        Rectangle {
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                            height: 10
                            color: parent.color
                        }
                        RowLayout {
                            id: heading
                            anchors { fill: parent; leftMargin: 12; rightMargin: 6 }
                            spacing: 8
                            Rectangle {
                                implicitWidth: 6; implicitHeight: 6; radius: 3
                                color: pane.adjusting ? pane.ink : skin.accent
                            }
                            Text {
                                Layout.maximumWidth: Math.max(85, card.width * 0.35)
                                text: card.modelData.title
                                textFormat: Text.PlainText; elide: Text.ElideRight
                                color: skin.text; font.pixelSize: 13; font.weight: Font.DemiBold
                                HoverHandler { id: titleHover }
                                ToolTip.visible: titleHover.hovered && truncated
                                ToolTip.text: text
                            }
                            Rectangle {
                                visible: card.width > 680 && !pane.adjusting && !!card.modelData.source
                                implicitHeight: 20; radius: 5
                                implicitWidth: srcLabel.implicitWidth + 10
                                color: skin.surface
                                border.color: skin.strokeSubtle
                                Text {
                                    id: srcLabel
                                    anchors.centerIn: parent
                                    text: card.modelData.source || ""
                                    font.family: "Consolas"; font.pixelSize: 11; color: skin.muted
                                }
                            }
                            Text {
                                Layout.fillWidth: true; Layout.minimumWidth: 0
                                text: pane.adjusting ? (pane.outside ? "超出该实验时段，请重新选点" :
                                          (pane.picking ? "点击事件位置，将实验 " : "左右拖动平移实验 ") +
                                          (pane.target + 1) + (pane.picking ? " 对齐到零点" : " 的全部点位")) :
                                      card.modelData.count < pane.total ? card.modelData.count + "/" + pane.total + " 次实验有同单位数据" : ""
                                elide: Text.ElideRight
                                color: pane.adjusting && !pane.outside ? skin.accent : skin.warn
                                font.pixelSize: 12
                            }
                            CurveControls { targetPlot: chart }
                        }
                    }
                    Rectangle {
                        id: headingRule
                        anchors { left: parent.left; right: parent.right; top: headingBar.bottom }
                        height: 1; color: skin.strokeSubtle
                    }
                    Plot {
                        id: chart
                        objectName: "comparisonPlot" + card.index
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; top: headingRule.bottom; margins: 3 }
                        Component.onCompleted: archive.attachComparison(this, card.index)
                        MouseArea {
                            id: mouse
                            anchors.fill: parent
                            enabled: pane.adjusting
                            preventStealing: true
                            cursorShape: pane.picking ? Qt.CrossCursor : Qt.SizeHorCursor
                            property real from: 0
                            property real initialX: 0
                            onPressed: event => {
                                from = chart.timeAt(event.x, event.y)
                                initialX = event.x
                                if (!isFinite(from)) event.accepted = false
                            }
                            onReleased: event => {
                                const x = chart.timeAt(event.x, event.y)
                                if (!isFinite(x)) return
                                if (pane.picking) {
                                    pane.outside = !archive.setZeroAt(pane.target, x)
                                    if (!pane.outside) pane.picking = false
                                } else if (Math.abs(initialX - event.x) > 2) {
                                    archive.setOffset(pane.target, pane.shift + x - from)
                                }
                            }
                            Rectangle {
                                visible: mouse.pressed
                                x: mouse.mouseX; width: 1; height: parent.height - 26
                                color: pane.ink
                            }
                            Rectangle {
                                visible: mouse.pressed && !pane.picking
                                x: Math.max(0, Math.min(parent.width - width, mouse.mouseX + 6))
                                y: 4
                                width: readout.implicitWidth + 14; height: 24
                                radius: 6; color: skin.raised; border.color: pane.ink
                                Text {
                                    id: readout
                                    anchors.centerIn: parent
                                    color: skin.text; font.pixelSize: 12; font.family: "Consolas"; font.weight: Font.DemiBold
                                    text: parent.visible ? ((chart.timeAt(mouse.mouseX, mouse.mouseY) - mouse.from) / 1000).toFixed(3) + " s" : ""
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
