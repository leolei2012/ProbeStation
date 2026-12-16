import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: dashboard
    objectName: "dashboard"
    property bool previewOnly: false
    property alias scrollY: gridArea.contentY
    Theme { id: skin }

    // Exact keys accepted by Board::normalize in board.cpp
    readonly property var accents: [
        { key: "blue", label: "蓝", color: "#4d8ff7" },
        { key: "green", label: "绿", color: "#34d399" },
        { key: "orange", label: "橙", color: "#f59e0b" },
        { key: "purple", label: "紫", color: "#a78bfa" },
        { key: "pink", label: "粉", color: "#f472b6" },
        { key: "neutral", label: "灰", color: "#94a3b8" }
    ]
    property Item heldTile: null
    readonly property int dragFrom: heldTile ? heldTile.pos : -1
    property int dragTo: -1
    readonly property int targetTile: dragTo
    property int resizeSpan: 0
    property point grabOffset
    property point dragPosition
    property bool committingMove: false
    readonly property int slideDuration: 160
    readonly property bool animatingLayout: heldTile !== null || landing.running
    PauseAnimation { id: landing; duration: dashboard.slideDuration }
    readonly property bool editing: board.editing
    readonly property var activeTiles: board.tiles || []
    readonly property bool fullScreen: station.fullScreen
    readonly property int columns: Math.max(1, Math.min(4, Math.floor((gridArea.width + 12) / 260)))
    readonly property real tileWidth: (gridArea.width - (columns - 1) * 12) / columns
    readonly property real tileHeight: Math.round(Math.max(188, Math.min(224, (gridArea.height - 20) / 2.3)))

    // Only repack on a change of destination. Hit testing always uses the unshifted grid.
    readonly property var layoutInfo: pack(-1, -1)
    readonly property var preview: dragFrom >= 0 && dragTo >= 0 && dragTo !== dragFrom
                                   ? pack(dragFrom, dragTo) : layoutInfo
    function pack(from, to) {
        const list = activeTiles
        const order = []
        for (let i = 0; i < list.length; i++) order.push(i)
        if (from >= 0 && from < order.length && to >= 0 && to < order.length)
            order.splice(to, 0, order.splice(from, 1)[0])
        const cols = columns
        const spacing = 12
        const rows = []
        const rects = []
        const fits = (r, c, span) => {
            if (c + span > cols) return false
            for (let i = 0; i < span; i++) if (rows[r] && rows[r][c + i]) return false
            return true
        }
        const occupy = (r, c, span) => {
            while (rows.length <= r) rows.push(new Array(cols).fill(false))
            for (let i = 0; i < span; i++) rows[r][c + i] = true
        }
        for (const i of order) {
            const tile = list[i]
            const span = Math.max(1, Math.min(cols, Number(tile.span || 1)))
            let placed = false
            for (let r = 0; !placed; r++) {
                for (let c = 0; c <= cols - span; c++) {
                    if (!fits(r, c, span)) continue
                    occupy(r, c, span)
                    rects[i] = {
                        x: c * (tileWidth + spacing),
                        y: r * (tileHeight + spacing),
                        width: span * tileWidth + (span - 1) * spacing,
                        height: tileHeight,
                        span: span
                    }
                    placed = true
                    break
                }
            }
        }
        return { rects: rects, height: Math.max(tileHeight, rows.length * (tileHeight + spacing) - spacing) }
    }

    function accentColor(key) {
        for (const item of accents) if (item.key === key) return item.color
        return accents[0].color
    }
    function openTileEditor(index) {
        editor.configure(index, index >= 0 ? activeTiles[index] : null)
    }

    // Move the existing delegates on drop so even imported QML widgets retain their instances.
    ListModel { id: cards }
    function reloadCards() {
        cancelDrag()
        landing.stop()
        const tiles = board.tiles
        // An interactive resize must not destroy the handle that owns the mouse grab.
        if (!board.editing || cards.count !== tiles.length) cards.clear()
        for (let i = 0; i < tiles.length; i++) {
            if (i < cards.count) cards.setProperty(i, "spec", tiles[i])
            else cards.append({ spec: tiles[i] })
        }
    }
    Component.onCompleted: reloadCards()

    function beginDrag(card, sceneX, sceneY) {
        if (!editing || heldTile) return
        const local = canvas.mapFromItem(dashboard, sceneX, sceneY)
        grabOffset = Qt.point(local.x - card.x, local.y - card.y)
        dragPosition = Qt.point(card.x, card.y)
        dragTo = card.pos
        heldTile = card
        dashboard.forceActiveFocus()
    }
    function updateDrag(sceneX, sceneY) {
        if (!heldTile) return
        const local = canvas.mapFromItem(dashboard, sceneX, sceneY)
        dragPosition = Qt.point(
            Math.max(0, Math.min(canvas.width - heldTile.width, local.x - grabOffset.x)),
            Math.max(0, Math.min(canvas.height - heldTile.height, local.y - grabOffset.y)))
        let best = dragFrom
        let bestDist = Infinity
        for (let i = 0; i < layoutInfo.rects.length; i++) {
            const r = layoutInfo.rects[i]
            const dx = Math.max(r.x - local.x, 0, local.x - r.x - r.width)
            const dy = Math.max(r.y - local.y, 0, local.y - r.y - r.height)
            const dist = dx * dx + dy * dy
            if (dist < bestDist) { bestDist = dist; best = i }
            if (dist === 0) break
        }
        dragTo = best
    }
    function finishDrag() {
        const from = dragFrom, to = dragTo
        if (from >= 0 && to >= 0 && from !== to) {
            committingMove = true
            cards.move(from, to, 1)
            board.move(from, to)
            committingMove = false
        }
        cancelDrag()
    }
    function cancelDrag() {
        if (heldTile) landing.restart()
        dragTo = -1
        heldTile = null
    }
    Keys.onEscapePressed: event => {
        event.accepted = heldTile !== null
        if (heldTile) cancelDrag()
    }
    onVisibleChanged: if (!visible) cancelDrag()

    Connections {
        target: board
        function onLayoutChanged() {
            if (!committingMove) reloadCards()
        }
    }
    Connections {
        target: station
        function onHmiCommand(command) {
            if (command === "add" && dashboard.visible && !editor.visible)
                dashboard.openTileEditor(-1)
        }
        function onSelectionChanged() {
            if (board.editing) board.cancelEdit()
            editor.close()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: dashboard.fullScreen ? 0 : 10

        // Error banner from Board
        Rectangle {
            visible: board.error.length > 0 && !dashboard.fullScreen
            Layout.fillWidth: true
            implicitHeight: boardErrRow.implicitHeight + 14
            radius: 9
            color: skin.badSoft
            border.color: skin.badStroke
            RowLayout {
                id: boardErrRow
                anchors.fill: parent; anchors.margins: 7; anchors.leftMargin: 12; anchors.rightMargin: 10
                Text { Layout.fillWidth: true; text: board.error; color: skin.bad; font.pixelSize: 12; wrapMode: Text.Wrap }
                ActionButton { text: "关闭"; compact: true; subtle: true; onClicked: board.clearError() }
            }
        }

        // Keep the canvas edge-to-edge except while a layout is being edited.
        Rectangle {
            Layout.fillWidth: true
            visible: dashboard.editing && !dashboard.fullScreen
            implicitHeight: 44
            radius: 10
            color: skin.surface
            border.color: skin.accentStroke
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10; anchors.rightMargin: 10
                spacing: 8
                TextBox {
                    id: nameInput
                    objectName: "boardName"
                    Layout.preferredWidth: 176
                    Layout.minimumWidth: 70
                    onVisibleChanged: if (visible) text = board.title
                    onTextEdited: board.setDraftName(text)
                    Component.onCompleted: text = board.title
                    placeholderText: "界面名称"
                }
                Rectangle {
                    visible: dashboard.width >= 740
                    implicitHeight: 24; radius: 12
                    implicitWidth: editTipText.implicitWidth + 16
                    color: skin.accentSoft
                    border.color: skin.accentStroke
                    Text {
                        id: editTipText
                        anchors.centerIn: parent
                        color: skin.accent
                        font.pixelSize: 11; font.weight: Font.Medium
                        text: "拖动手柄排序 · Esc 取消 · 拖动右边缘改宽"
                    }
                }
                Item { Layout.fillWidth: true }
                ActionButton {
                    objectName: "boardCancel"; text: "取消"; compact: true
                    onClicked: { board.cancelEdit(); editor.close() }
                }
                ActionButton {
                    objectName: "boardSave"; text: "保存界面"; compact: true; primary: true
                    onClicked: board.save(nameInput.text)
                }
            }
        }

        // Grid area
        Flickable {
            id: gridArea
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: Math.max(height, dashboard.layoutInfo.height + 16, dashboard.preview.height + 16)
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: SlimScrollBar {}

            Item {
                id: canvas
                width: gridArea.width
                height: gridArea.contentHeight

                // Empty state
                Rectangle {
                    visible: dashboard.activeTiles.length === 0
                    anchors.centerIn: parent
                    width: Math.min(430, parent.width - 32)
                    height: 176
                    radius: 14
                    color: skin.surface
                    border.color: skin.stroke
                    ColumnLayout {
                        anchors.centerIn: parent
                        spacing: 12
                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: "当前 HMI 还没有组件"
                            color: skin.text; font.pixelSize: 16; font.weight: Font.DemiBold
                        }
                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: "选择小组件并绑定点位，预览显示效果。"
                            color: skin.muted; font.pixelSize: 12
                        }
                        ActionButton {
                            Layout.alignment: Qt.AlignHCenter
                            primary: true; text: "＋ 添加小组件"
                            onClicked: dashboard.openTileEditor(-1)
                        }
                    }
                }

                // Drop target preview with sleek dashed outline
                Rectangle {
                    id: dropHint
                    objectName: "boardDropHint"
                    readonly property var target: dashboard.preview.rects[dashboard.dragFrom]
                    visible: !!target
                    x: target ? target.x : 0
                    y: target ? target.y : 0
                    width: target ? target.width : 0
                    height: target ? target.height : 0
                    radius: 12
                    color: skin.accentSoft
                    opacity: 0.9
                    z: -1
                    Canvas {
                        anchors.fill: parent
                        property color strokeCol: skin.accent
                        onStrokeColChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d"); ctx.reset()
                            if (width < 12 || height < 12) return
                            ctx.strokeStyle = strokeCol
                            ctx.lineWidth = 1.6
                            if (ctx.setLineDash) ctx.setLineDash([6, 4])
                            ctx.beginPath()
                            ctx.roundedRect(1.5, 1.5, width - 3, height - 3, 11, 11)
                            ctx.stroke()
                        }
                    }
                    Rectangle {
                        anchors.centerIn: parent
                        height: 24; radius: 12
                        width: dropLbl.implicitWidth + 18
                        color: skin.surface
                        border.color: skin.accentStroke
                        Text {
                            id: dropLbl
                            anchors.centerIn: parent
                            text: "松开放置"
                            color: skin.accent; font.pixelSize: 11; font.weight: Font.Medium
                        }
                    }
                }

                // Tiles
                Repeater {
                    model: cards
                    delegate: BoardTile {
                        id: tileItem
                        required property int index
                        required property var spec
                        readonly property var box: dashboard.preview.rects[index] || ({ x: 0, y: 0, width: 240, height: 200 })
                        readonly property string bindKey: spec.key || ""
                        readonly property var valMap: (bindKey && board.values && board.values[bindKey]) ? board.values[bindKey] : ({})
                        tile: spec
                        pos: index
                        x: dragged ? dashboard.dragPosition.x : box.x
                        y: dragged ? dashboard.dragPosition.y : box.y
                        z: dragged ? 3 : lift > 0 ? 2 : 0
                        property real lift: dragged ? 1 : 0
                        scale: 1 + lift * Math.min(0.018, 8 / Math.max(1, width))
                        // Re-enable interpolation before releasing the pointer binding on drop.
                        readonly property bool sliding: dashboard.animatingLayout && (!dragged || dashboard.dragTo < 0)
                        Behavior on lift { NumberAnimation { duration: dashboard.slideDuration; easing.type: Easing.OutCubic } }
                        Behavior on x {
                            enabled: tileItem.sliding
                            NumberAnimation { duration: dashboard.slideDuration; easing.type: Easing.OutCubic }
                        }
                        Behavior on y {
                            enabled: tileItem.sliding
                            NumberAnimation { duration: dashboard.slideDuration; easing.type: Easing.OutCubic }
                        }
                        width: box.width
                        height: box.height
                        editing: dashboard.editing
                        preview: dashboard.previewOnly
                        dragged: dashboard.heldTile === tileItem
                        accent: dashboard.accentColor(spec.color)
                        sample: valMap
                        series: valMap.trace || []
                        columns: dashboard.columns
                        tileUnit: dashboard.tileWidth + 12
                        onConfigure: idx => dashboard.openTileEditor(idx)
                        onRemove: idx => board.remove(idx)
                        onResize: (idx, delta) => board.resize(idx, Math.max(1, Math.min(4, Number(spec.span || 1) + delta)))
                        onSpanSet: (idx, span) => {
                            dashboard.resizeSpan = span
                            if (span !== Number(spec.span || 1)) board.resize(idx, span)
                        }
                        onDragStarted: (sx, sy) => dashboard.beginDrag(tileItem, sx, sy)
                        onDragMoved: (sx, sy) => dashboard.updateDrag(sx, sy)
                        onDragEnded: dashboard.finishDrag()
                        onDragCanceled: dashboard.cancelDrag()
                    }
                }
            }
        }
    }

    // Tile configuration modal
    TileEditor {
        id: editor
        accents: dashboard.accents
        availableColumns: dashboard.columns
    }
}
