import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: card
    objectName: "sampleTable"
    Theme { id: skin }
    color: skin.surface
    border.color: skin.stroke
    radius: 11
    clip: true

    readonly property rect block: archive.sheet.block
    // QItemSelectionModel does not emit selectionChanged on a model reset.
    readonly property bool hasSelection: block.width > 0 && block.height > 0
    readonly property bool hasCells: table.rows > 0 && table.columns > 0
    readonly property string hint: copied.running ? copied.message
        : card.hasSelection ? archive.sheet.summary
        : "拖选单元格，Ctrl+C 复制数值，Ctrl+Shift+C 连同时间和表头复制。预览最近 1,000 个时刻，— 表示未采样。"
    function copyCells(headings) {
        if (!card.hasSelection) return
        archive.sheet.copy(headings)
        copied.message = "已复制 " + block.height + " 行 × " + block.width + " 列"
                         + (headings ? "，包含本地时间和表头" : "") + "，可直接粘贴到 Excel"
        copied.restart()
        table.forceActiveFocus()
    }
    function selectAll() {
        archive.sheet.selectAll()
        table.forceActiveFocus()
    }
    Timer { id: copied; property string message; interval: 1800 }
    onBlockChanged: copied.stop()

    component SheetAction: MenuItem {
        id: option
        property string keys
        implicitHeight: 32
        leftPadding: 10
        rightPadding: 10
        contentItem: RowLayout {
            spacing: 12
            Text {
                Layout.fillWidth: true
                text: option.text
                color: option.highlighted ? skin.accent : skin.text
                font.pixelSize: 12
                font.weight: option.highlighted ? Font.Medium : Font.Normal
            }
            Text { text: option.keys; color: skin.muted; font.pixelSize: 11; font.family: "Consolas" }
        }
        background: Rectangle {
            radius: 6
            color: option.highlighted ? skin.accentSoft : "transparent"
        }
    }

    Menu {
        id: cellMenu
        objectName: "sampleCellMenu"
        padding: 5
        palette.windowText: skin.text
        palette.light: skin.hover
        palette.midlight: skin.accentSoft
        background: Rectangle {
            implicitWidth: 262
            z: -1
            color: skin.dark ? "#25262b" : "#ffffff"
            border.color: skin.stroke
            radius: 10
        }
        SheetAction { text: "复制数值"; keys: "Ctrl+C"; onTriggered: card.copyCells(false) }
        SheetAction { text: "复制含时间和表头"; keys: "Ctrl+Shift+C"; onTriggered: card.copyCells(true) }
        SheetAction { text: "全选"; keys: "Ctrl+A"; onTriggered: card.selectAll() }
        MenuSeparator {
            topPadding: 4; bottomPadding: 4
            leftPadding: 6; rightPadding: 6
            contentItem: Rectangle { implicitHeight: 1; color: skin.strokeSubtle }
        }
        SheetAction { text: "导出选区到 Excel…"; onTriggered: archive.exportSheet() }
        SheetAction {
            text: "恢复默认列宽"
            onTriggered: {
                archive.resetColumnWidths()
                table.clearColumnWidths()
                table.forceLayout()
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 36
            color: skin.surface
            RowLayout {
                anchors { fill: parent; leftMargin: 12; rightMargin: 10 }
                spacing: 8
                Rectangle { implicitWidth: 6; implicitHeight: 6; radius: 3; color: skin.accent }
                Text {
                    text: "采样明细"
                    font.pixelSize: 12; font.weight: Font.DemiBold; color: skin.text
                }
                Rectangle {
                    implicitHeight: 20; radius: 10
                    implicitWidth: modeChip.implicitWidth + 12
                    color: archive.raw ? skin.accentSoft : skin.inset
                    border.color: archive.raw ? skin.accentStroke : skin.strokeSubtle
                    Text {
                        id: modeChip
                        anchors.centerIn: parent
                        text: archive.raw ? "原始值" : "物理值"
                        font.pixelSize: 11; font.weight: Font.Medium
                        color: archive.raw ? skin.accent : skin.muted
                    }
                }
                Item { Layout.fillWidth: true }
                Text {
                    visible: archive.hasData && !archive.querying
                    text: table.columns + " 个点位  ·  预览 " + table.rows.toLocaleString(Qt.locale("zh_CN"), "f", 0) + " 行"
                    font.pixelSize: 11; font.family: "Consolas"; color: skin.muted
                }
                ActionButton {
                    compact: true; subtle: true; implicitHeight: 25
                    text: "复制"
                    enabled: card.hasSelection
                    onClicked: card.copyCells(false)
                    ToolTip.visible: hovered
                    ToolTip.text: "复制数值 (Ctrl+C)\n右键可连同时间和表头复制 (Ctrl+Shift+C)"
                }
                ActionButton {
                    objectName: "exportSamples"
                    compact: true; implicitHeight: 25
                    text: card.hasSelection ? "导出选区…" : "导出表格…"
                    enabled: card.hasCells && !archive.querying
                    onClicked: archive.exportSheet()
                    ToolTip.visible: hovered
                    ToolTip.text: card.hasSelection ? "将选区连同时间和表头导出到 Excel"
                                                             : "将当前预览导出到 Excel，完整时段请用「导出全部」"
                }
            }
            Rectangle {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                height: 1; color: skin.strokeSubtle
            }
        }

        Item {
            id: viewport
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 1
            readonly property real dataWidth: Math.max(0, width - timeCorner.width)

            Rectangle {
                id: timeCorner
                visible: archive.hasData
                width: 192
                height: 34
                color: selectHover.hovered ? skin.accentSoft : skin.inset
                HoverHandler { id: selectHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: card.selectAll() }
                ToolTip.visible: selectHover.hovered
                ToolTip.text: "全选预览 (Ctrl+A)"
                Text {
                    anchors.right: parent.right; anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: "全选"
                    color: selectHover.hovered ? skin.accent : skin.muted
                    font.pixelSize: 11
                }
                Text {
                    anchors.left: parent.left; anchors.leftMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    text: "本地时间"
                    color: skin.textSecondary
                    font.pixelSize: 12; font.weight: Font.DemiBold
                }
                Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: skin.stroke }
                Rectangle { anchors.bottom: parent.bottom; height: 1; width: parent.width; color: skin.stroke }
            }

            HorizontalHeaderView {
                id: pointHeader
                objectName: "historyPointHeader"
                anchors.left: timeCorner.right
                width: table.width
                height: timeCorner.height
                syncView: table
                resizableColumns: false
                clip: true
                delegate: Rectangle {
                    id: head
                    required property int column
                    required property string display
                    implicitHeight: timeCorner.height
                    implicitWidth: table.cellWidth
                    readonly property bool marked: column >= card.block.x && column < card.block.x + card.block.width
                    color: marked || column === table.hoverColumn || headerHover.hovered ? skin.accentSoft : skin.inset
                    TapHandler {
                        onTapped: {
                            archive.sheet.selectBlock(0, head.column, table.rows - 1, head.column)
                            table.forceActiveFocus()
                        }
                    }
                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: 10; anchors.rightMargin: 16
                        text: parent.display
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignRight
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                        color: skin.textSecondary
                        font.pixelSize: 12; font.weight: Font.DemiBold
                    }
                    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: skin.stroke }
                    Rectangle { anchors.bottom: parent.bottom; height: 1; width: parent.width; color: skin.stroke }
                    MouseArea {
                        width: 8; height: parent.height
                        anchors.right: parent.right
                        cursorShape: Qt.SplitHCursor
                        preventStealing: true
                        property real startX
                        property real startWidth
                        onPressed: mouse => {
                            startX = mapToItem(card, mouse.x, 0).x
                            startWidth = head.width
                        }
                        onPositionChanged: mouse => {
                            if (pressed)
                                table.setColumnWidth(head.column, Math.max(80, startWidth + mapToItem(card, mouse.x, 0).x - startX))
                        }
                        onReleased: archive.saveColumnWidth(head.column, Math.round(table.explicitColumnWidth(head.column)))
                        onDoubleClicked: {
                            const size = archive.sheet.fittedWidth(head.column)
                            table.setColumnWidth(head.column, size)
                            archive.saveColumnWidth(head.column, size)
                        }
                    }
                    HoverHandler { id: headerHover; cursorShape: Qt.PointingHandCursor }
                    ToolTip.visible: headerHover.hovered
                    ToolTip.delay: 400
                    ToolTip.text: archive.fields[archive.selectedFields[column]] || display
                }
            }

            VerticalHeaderView {
                id: times
                objectName: "historyTimeHeader"
                anchors.top: timeCorner.bottom
                anchors.bottom: parent.bottom
                width: timeCorner.width
                resizableRows: false
                syncView: table
                clip: true
                delegate: Rectangle {
                    required property int row
                    required property string display
                    implicitWidth: timeCorner.width
                    implicitHeight: table.cellHeight
                    readonly property bool marked: row >= card.block.y && row < card.block.y + card.block.height
                    color: marked || row === table.hoverRow || timeHover.hovered ? skin.accentSoft : skin.inset
                    HoverHandler { id: timeHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler {
                        onTapped: {
                            archive.sheet.selectBlock(row, 0, row, table.columns - 1)
                            table.forceActiveFocus()
                        }
                    }
                    Text {
                        anchors.left: parent.left; anchors.leftMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: parent.display
                        font.pixelSize: 12; font.family: "Consolas"
                        color: skin.textSecondary
                    }
                    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: skin.stroke }
                    Rectangle { anchors.bottom: parent.bottom; height: 1; width: parent.width; color: skin.strokeSubtle }
                }
            }

            Rectangle {
                visible: !archive.hasData
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, emptyLabel.implicitWidth + 32)
                height: emptyLabel.implicitHeight + 18
                radius: 10
                color: skin.inset
                border.color: skin.strokeSubtle
                Text {
                    id: emptyLabel
                    objectName: "historyEmpty"
                    anchors.centerIn: parent
                    width: Math.min(implicitWidth, parent.width - 20)
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: archive.querying ? "正在查询历史数据…"
                        : archive.fields.length && !archive.selectedFields.length ? "点击「选择点位」查看采样明细"
                        : archive.summary || "该时间段内没有采样记录"
                    font.pixelSize: 13
                    color: skin.muted
                }
            }

            SampleDetails {
                anchors.left: table.right
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                headerHeight: timeCorner.height
                selected: card.hasSelection
            }

            TableView {
                id: table
                objectName: "historyTable"
                anchors.left: timeCorner.right
                anchors.top: timeCorner.bottom
                anchors.bottom: parent.bottom
                width: columns === 1 && contentWidth > 0 ? Math.min(viewport.dataWidth, contentWidth) : viewport.dataWidth
                clip: true
                model: archive.rows
                selectionModel: archive.sheet
                selectionBehavior: TableView.SelectCells
                // Qt 6.6 added the option to select disjoint ranges. This table uses one block.
                Component.onCompleted: {
                    if ("selectionMode" in table)
                        table.selectionMode = TableView.ContiguousSelection
                    refreshSingleWidth()
                }
                activeFocusOnTab: true
                editTriggers: TableView.NoEditTriggers
                function followCurrentCell() {
                    // Native keyboard navigation moves the current index and clears selection.
                    if (!card.hasSelection && currentRow >= 0 && currentColumn >= 0)
                        archive.sheet.selectBlock(currentRow, currentColumn, currentRow, currentColumn)
                }
                Keys.onPressed: event => {
                    if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down,
                         Qt.Key_Home, Qt.Key_End, Qt.Key_PageUp, Qt.Key_PageDown].includes(event.key)) {
                        Qt.callLater(table.followCurrentCell)
                        return
                    }
                    if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_A)
                        card.selectAll()
                    else if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_C)
                        card.copyCells(Boolean(event.modifiers & Qt.ShiftModifier))
                    else if (event.key === Qt.Key_Escape)
                        archive.sheet.clear()
                    else
                        return
                    event.accepted = true
                }
                SelectionRectangle {
                    target: table
                    selectionMode: SelectionRectangle.Drag
                    topLeftHandle: null
                    bottomRightHandle: null
                }
                Connections {
                    target: archive.rows
                    function onModelReset() {
                        table.clearColumnWidths()
                        table.refreshSingleWidth()
                    }
                    function onDataChanged() { table.refreshSingleWidth() }
                }
                property int singleWidth: 144
                function refreshSingleWidth() {
                    if (archive.rows.columnCount() === 1)
                        singleWidth = Math.max(144, archive.sheet.fittedWidth(0))
                }
                readonly property int cellWidth: columns === 1 ? singleWidth
                    : Math.max(144, Math.floor(viewport.dataWidth / Math.max(1, columns)))
                readonly property int cellHeight: 32
                property int hoverRow: -1
                property int hoverColumn: -1
                columnWidthProvider: column => {
                    const w = table.explicitColumnWidth(column)
                    const saved = w >= 0 ? w : archive.columnWidth(column)
                    return saved >= 0 ? saved : table.cellWidth
                }
                rowHeightProvider: () => table.cellHeight
                onCellWidthChanged: Qt.callLater(forceLayout)
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: SlimScrollBar {}
                ScrollBar.horizontal: SlimScrollBar {}
                delegate: Rectangle {
                    id: cell
                    required property int row
                    required property int column
                    required property string display
                    required property bool selected
                    required property bool current
                    required property bool triggered
                    required property string detail
                    implicitWidth: table.cellWidth
                    implicitHeight: table.cellHeight
                    color: triggered ? skin.badSoft : selected ? skin.accentSoft : cellHover.hovered ? skin.hover
                         : row === table.hoverRow ? skin.hover
                         : row % 2 === 1 ? (skin.dark ? "#1e1f23" : "#fafbfd") : skin.surface
                    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: skin.strokeSubtle }
                    Rectangle { anchors.bottom: parent.bottom; height: 1; width: parent.width; color: skin.strokeSubtle }
                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: 10; anchors.rightMargin: 16
                        text: parent.display
                        textFormat: Text.PlainText
                        font.pixelSize: 13; font.family: "Consolas"
                        color: parent.triggered ? skin.bad : text === "—" ? skin.muted : skin.text
                        verticalAlignment: Text.AlignVCenter
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideRight
                    }
                    Rectangle {
                        anchors.fill: parent
                        visible: cell.selected
                        color: "transparent"
                        border.width: cell.current ? 2 : 1
                        border.color: cell.current ? skin.accent : skin.accentStroke
                    }
                    TapHandler {
                        acceptedModifiers: Qt.NoModifier
                        onTapped: {
                            table.forceActiveFocus()
                            // TableView clears the old selection at the end of its tap handler.
                            Qt.callLater(archive.sheet.selectBlock, cell.row, cell.column, cell.row, cell.column)
                        }
                    }
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: point => {
                            table.forceActiveFocus()
                            if (!cell.selected)
                                archive.sheet.selectBlock(cell.row, cell.column, cell.row, cell.column)
                            cellMenu.popup(cell.mapToItem(card, point.position.x, point.position.y))
                        }
                    }
                    HoverHandler {
                        id: cellHover
                        onHoveredChanged: {
                            if (hovered) {
                                table.hoverRow = row
                                table.hoverColumn = column
                            } else if (table.hoverRow === row && table.hoverColumn === column) {
                                table.hoverRow = -1
                                table.hoverColumn = -1
                            }
                        }
                    }
                    ToolTip.visible: cellHover.hovered && !cellMenu.visible
                    ToolTip.delay: 400
                    ToolTip.text: detail
                }
            }
        }
    }
}
