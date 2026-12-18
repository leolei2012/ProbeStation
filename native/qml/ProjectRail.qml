import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: rail
    Theme { id: skin }
    color: skin.railBg
    property int dragId: 0
    property int dropSlot: -1
    property int dragOrigin: -1
    property real dragTop: 0
    property string dragTitle: ""
    readonly property var dragState: station.projectStates[dragId] || ({})
    function statusColor(tone) {
        return tone === "bad" ? skin.bad : tone === "warn" ? skin.warn : tone === "good" ? skin.good : skin.muted
    }
    property var expandedIds: ({})
    property int lastSelected: 0
    readonly property var pages: [
        { page: 0, title: "实时观测" },
        { page: 1, title: "HMI" },
        { page: 2, title: "历史数据" },
        { page: 3, title: "实验记录" },
        { page: 4, title: "数据管理" },
        { page: 5, title: "固件" }
    ]

    function syncExpanded() {
        const next = {}
        const list = station.deviceList || []
        for (const item of list) {
            if (Object.prototype.hasOwnProperty.call(expandedIds, item.id))
                next[item.id] = expandedIds[item.id]
            else
                next[item.id] = projects.expanded(item.id)
        }
        if (station.selected > 0 && station.selected !== lastSelected) {
            // The list arrives before the first selection in an empty workspace.
            // Re-evaluate the default with the actual active project.
            if (!lastSelected) {
                next[station.selected] = projects.expanded(station.selected)
            } else {
                next[station.selected] = true
                projects.setExpanded(station.selected, true)
            }
            lastSelected = station.selected
        }
        expandedIds = next
    }
    function isExpanded(id) {
        return Object.prototype.hasOwnProperty.call(expandedIds, id) ? !!expandedIds[id] : id === station.selected
    }
    function toggleExpanded(id) {
        const next = Object.assign({}, expandedIds)
        next[id] = !isExpanded(id)
        projects.setExpanded(id, next[id])
        expandedIds = next
    }
    function visiblePages(hasBoard) {
        return hasBoard ? pages : pages.filter(p => p.page !== 1)
    }
    function movePage(projectId, hasBoard, currentPage, delta) {
        const list = visiblePages(hasBoard)
        const at = list.findIndex(p => p.page === currentPage)
        const target = list[Math.max(0, Math.min(list.length - 1, at + delta))]
        if (!target) return
        if (station.selected !== projectId) station.navigate(projectId, target.page)
        else station.go(target.page)
    }
    function beginDrag(entry, index, sceneY) {
        dragId = entry.id
        dragOrigin = index
        dragTitle = entry.name
        updateDrag(sceneY)
    }
    function updateDrag(sceneY) {
        const y = sceneY - projectList.y + projectList.contentY
        dragTop = Math.max(0, Math.min(projectList.height - 34, sceneY - projectList.y - 16))
        const count = station.deviceList.length
        let slot = count
        for (let i = 0; i < count; i++) {
            const delegate = projectList.itemAtIndex(i)
            if (!delegate) continue
            if (y < delegate.y + delegate.height / 2) { slot = i; break }
        }
        dropSlot = slot
    }
    function finishDrag() {
        const from = dragOrigin, slot = dropSlot
        dragId = 0; dropSlot = -1; dragOrigin = -1
        if (from < 0 || slot < 0) return
        const target = slot > from ? slot - 1 : slot
        if (target !== from) station.reorder(from, target)
    }
    function cancelDrag() { dragId = 0; dropSlot = -1; dragOrigin = -1 }

    Component.onCompleted: syncExpanded()
    Connections {
        target: station
        function onDevicesChanged() { rail.syncExpanded() }
        function onSelectionChanged() { rail.syncExpanded() }
    }

    // Header
    RowLayout {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 12; rightMargin: 8; topMargin: 10 }
        height: 28
        spacing: 6
        Text {
            text: "工程列表"
            color: skin.muted
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Rectangle {
            implicitHeight: 18; radius: 9
            implicitWidth: countLabel.implicitWidth + 10
            color: skin.hover
            Text {
                id: countLabel
                anchors.centerIn: parent
                text: String(station.deviceList.length)
                color: skin.muted
                font.pixelSize: 10
                font.family: "Consolas"
                font.weight: Font.DemiBold
            }
        }
        Item { Layout.fillWidth: true }
    }

    Rectangle {
        id: headerRule
        anchors { left: parent.left; right: parent.right; top: header.bottom; topMargin: 8; leftMargin: 10; rightMargin: 10 }
        height: 1
        color: skin.strokeSubtle
    }

    SettingsEntry {
        id: settingsEntry
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 6 }
    }

    // Project Tree List
    ListView {
        id: projectList
        objectName: "projectList"
        anchors { left: parent.left; right: parent.right; top: headerRule.bottom; bottom: settingsEntry.top; topMargin: 8; bottomMargin: 5 }
        clip: true
        spacing: 6
        model: station.deviceList
        ScrollBar.vertical: SlimScrollBar {}
        delegate: Item {
            id: projectRow
            required property var modelData
            required property int index
            readonly property var runState: station.projectStates[modelData.id] || ({running: false, failed: false, canToggle: false, alarms: 0, summary: ""})
            readonly property color statusInk: rail.statusColor(runState.tone)
            readonly property bool active: modelData.id === station.selected
            readonly property bool expanded: rail.isExpanded(modelData.id)
            readonly property var items: rail.visiblePages(modelData.hasBoard)
            readonly property bool beingDragged: rail.dragId === modelData.id
            width: projectList.width
            implicitHeight: body.implicitHeight
            opacity: beingDragged ? 0.35 : 1

            Rectangle {
                visible: rail.dragId > 0 && rail.dropSlot === projectRow.index
                anchors { left: parent.left; right: parent.right; leftMargin: 10; rightMargin: 10; top: parent.top; topMargin: -3 }
                height: 2; radius: 1; color: skin.accent; z: 5
            }
            Rectangle {
                visible: rail.dragId > 0 && projectRow.index === station.deviceList.length - 1 && rail.dropSlot === station.deviceList.length
                anchors { left: parent.left; right: parent.right; leftMargin: 10; rightMargin: 10; bottom: parent.bottom; bottomMargin: -3 }
                height: 2; radius: 1; color: skin.accent; z: 5
            }

            Column {
                id: body
                anchors { left: parent.left; right: parent.right; leftMargin: 8; rightMargin: 8 }
                spacing: 3

                Rectangle {
                    id: folderHeader
                    objectName: "projectHeader" + projectRow.modelData.id
                    width: parent.width
                    height: 44
                    radius: 8
                    color: headerArea.containsMouse ? skin.hover
                         : projectRow.active ? (skin.dark ? "#202227" : "#e7ecf3") : "transparent"
                    border.width: projectRow.active ? 1 : 0
                    border.color: skin.strokeSubtle

                    readonly property bool narrow: width < 196
                    RowLayout {
                        id: headerContent
                        anchors.fill: parent
                        anchors.leftMargin: folderHeader.narrow ? 4 : 7
                        anchors.rightMargin: 4
                        spacing: folderHeader.narrow ? 3 : 5

                        Canvas {
                            id: chevron
                            Layout.preferredWidth: 12; Layout.preferredHeight: 12
                            property bool open: projectRow.expanded
                            property color ink: folderHeader.narrow && (projectRow.runState.running || projectRow.runState.failed)
                                                ? projectRow.statusInk : projectRow.active ? skin.text : skin.muted
                            onOpenChanged: requestPaint()
                            onInkChanged: requestPaint()
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                ctx.strokeStyle = ink
                                ctx.lineWidth = 1.5
                                ctx.lineCap = "round"
                                ctx.lineJoin = "round"
                                ctx.beginPath()
                                if (open) { ctx.moveTo(2.5, 4.5); ctx.lineTo(6, 8); ctx.lineTo(9.5, 4.5) }
                                else { ctx.moveTo(4.5, 2.5); ctx.lineTo(8, 6); ctx.lineTo(4.5, 9.5) }
                                ctx.stroke()
                            }
                        }

                        Item {
                            visible: !folderHeader.narrow
                            Layout.preferredWidth: 20; Layout.preferredHeight: 18
                            Canvas {
                                id: folderIcon
                                anchors.fill: parent
                                property color ink: projectRow.active ? skin.accent : skin.muted
                                property bool open: projectRow.expanded
                                onInkChanged: requestPaint()
                                onOpenChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.strokeStyle = ink
                                    ctx.lineWidth = 1.35
                                    ctx.lineJoin = "round"
                                    ctx.beginPath()
                                    ctx.moveTo(1.5, 4.2)
                                    ctx.lineTo(1.5, 14.2)
                                    ctx.lineTo(15.5, 14.2)
                                    ctx.lineTo(15.5, 6.2)
                                    ctx.lineTo(8.5, 6.2)
                                    ctx.lineTo(6.8, 4.2)
                                    ctx.closePath()
                                    ctx.stroke()
                                }
                            }
                            Rectangle {
                                visible: projectRow.runState.running || projectRow.runState.failed
                                width: 8; height: 8; radius: 4
                                anchors { right: parent.right; bottom: parent.bottom; rightMargin: 0; bottomMargin: 1 }
                                objectName: "projectIndicator" + projectRow.modelData.id
                                color: projectRow.statusInk
                                border.width: 1.5
                                border.color: rail.color
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 1
                            Text {
                                Layout.fillWidth: true
                                text: projectRow.modelData.name
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                color: projectRow.active ? skin.text : skin.textSecondary
                                font.pixelSize: 13
                                font.weight: projectRow.active ? Font.DemiBold : Font.Medium
                            }
                            Text {
                                objectName: "projectStatus" + projectRow.modelData.id
                                Layout.fillWidth: true
                                text: projectRow.active ? projectRow.modelData.endpoint : projectRow.runState.summary
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                color: projectRow.active ? skin.muted : projectRow.statusInk
                                font.pixelSize: projectRow.active ? 10 : 11
                                font.family: projectRow.active ? "Consolas" : "Microsoft YaHei UI"
                            }
                        }

                        ActionButton {
                            id: runButton
                            objectName: "projectToggle" + projectRow.modelData.id
                            readonly property bool running: projectRow.runState.running
                            Layout.preferredWidth: 32
                            Layout.preferredHeight: 28
                            compact: true
                            horizontalPadding: 0
                            verticalPadding: 0
                            text: running ? "停止" : "启动"
                            display: AbstractButton.IconOnly
                            background: Rectangle {
                                radius: 7
                                color: runButton.running ? skin.warnSoft : skin.goodSoft
                                border.width: 1
                                border.color: runButton.visualFocus ? skin.accent
                                            : runButton.hovered ? (runButton.running ? skin.warn : skin.good)
                                            : (runButton.running ? skin.warnStroke : skin.goodStroke)
                            }
                            contentItem: Item {
                                Canvas {
                                    objectName: (runButton.running ? "projectPause" : "projectPlay") + projectRow.modelData.id
                                    anchors.centerIn: parent
                                    width: 16; height: 16
                                    scale: runButton.down ? 0.9 : 1
                                    property bool activeRun: runButton.running
                                    property color ink: runButton.running ? skin.warn : skin.good
                                    onActiveRunChanged: requestPaint()
                                    onInkChanged: requestPaint()
                                    onPaint: {
                                        const ctx = getContext("2d")
                                        ctx.reset()
                                        ctx.fillStyle = ink
                                        ctx.beginPath()
                                        if (runButton.running) {
                                            ctx.roundedRect(3, 2, 3.5, 12, 1, 1)
                                            ctx.roundedRect(9.5, 2, 3.5, 12, 1, 1)
                                        } else {
                                            ctx.moveTo(4, 2.5)
                                            ctx.lineTo(13.5, 8)
                                            ctx.lineTo(4, 13.5)
                                            ctx.closePath()
                                            ctx.lineJoin = "round"
                                            ctx.lineWidth = 1.4
                                            ctx.strokeStyle = ink
                                            ctx.stroke()
                                        }
                                        ctx.fill()
                                    }
                                }
                            }
                            enabled: projectRow.runState.canToggle
                            Accessible.name: text + " " + projectRow.modelData.name
                            ToolTip.visible: hovered
                            ToolTip.delay: 600
                            ToolTip.text: Accessible.name
                            property int pressedId: 0
                            property bool wasRunning: false
                            onPressed: {
                                pressedId = projectRow.modelData.id
                                wasRunning = projectRow.runState.running
                            }
                            onClicked: {
                                if (pressedId === projectRow.modelData.id)
                                    station.setProjectRunning(pressedId, !wasRunning)
                            }
                        }

                        Rectangle {
                            id: moreBtn
                            objectName: "projectMenu" + projectRow.modelData.id
                            Layout.preferredWidth: 24; Layout.preferredHeight: 24
                            radius: 6
                            color: moreArea.containsMouse ? skin.raised : "transparent"
                            Canvas {
                                anchors.centerIn: parent
                                width: 14; height: 14
                                property color ink: moreArea.containsMouse ? skin.text : skin.muted
                                onInkChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d"); ctx.reset()
                                    ctx.fillStyle = ink
                                    for (let i = 0; i < 3; i++) {
                                        ctx.beginPath()
                                        ctx.arc(3 + i * 4, 7, 1.25, 0, Math.PI * 2)
                                        ctx.fill()
                                    }
                                }
                            }
                            MouseArea {
                                id: moreArea
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                onClicked: station.deviceMenu(projectRow.modelData.id)
                            }
                        }
                    }

                    MouseArea {
                        id: headerArea
                        anchors { left: parent.left; top: parent.top; bottom: parent.bottom; right: parent.right; rightMargin: folderHeader.width - headerContent.x - runButton.x + 1 }
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        cursorShape: rail.dragId === projectRow.modelData.id ? Qt.ClosedHandCursor : Qt.PointingHandCursor
                        property real startY: 0
                        property bool dragged: false
                        onPressed: e => {
                            if (e.button !== Qt.LeftButton) return
                            startY = e.y
                            dragged = false
                        }
                        onClicked: e => {
                            if (e.button === Qt.RightButton)
                                station.deviceMenu(projectRow.modelData.id)
                        }
                        onPositionChanged: e => {
                            if (!(e.buttons & Qt.LeftButton)) return
                            if (!dragged && Math.abs(e.y - startY) > 7) {
                                dragged = true
                                rail.beginDrag(projectRow.modelData, projectRow.index, mapToItem(rail, 0, e.y).y)
                            } else if (dragged) {
                                rail.updateDrag(mapToItem(rail, 0, e.y).y)
                            }
                        }
                        onReleased: e => {
                            if (e.button !== Qt.LeftButton) return
                            if (dragged) { rail.finishDrag(); dragged = false; return }
                            if (projectRow.active) {
                                rail.toggleExpanded(projectRow.modelData.id)
                            } else {
                                const next = Object.assign({}, rail.expandedIds)
                                next[projectRow.modelData.id] = true
                                rail.expandedIds = next
                                station.choose(projectRow.modelData.id)
                            }
                        }
                        onCanceled: { if (dragged) rail.cancelDrag(); dragged = false }
                    }
                    ToolTip.visible: headerArea.containsMouse && rail.dragId === 0
                    ToolTip.delay: 650
                    ToolTip.text: projectRow.modelData.name + "\n"
                                  + (projectRow.modelData.deviceName === projectRow.modelData.name ? "" : projectRow.modelData.deviceName + "\n")
                                  + projectRow.modelData.endpoint
                                  + (projectRow.runState.hint ? "\n" + projectRow.runState.hint : "")
                }

                Item {
                    width: parent.width
                    visible: projectRow.expanded
                    implicitHeight: visible ? pageColumn.implicitHeight + 4 : 0
                    Rectangle {
                        x: 15
                        y: 3
                        width: 1
                        height: Math.max(0, pageColumn.implicitHeight - 6)
                        color: skin.strokeSubtle
                    }
                    Column {
                        id: pageColumn
                        anchors { left: parent.left; right: parent.right; leftMargin: 22; top: parent.top; topMargin: 2 }
                        spacing: 2
                        Repeater {
                            model: projectRow.items
                            delegate: Rectangle {
                                id: navLink
                                required property var modelData
                                readonly property bool activeProject: projectRow.active
                                readonly property int projectId: projectRow.modelData.id
                                property bool current: activeProject && station.page === modelData.page
                                objectName: activeProject ? "nav" + modelData.page : "nav" + projectId + "_" + modelData.page
                                width: pageColumn.width
                                height: 33
                                radius: 7
                                color: current ? skin.accentSoft : navHover.hovered ? skin.hover : "transparent"
                                border.width: current ? 1 : 0
                                border.color: skin.accentStroke
                                focus: current

                                Rectangle {
                                    visible: navLink.current
                                    x: 3
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 3
                                    height: 16
                                    radius: 1.5
                                    color: skin.accent
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 12; anchors.rightMargin: 8
                                    spacing: 8

                                    Canvas {
                                        Layout.preferredWidth: 14; Layout.preferredHeight: 14
                                        property int kind: navLink.modelData.page
                                        property color ink: navLink.current ? skin.accent : navHover.hovered ? skin.text : skin.muted
                                        onInkChanged: requestPaint()
                                        onKindChanged: requestPaint()
                                        onPaint: {
                                            const ctx = getContext("2d")
                                            ctx.reset()
                                            ctx.strokeStyle = ink
                                            ctx.lineWidth = 1.4
                                            ctx.lineCap = "round"
                                            ctx.lineJoin = "round"
                                            ctx.beginPath()
                                            if (kind === 0) {
                                                ctx.moveTo(1, 7.5)
                                                ctx.lineTo(3.5, 7.5)
                                                ctx.lineTo(5.3, 2.8)
                                                ctx.lineTo(8.3, 11.4)
                                                ctx.lineTo(10.3, 6.2)
                                                ctx.lineTo(13, 6.2)
                                            } else if (kind === 1) {
                                                ctx.roundedRect(1.5, 1.5, 4.5, 4.5, 1, 1)
                                                ctx.roundedRect(8, 1.5, 4.5, 4.5, 1, 1)
                                                ctx.roundedRect(1.5, 8, 4.5, 4.5, 1, 1)
                                                ctx.roundedRect(8, 8, 4.5, 4.5, 1, 1)
                                            } else if (kind === 2) {
                                                ctx.moveTo(2, 2)
                                                ctx.lineTo(2, 12)
                                                ctx.lineTo(12.5, 12)
                                                ctx.moveTo(4, 9.5)
                                                ctx.lineTo(6.8, 6.2)
                                                ctx.lineTo(9.2, 7.8)
                                                ctx.lineTo(12.2, 3.6)
                                            } else if (kind === 3) {
                                                ctx.moveTo(5, 1.8)
                                                ctx.lineTo(9, 1.8)
                                                ctx.moveTo(5.8, 1.8)
                                                ctx.lineTo(5.8, 5.4)
                                                ctx.lineTo(2.4, 11.4)
                                                ctx.lineTo(11.6, 11.4)
                                                ctx.lineTo(8.2, 5.4)
                                                ctx.lineTo(8.2, 1.8)
                                            } else if (kind === 4) {
                                                ctx.ellipse(2, 1.6, 10, 3.4)
                                                ctx.moveTo(2, 3.3)
                                                ctx.lineTo(2, 10.6)
                                                ctx.moveTo(12, 3.3)
                                                ctx.lineTo(12, 10.6)
                                                ctx.moveTo(2, 7)
                                                ctx.bezierCurveTo(2, 8.8, 12, 8.8, 12, 7)
                                                ctx.moveTo(2, 10.6)
                                                ctx.bezierCurveTo(2, 12.4, 12, 12.4, 12, 10.6)
                                            } else {
                                                // Firmware microchip icon
                                                ctx.roundedRect(3.6, 3.6, 6.8, 6.8, 1.2, 1.2)
                                                ctx.moveTo(5.6, 1.4); ctx.lineTo(5.6, 3.4)
                                                ctx.moveTo(8.4, 1.4); ctx.lineTo(8.4, 3.4)
                                                ctx.moveTo(5.6, 10.6); ctx.lineTo(5.6, 12.6)
                                                ctx.moveTo(8.4, 10.6); ctx.lineTo(8.4, 12.6)
                                                ctx.moveTo(1.4, 5.6); ctx.lineTo(3.4, 5.6)
                                                ctx.moveTo(1.4, 8.4); ctx.lineTo(3.4, 8.4)
                                                ctx.moveTo(10.6, 5.6); ctx.lineTo(12.6, 5.6)
                                                ctx.moveTo(10.6, 8.4); ctx.lineTo(12.6, 8.4)
                                            }
                                            ctx.stroke()
                                        }
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: navLink.modelData.title
                                        textFormat: Text.PlainText
                                        color: navLink.current ? skin.accent : navHover.hovered ? skin.text : skin.textSecondary
                                        font.pixelSize: 13
                                        font.weight: navLink.current ? Font.DemiBold : Font.Normal
                                        elide: Text.ElideRight
                                    }

                                    Rectangle {
                                        objectName: navLink.modelData.page === 0 ? "projectAlarms" + navLink.projectId : ""
                                        visible: navLink.modelData.page === 0 && projectRow.runState.alarms > 0
                                        implicitHeight: 18; radius: 9
                                        implicitWidth: Math.max(20, alarmNum.implicitWidth + 10)
                                        color: skin.badSoft
                                        border.color: skin.badStroke
                                        Text {
                                            id: alarmNum
                                            anchors.centerIn: parent
                                            text: String(projectRow.runState.alarms)
                                            color: skin.bad
                                            font.pixelSize: 11
                                            font.family: "Consolas"
                                            font.weight: Font.DemiBold
                                        }
                                    }
                                }

                                HoverHandler { id: navHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler {
                                    onTapped: {
                                        if (!navLink.activeProject) station.navigate(navLink.projectId, navLink.modelData.page)
                                        else station.go(navLink.modelData.page)
                                    }
                                }
                                Keys.onUpPressed: rail.movePage(navLink.projectId, projectRow.modelData.hasBoard, navLink.modelData.page, -1)
                                Keys.onDownPressed: rail.movePage(navLink.projectId, projectRow.modelData.hasBoard, navLink.modelData.page, 1)
                            }
                        }
                    }
                }
            }
        }
    }

    // Drag ghost
    Rectangle {
        visible: rail.dragId > 0
        x: 8
        y: projectList.y + rail.dragTop
        width: rail.width - 16
        height: 36
        radius: 8
        color: skin.raised
        border.color: skin.accent
        z: 10
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12; anchors.rightMargin: 12
            spacing: 8
            Rectangle {
                visible: !!rail.dragState.running || !!rail.dragState.failed
                implicitWidth: 7; implicitHeight: 7; radius: 4
                color: rail.statusColor(rail.dragState.tone)
            }
            Text {
                Layout.fillWidth: true
                text: rail.dragTitle
                textFormat: Text.PlainText
                color: skin.text
                font.pixelSize: 13
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
        }
    }
}
