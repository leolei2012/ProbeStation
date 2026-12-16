import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: picker
    Theme { id: skin }
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    Overlay.modal: Rectangle { color: skin.overlayDim }

    // Keep the list and its scroll position stable when the chart reloads after a check.
    required property var points
    required property var selection
    required property string hint
    property bool showCoverage: false
    property string prefix: "overlay"
    property string title: "选择点位"
    signal selectionEdited(var indices)
    readonly property string query: search.text.trim().toLowerCase()
    readonly property var matches: query ? points.filter(p =>
        p.name.toLowerCase().includes(query) || p.source.toLowerCase().includes(query)) : points
    readonly property var selected: new Set(selection)
    readonly property int checkedMatches: matches.reduce((n, p) =>
        n + (selected.has(p.fieldIndex) ? 1 : 0), 0)

    // Filtering should not move the popup or change the number of columns.
    readonly property bool many: points.length > 10
    readonly property int columns: many && width >= 840 ? 2 : 1
    readonly property bool compact: parent && parent.height < 510
    readonly property int rowHeight: compact ? 34 : 38
    readonly property int gap: compact ? 8 : 12
    padding: compact ? 12 : 18
    width: Math.min(many ? 1060 : 780, parent ? parent.width - 32 : 780)
    height: Math.min(parent ? parent.height - 24 : 780,
                     2 * padding + 3 * gap + 1 + heading.implicitHeight + actions.implicitHeight
                     + 12 + Math.min(18, Math.ceil(points.length / columns)) * rowHeight)
    onAboutToShow: search.clear()
    onOpened: {
        list.positionViewAtBeginning()
        search.forceActiveFocus()
    }
    onPointsChanged: if (visible && !points.length) close()
    onQueryChanged: list.positionViewAtBeginning()

    function changeSelection(indices, on) {
        const next = new Set(selection)
        for (const i of indices) {
            if (on) next.add(i)
            else next.delete(i)
        }
        selectionEdited(Array.from(next))
    }

    background: Rectangle {
        objectName: picker.prefix + "Panel"
        color: skin.dark ? "#24252a" : skin.surface
        border.color: skin.stroke
        radius: 14
    }

    contentItem: ColumnLayout {
        spacing: picker.gap
        RowLayout {
            id: heading
            Layout.fillWidth: true
            spacing: 10
            Rectangle { implicitWidth: 8; implicitHeight: 8; radius: 4; color: skin.accent }
            Text {
                text: picker.title
                font.pixelSize: 16; font.weight: Font.DemiBold; color: skin.text
            }
            TextBox {
                id: search
                objectName: picker.prefix + "Search"
                Layout.fillWidth: true
                Layout.maximumWidth: 440
                Layout.minimumWidth: 60
                searchable: true
                placeholderText: width < 244 ? "搜索点位" : "搜索点位名称、站号、功能码或地址"
            }
            Item { Layout.fillWidth: true; Layout.preferredWidth: 0 }
            Rectangle {
                implicitHeight: 24; radius: 12
                implicitWidth: ovCount.implicitWidth + 16
                color: skin.accentSoft
                border.color: skin.accentStroke
                Text {
                    id: ovCount
                    anchors.centerIn: parent
                    text: "已选 " + picker.selected.size
                          + " / " + picker.points.length
                    color: skin.accent; font.pixelSize: 12; font.family: "Consolas"; font.weight: Font.DemiBold
                }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: skin.strokeSubtle }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: skin.inset
            border.color: skin.strokeSubtle
            radius: 10
            HoverHandler { id: listHover }
            Rectangle {
                visible: picker.columns > 1 && list.count > 1
                x: list.x + list.cellWidth - 2
                y: 8; width: 1; height: parent.height - 16
                color: skin.stroke
            }
            GridView {
                id: list
                objectName: picker.prefix + "List"
                anchors.fill: parent; anchors.margins: 6
                clip: true
                cellWidth: Math.floor((width - 8) / picker.columns)
                cellHeight: picker.rowHeight
                model: picker.matches
                readonly property var pointed: {
                    if (!listHover.hovered) return null
                    const pos = listHover.point.position
                    const i = indexAt(pos.x - x + contentX, pos.y - y + contentY)
                    return i >= 0 ? picker.matches[i] : null
                }
                ScrollBar.vertical: SlimScrollBar {}
                delegate: ArchiveCheck {
                    id: point
                    required property var modelData
                    readonly property int fieldIndex: modelData.fieldIndex
                    objectName: picker.prefix + "Point" + fieldIndex
                    width: list.cellWidth - 4
                    height: list.cellHeight - 2
                    horizontalPadding: 10
                    text: modelData.name + " · " + modelData.source
                    checked: picker.selected.has(fieldIndex)
                    onToggled: picker.changeSelection([fieldIndex], checked)
                    contentItem: RowLayout {
                        spacing: 10
                        Item { Layout.preferredWidth: point.indicator.width }
                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: point.modelData.name
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            font.pixelSize: 14
                            color: point.checked ? skin.accent : skin.text
                        }
                        Text {
                            visible: !picker.showCoverage || point.width >= 370
                            text: point.modelData.source
                            font.family: "Consolas"; font.pixelSize: 13
                            color: skin.textSecondary
                        }
                        Text {
                            visible: point.width >= 480 || picker.showCoverage
                            text: point.width >= 600 ? point.modelData.latest : point.modelData.latest.slice(-12)
                            font.family: "Consolas"; font.pixelSize: 12
                            color: skin.muted
                        }
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: !list.count
                text: "没有匹配的点位"
                color: skin.muted; font.pixelSize: 13
            }
        }
        RowLayout {
            id: actions
            Layout.fillWidth: true
            spacing: 8
            ActionButton {
                objectName: picker.prefix + "SelectAll"
                text: picker.query ? "全选匹配项" : "全选"
                enabled: picker.checkedMatches < picker.matches.length
                onClicked: picker.changeSelection(picker.matches.map(p => p.fieldIndex), true)
            }
            ActionButton {
                objectName: picker.prefix + "Clear"
                text: picker.query ? "清除匹配项" : "清空选择"
                subtle: true
                enabled: picker.checkedMatches > 0
                onClicked: picker.changeSelection(picker.matches.map(p => p.fieldIndex), false)
            }
            Text {
                objectName: picker.prefix + "Info"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 0
                horizontalAlignment: Text.AlignHCenter
                textFormat: Text.PlainText
                text: list.pointed ? list.pointed.name + "   ·   " + (picker.showCoverage ? list.pointed.source : list.pointed.latest) :
                      picker.query ? "匹配 " + list.count + " 个点位" :
                      width >= 210 ? picker.hint : ""
                color: list.pointed ? skin.textSecondary : skin.muted
                font.pixelSize: 12; elide: Text.ElideMiddle
            }
            ActionButton {
                objectName: picker.prefix + "Done"
                text: "完成"
                primary: true
                onClicked: picker.close()
            }
        }
    }
}
