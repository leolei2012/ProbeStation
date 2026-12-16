import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    objectName: "livePage"
    Theme { id: skin }
    property string menuKey: ""
    property bool menuWritable: false
    property bool menuPlotted: false
    readonly property int columnGap: width < 690 ? 6 : 10
    function columnWidth(small, medium, large) {
        return width < 690 ? small : width < 880 ? medium : large
    }
    readonly property var cols: [
        { label: "点位", fill: true, align: Text.AlignLeft, padLeft: 0 },
        { label: "地址 HEX", width: columnWidth(60, 78, 96), align: Text.AlignLeft, padLeft: 0 },
        { label: "类型", width: columnWidth(56, 64, 78), align: Text.AlignLeft, padLeft: 0 },
        { label: "原始值", width: columnWidth(64, 84, 108), align: Text.AlignRight, padLeft: 0 },
        { label: "物理值", width: columnWidth(80, 104, 134), align: Text.AlignRight, padLeft: 0 },
        { label: "告警", width: columnWidth(60, 80, 104), align: Text.AlignLeft, padLeft: 14 },
        { label: "操作", width: columnWidth(50, 68, 68), align: Text.AlignHCenter, padLeft: 0 }
    ]

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        // Top toolbar
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            TextBox {
                id: search
                objectName: "pointSearch"
                searchable: true
                Layout.fillWidth: true
                Layout.maximumWidth: 330
                placeholderText: "搜索点位名称、地址或分组…"
                text: liveData.filterText
                onTextEdited: liveData.filterText = text
            }
            ActionButton {
                objectName: "onlyAlarms"
                text: liveData.alarmCount > 0 ? "仅告警 (" + liveData.alarmCount + ")" : "仅告警"
                checkable: true
                danger: true
                checked: liveData.onlyAlarms
                onToggled: liveData.onlyAlarms = checked
            }
            ActionButton {
                objectName: "onlySelected"
                text: "仅已选"
                checkable: true
                checked: liveData.onlySelected
                onToggled: liveData.onlySelected = checked
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: "只显示已勾选实时曲线的点位"
            }
            Item { Layout.fillWidth: true }
            ActionButton {
                objectName: "managePoints"
                text: "管理点位"
                onClicked: station.managePoints("")
            }
            ActionButton {
                objectName: "foldAll"
                text: liveData.allFolded ? "展开分组" : "折叠分组"
                onClicked: liveData.foldAll(!liveData.allFolded)
            }
        }

        // The curve and diagnostics have independent docks beside the project rail.
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: skin.surface
            border.color: skin.stroke
            radius: 11
            clip: true

            ColumnLayout {
                anchors.fill: parent
                spacing: 0

                // Table column header
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 34
                    color: skin.inset
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 30 + page.columnGap; anchors.rightMargin: 16
                        spacing: page.columnGap
                        Repeater {
                            model: page.cols
                            delegate: Text {
                                required property var modelData
                                text: modelData.label
                                color: skin.muted
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                horizontalAlignment: modelData.align
                                leftPadding: modelData.padLeft || 0
                                Layout.fillWidth: !!modelData.fill
                                Layout.preferredWidth: modelData.fill ? 100 : modelData.width
                                elide: Text.ElideRight
                            }
                        }
                    }
                    Rectangle {
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                        height: 1; color: skin.strokeSubtle
                    }
                }

                ListView {
                    id: list
                    objectName: "readings"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: liveData
                    ScrollBar.vertical: SlimScrollBar {}
                    delegate: Rectangle {
                        id: row
                        required property int index
                        required property bool kindHeader
                        required property int groupIndex
                        required property string pointKey
                        required property string rowName
                        required property string groupDetail
                        required property string lastSample
                        required property bool folded
                        required property bool canPause
                        required property bool paused
                        required property bool enabledGroup
                        required property string pointAddress
                        required property string decimalAddress
                        required property string dataType
                        required property string rawText
                        required property string displayText
                        required property string alarmLabel
                        required property int warningCount
                        required property bool fresh
                        required property bool flash
                        required property int curveIndex
                        required property bool canWrite
                        readonly property bool plotted: curveIndex >= 0
                        readonly property bool alarmed: alarmLabel.length > 0
                        readonly property color traceColor: curveIndex >= 0 ? liveData.traceColor(curveIndex) : skin.accent
                        function openPointMenu(position) {
                            page.menuKey = pointKey
                            page.menuWritable = canWrite
                            page.menuPlotted = plotted
                            rowMenu.popup(position)
                        }
                        objectName: kindHeader ? "liveHeader" + groupIndex : "liveReading" + index
                        width: list.width
                        height: kindHeader ? 36 : 40
                        color: kindHeader ? (over.hovered ? skin.raised : skin.inset)
                             : alarmed ? (over.hovered ? (skin.dark ? "#3c2227" : "#fae0e2") : skin.badSoft)
                             : over.hovered ? skin.raised : skin.surface
                        opacity: kindHeader && !enabledGroup ? 0.58 : 1

                        // Left curve-color indicator strip on plotted rows
                        Rectangle {
                            visible: !row.kindHeader && row.plotted
                            anchors { left: parent.left; top: parent.top; bottom: parent.bottom; topMargin: 6; bottomMargin: 6 }
                            width: 3
                            radius: 1.5
                            color: row.traceColor
                        }

                        Rectangle {
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                            height: 1
                            color: skin.strokeSubtle
                        }

                        // Group Header Row
                        RowLayout {
                            visible: row.kindHeader
                            anchors.fill: parent
                            anchors.leftMargin: 14; anchors.rightMargin: 14
                            spacing: 8

                            Canvas {
                                Layout.preferredWidth: 12; Layout.preferredHeight: 12
                                property bool collapsed: row.folded
                                property color ink: skin.muted
                                onCollapsedChanged: requestPaint()
                                onInkChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.strokeStyle = ink
                                    ctx.lineWidth = 1.5
                                    ctx.lineCap = "round"
                                    ctx.lineJoin = "round"
                                    ctx.beginPath()
                                    if (collapsed) { ctx.moveTo(4, 2.5); ctx.lineTo(7.8, 6); ctx.lineTo(4, 9.5) }
                                    else { ctx.moveTo(2.5, 4); ctx.lineTo(6, 7.8); ctx.lineTo(9.5, 4) }
                                    ctx.stroke()
                                }
                            }

                            Rectangle {
                                implicitWidth: 6; implicitHeight: 6; radius: 3
                                color: row.warningCount > 0 ? skin.bad : row.fresh ? skin.good
                                       : row.canPause || row.paused ? skin.warn : skin.accent
                            }

                            Text {
                                text: row.rowName
                                textFormat: Text.PlainText
                                color: skin.text
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                Layout.maximumWidth: 260
                            }

                            Rectangle {
                                implicitHeight: 20; radius: 5
                                implicitWidth: metaText.implicitWidth + 12
                                color: skin.surface
                                border.color: skin.strokeSubtle
                                Text {
                                    id: metaText
                                    anchors.centerIn: parent
                                    text: row.groupDetail
                                    textFormat: Text.PlainText
                                    color: skin.muted
                                    font.pixelSize: 11
                                    font.family: "Consolas"
                                }
                            }

                            Rectangle {
                                visible: row.warningCount > 0
                                implicitHeight: 20; radius: 10
                                implicitWidth: grpAlarm.implicitWidth + 12
                                color: skin.badSoft
                                border.color: skin.badStroke
                                Text {
                                    id: grpAlarm
                                    anchors.centerIn: parent
                                    text: "告警 " + row.warningCount
                                    color: skin.bad; font.pixelSize: 11; font.weight: Font.DemiBold
                                }
                            }

                            Item { Layout.fillWidth: true }

                            Text {
                                objectName: "groupSampleTime" + row.index
                                text: row.lastSample === "—" ? "暂无采样" : (row.fresh ? "更新 " : "上次采样 ") + row.lastSample
                                color: !row.fresh && row.canPause && !row.paused ? skin.warn : skin.muted
                                font.pixelSize: 11
                                font.family: "Consolas"
                            }

                            ActionButton {
                                visible: row.canPause
                                text: row.paused ? "继续" : "暂停"
                                compact: true
                                implicitHeight: 24
                                horizontalPadding: 10
                                checked: row.paused
                                onClicked: liveData.pauseGroup(row.groupIndex, !row.paused)
                            }
                        }

                        // Subtle value-update pulse tint
                        Rectangle {
                            visible: !row.kindHeader
                            x: rawVal.x - 8
                            y: 6
                            width: physVal.x + physVal.width - rawVal.x + 16
                            height: row.height - 12
                            radius: 6
                            color: skin.accentSoft
                            opacity: row.flash ? 0.55 : 0
                            Behavior on opacity { NumberAnimation { duration: 420; easing.type: Easing.OutQuad } }
                        }

                        // Data Row
                        RowLayout {
                            visible: !row.kindHeader
                            anchors.fill: parent
                            anchors.leftMargin: 14; anchors.rightMargin: 16
                            spacing: page.columnGap

                            // Plot checkbox
                            Rectangle {
                                objectName: "liveCurveCheck" + row.index
                                Layout.preferredWidth: 16; Layout.preferredHeight: 16
                                radius: 5
                                color: row.plotted ? row.traceColor : skin.inset
                                border.width: row.plotted ? 0 : 1
                                border.color: over.hovered ? skin.accent : skin.stroke
                                Canvas {
                                    anchors.fill: parent
                                    visible: row.plotted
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
                                MouseArea {
                                    anchors.fill: parent
                                    anchors.margins: -8
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: liveData.toggleCurve(row.pointKey)
                                }
                            }

                            TextInput {
                                id: pointName
                                objectName: "livePointName" + row.index
                                Layout.fillWidth: true; Layout.preferredWidth: 100
                                readOnly: true
                                selectByMouse: true
                                activeFocusOnTab: false
                                clip: true
                                autoScroll: activeFocus
                                text: activeFocus ? row.rowName : nameMetrics.elidedText
                                color: skin.text; font.pixelSize: 13
                                font.weight: row.plotted ? Font.DemiBold : Font.Normal
                                selectionColor: skin.accent
                                selectedTextColor: skin.accentText
                                TextMetrics {
                                    id: nameMetrics
                                    font: pointName.font
                                    text: row.rowName
                                    elide: Text.ElideRight
                                    elideWidth: pointName.width
                                }
                                HoverHandler { cursorShape: Qt.IBeamCursor }
                                // The text input receives presses before its parent row. Observe taps
                                // here, leaving drag selection and keyboard shortcuts to TextInput.
                                TapHandler {
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onTapped: (point, button) => {
                                        if (button === Qt.RightButton)
                                            row.openPointMenu(pointName.mapToItem(page, point.position))
                                        else if (!pointName.selectedText.length)
                                            liveData.toggleCurve(row.pointKey)
                                    }
                                }
                            }

                            Text {
                                Layout.preferredWidth: page.cols[1].width
                                text: row.pointAddress
                                color: skin.muted; font.pixelSize: 12; font.family: "Consolas"
                                ToolTip.visible: over.hovered && row.decimalAddress.length > 0
                                ToolTip.delay: 500
                                ToolTip.text: "十进制地址: " + row.decimalAddress
                            }

                            Item {
                                Layout.preferredWidth: page.cols[2].width
                                Layout.preferredHeight: 22
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    height: 20; radius: 5
                                    width: Math.min(parent.width, typeLabel.implicitWidth + 10)
                                    color: skin.inset
                                    border.color: skin.strokeSubtle
                                    Text {
                                        id: typeLabel
                                        anchors.centerIn: parent
                                        width: parent.width - 6
                                        horizontalAlignment: Text.AlignHCenter
                                        text: row.dataType
                                        color: skin.muted; font.pixelSize: 11; font.family: "Consolas"
                                        elide: Text.ElideRight
                                    }
                                }
                            }

                            Text {
                                id: rawVal
                                Layout.preferredWidth: page.cols[3].width
                                text: row.rawText; textFormat: Text.PlainText
                                color: !row.fresh ? skin.muted : row.alarmed ? skin.bad : row.flash ? skin.accent : skin.textSecondary
                                font.pixelSize: 13; font.family: "Consolas"
                                horizontalAlignment: Text.AlignRight; elide: Text.ElideRight
                            }

                            Text {
                                id: physVal
                                Layout.preferredWidth: page.cols[4].width
                                text: row.displayText; textFormat: Text.PlainText
                                color: !row.fresh ? skin.muted : row.alarmed ? skin.bad : row.flash ? skin.accent : skin.text
                                font.pixelSize: 13; font.family: "Consolas"; font.weight: Font.DemiBold
                                horizontalAlignment: Text.AlignRight; elide: Text.ElideRight
                            }

                            Item {
                                Layout.preferredWidth: page.cols[5].width
                                Layout.preferredHeight: 22
                                Rectangle {
                                    visible: row.alarmed
                                    x: 14
                                    anchors.verticalCenter: parent.verticalCenter
                                    height: 20; radius: 10
                                    width: Math.min(parent.width - 14, alarmPillText.implicitWidth + 12)
                                    color: skin.badSoft
                                    border.color: skin.badStroke
                                    Text {
                                        id: alarmPillText
                                        anchors.centerIn: parent
                                        width: parent.width - 8
                                        text: row.alarmLabel; textFormat: Text.PlainText
                                        color: skin.bad; font.pixelSize: 11; font.weight: Font.DemiBold
                                        horizontalAlignment: Text.AlignHCenter
                                        elide: Text.ElideRight
                                    }
                                }
                            }

                            Item {
                                Layout.preferredWidth: page.cols[6].width
                                Layout.preferredHeight: 26
                                ActionButton {
                                    visible: row.canWrite
                                    anchors.centerIn: parent
                                    text: "写入"
                                    compact: true
                                    implicitHeight: 24
                                    horizontalPadding: 10
                                    onClicked: liveData.writePoint(row.pointKey)
                                }
                                Text {
                                    visible: !row.canWrite
                                    anchors.centerIn: parent
                                    text: "—"
                                    color: skin.muted; font.pixelSize: 12
                                }
                            }
                        }

                        HoverHandler { id: over; cursorShape: row.kindHeader ? Qt.PointingHandCursor : Qt.ArrowCursor }
                        TapHandler {
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onTapped: (point, button) => {
                                if (row.kindHeader) {
                                    if (button === Qt.LeftButton) liveData.fold(row.groupIndex)
                                } else if (!pointName.contains(pointName.mapFromItem(row, point.position))) {
                                    if (button === Qt.RightButton)
                                        row.openPointMenu(row.mapToItem(page, point.position))
                                    else
                                        liveData.toggleCurve(row.pointKey)
                                }
                            }
                        }
                    }
                }

                // Subtle table card footer hint
                Rectangle {
                    visible: page.height >= 204
                    Layout.fillWidth: true
                    implicitHeight: 26
                    color: skin.inset
                    Rectangle {
                        anchors { left: parent.left; right: parent.right; top: parent.top }
                        height: 1; color: skin.strokeSubtle
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14; anchors.rightMargin: 14
                        Text {
                            text: liveData.plotVisible ? "单击行切换曲线 · 拖选名称后按 Ctrl+C 复制 · 右键查看更多操作"
                                                      : "曲线已隐藏 · 在「视图」中勾选「实时曲线」可恢复"
                            color: skin.muted; font.pixelSize: 11
                            elide: Text.ElideRight; Layout.fillWidth: true
                        }
                        Text {
                            text: "已选 " + liveData.traceCount + " 条"
                            color: liveData.traceCount > 0 ? skin.accent : skin.muted
                            font.pixelSize: 11; font.family: "Consolas"; font.weight: Font.Medium
                        }
                    }
                }
            }

            // Empty filter state
            ColumnLayout {
                id: emptyState
                readonly property bool noSelection: liveData.onlySelected && liveData.traceCount === 0
                readonly property bool noAlarms: liveData.onlyAlarms && liveData.alarmCount === 0
                readonly property bool filtered: liveData.onlySelected || liveData.onlyAlarms || liveData.filterText.trim() !== ""
                visible: list.count === 0
                anchors.centerIn: parent
                spacing: 6
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: emptyState.noSelection ? "还没有勾选点位"
                        : emptyState.noAlarms ? "当前没有告警点位"
                        : emptyState.filtered ? "没有匹配的点位" : "还没有配置点位"
                    color: skin.text; font.pixelSize: 14; font.weight: Font.Medium
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: emptyState.noSelection ? "关闭「仅已选」后，单击点位行即可勾选。"
                        : emptyState.noAlarms ? "关闭「仅告警」可查看其他点位。"
                        : emptyState.filtered ? "请调整搜索词或筛选条件。" : "点击「管理点位」添加点位。"
                    color: skin.muted; font.pixelSize: 12
                }
                ActionButton {
                    visible: emptyState.filtered
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 4
                    compact: true
                    text: "重置筛选"
                    onClicked: {
                        liveData.filterText = ""
                        liveData.onlyAlarms = false
                        liveData.onlySelected = false
                    }
                }
            }
        }

    }

    component LiveAction: MenuItem {
        id: opt
        implicitHeight: 32
        leftPadding: 10
        rightPadding: 10
        contentItem: Text {
            text: opt.text
            textFormat: Text.PlainText
            color: opt.highlighted ? skin.accent : skin.text
            font.pixelSize: 12
            font.weight: opt.highlighted ? Font.Medium : Font.Normal
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 6
            color: opt.highlighted ? skin.accentSoft : "transparent"
        }
    }

    Menu {
        id: rowMenu
        padding: 5
        palette.windowText: skin.text
        palette.light: skin.hover
        palette.midlight: skin.accentSoft
        background: Rectangle {
            // The Basic menu gets its minimum width from the background.
            implicitWidth: 200
            z: -1
            color: skin.dark ? "#25262b" : "#ffffff"
            border.color: skin.stroke
            radius: 10
        }
        LiveAction {
            objectName: "liveMenuCurve"
            text: page.menuPlotted ? "移出实时曲线" : "加入实时曲线"
            onTriggered: liveData.toggleCurve(page.menuKey)
        }
        LiveAction {
            objectName: "liveMenuCopyName"
            text: "复制点位名称"
            onTriggered: liveData.copyPoint(page.menuKey, true)
        }
        LiveAction {
            objectName: "liveMenuCopyReading"
            text: "复制当前读数"
            onTriggered: liveData.copyPoint(page.menuKey)
        }
        LiveAction {
            objectName: "liveMenuWrite"
            visible: page.menuWritable
            height: visible ? implicitHeight : 0
            text: "写入数值…"
            onTriggered: liveData.writePoint(page.menuKey)
        }
        MenuSeparator {
            topPadding: 4; bottomPadding: 4
            leftPadding: 6; rightPadding: 6
            contentItem: Rectangle { implicitHeight: 1; color: skin.strokeSubtle }
        }
        LiveAction {
            objectName: "liveMenuEdit"
            text: "管理分组和点位…"
            onTriggered: station.managePoints(page.menuKey)
        }
    }
}
