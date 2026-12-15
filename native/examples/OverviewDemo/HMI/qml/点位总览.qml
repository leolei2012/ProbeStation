// 通用点位总览。绑定当前设备的全部点位，不要求固定的寄存器地址。
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Rectangle {
    id: panel
    objectName: "pointOverview"
    implicitWidth: 960
    implicitHeight: 500
    color: probe.dark ? "#151719" : "#f2f4f6"
    radius: 14
    clip: true

    readonly property color card: probe.dark ? "#202326" : "#ffffff"
    readonly property color selected: probe.dark ? "#30363a" : "#e3e8ed"
    readonly property color line: probe.dark ? "#32373c" : "#dfe3e8"
    readonly property color ink: probe.dark ? "#f2f4f6" : "#20282f"
    readonly property color muted: probe.dark ? "#9ea9b2" : "#626f79"
    readonly property color warn: probe.dark ? "#ff8d81" : "#bd3529"
    readonly property color good: probe.dark ? "#5eddb4" : "#02775a"
    readonly property bool live: probe.running && probe.online
    readonly property bool compact: width < 740 || height < 390
    readonly property int gap: compact ? 9 : 14
    readonly property string needle: findBox.text.trim().toLowerCase()
    readonly property var entries: probe.points
    readonly property var alarms: live ? entries.filter(p => !p.paused && p.alarm) : []
    readonly property var matches: {
        const source = onlyAlarms ? alarms : entries
        if (!needle.length) return source
        return source.filter(p => p.name.toLowerCase().includes(needle)
            || String(p.address).includes(needle)
            || hex(p.address).toLowerCase().includes(needle))
    }
    property bool raw: false
    property bool onlyAlarms: false

    function hex(address: int): string {
        return "0x" + address.toString(16).toUpperCase().padStart(4, "0")
    }
    function escaped(value: string): string {
        return value.replace(/&/g, "&amp;").replace(/</g, "&lt;")
    }
    component Caption: Text {
        color: panel.muted
        font.pixelSize: 12
        font.family: "Microsoft YaHei UI"
        textFormat: Text.PlainText
        elide: Text.ElideRight
    }
    component Tab: AbstractButton {
        id: tab
        property bool chosen: false
        property bool warning: false
        implicitHeight: 32
        implicitWidth: Math.max(label.implicitWidth + 24, 66)
        hoverEnabled: true
        contentItem: Caption {
            id: label
            text: tab.text
            font.pixelSize: 13
            color: tab.warning ? panel.warn : tab.chosen ? panel.ink : panel.muted
            font.weight: tab.chosen ? Font.DemiBold : Font.Normal
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
        }
        background: Rectangle {
            radius: 7
            color: tab.chosen || tab.hovered ? panel.selected : panel.card
            border.color: tab.chosen && tab.warning ? panel.warn
                : tab.chosen || tab.activeFocus ? panel.muted : panel.line
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: panel.compact ? 13 : 20
        spacing: panel.gap
        RowLayout {
            Layout.fillWidth: true
            spacing: 9
            Caption {
                text: probe.deviceName
                color: panel.ink
                font.weight: Font.DemiBold
                font.pixelSize: panel.compact ? 16 : 19
                Layout.maximumWidth: panel.width * .53
            }
            Caption {
                text: panel.matches.length === panel.entries.length ? panel.entries.length + " 个点位"
                    : panel.matches.length + " / " + panel.entries.length + " 个点位"
            }
            Item { Layout.fillWidth: true }
            Rectangle {
                implicitWidth: 8
                implicitHeight: 8
                radius: 4
                color: panel.live ? panel.good : panel.muted
            }
            Caption {
                text: panel.live ? "实时采集" : probe.running ? "离线 · 最后读数" : "已停止 · 最后读数"
                color: panel.live ? panel.good : panel.muted
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 7
            TextField {
                id: findBox
                Layout.fillWidth: true
                Layout.maximumWidth: 330
                Layout.minimumWidth: 90
                implicitHeight: 32
                leftPadding: 10
                rightPadding: 28
                color: panel.ink
                font.pixelSize: 13
                placeholderText: "搜索名称或地址"
                placeholderTextColor: panel.muted
                onTextEdited: grid.positionViewAtBeginning()
                Keys.onEscapePressed: clear()
                background: Rectangle {
                    color: panel.card
                    border.color: findBox.activeFocus ? panel.good : panel.line
                    radius: 7
                }
                AbstractButton {
                    visible: findBox.text.length > 0
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: parent.right
                    width: 27
                    height: parent.height
                    Accessible.name: "清空搜索"
                    contentItem: Caption {
                        text: "×"
                        font.pixelSize: 17
                        verticalAlignment: Text.AlignVCenter
                        horizontalAlignment: Text.AlignHCenter
                    }
                    onClicked: {
                        findBox.clear()
                        grid.positionViewAtBeginning()
                    }
                }
            }
            Item { Layout.fillWidth: true }
            Tab {
                text: "仅告警  " + panel.alarms.length
                warning: panel.alarms.length > 0
                chosen: panel.onlyAlarms
                onClicked: {
                    panel.onlyAlarms = !panel.onlyAlarms
                    grid.positionViewAtBeginning()
                }
            }
            Tab { text: "物理值"; chosen: !panel.raw; onClicked: panel.raw = false }
            Tab { text: "原始值"; chosen: panel.raw; onClicked: panel.raw = true }
        }
        GridView {
            id: grid
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.rightMargin: -panel.gap
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            readonly property int columns: Math.max(1, Math.floor(width / (panel.compact ? 202 : 232)))
            cellWidth: width / columns
            cellHeight: panel.compact ? 115 : 140
            // 只让点位总数驱动实例增减，读数刷新时保留滚动位置和卡片。
            model: panel.matches.length
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            delegate: Item {
                id: slot
                required property int index
                width: grid.cellWidth
                height: grid.cellHeight
                readonly property var point: panel.matches[index] || ({})
                readonly property bool active: panel.live && point.valid === true && !point.paused
                readonly property bool alert: panel.live && !point.paused && !!point.alarm
                readonly property string reading: !point.valid ? "—"
                    : (panel.raw ? point.raw : point.display) || "—"
                readonly property string stateText: {
                    if (alert) return point.alarm
                    if (point.paused) return "已暂停"
                    if (!point.valid) return panel.live ? "等待有效采样" : "暂无读数"
                    return panel.live ? "实时" : "最后读数"
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.bottomMargin: panel.gap
                    anchors.rightMargin: panel.gap
                    color: panel.card
                    radius: 11
                    border.color: slot.alert ? panel.warn : panel.line
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: panel.compact ? 10 : 14
                        spacing: 3
                        Caption {
                            text: slot.point.name || "未命名"
                            color: panel.ink
                            font.pixelSize: 14
                            font.weight: Font.Medium
                            Layout.fillWidth: true
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 6
                            Caption {
                                text: slot.reading
                                color: slot.alert ? panel.warn : slot.active ? panel.ink : panel.muted
                                font.family: "Consolas"
                                font.weight: Font.DemiBold
                                font.pixelSize: panel.compact ? 24 : 30
                                minimumPixelSize: 13
                                fontSizeMode: Text.HorizontalFit
                                elide: Text.ElideMiddle
                                Layout.maximumWidth: Math.max(30, slot.width - panel.gap
                                    - (panel.compact ? 28 : 36) - Math.min(unit.implicitWidth, slot.width * .33))
                            }
                            Caption {
                                id: unit
                                text: panel.raw || !slot.point.valid ? "" : slot.point.unit || ""
                                Layout.maximumWidth: slot.width * .33
                            }
                            Item { Layout.fillWidth: true }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Caption {
                                text: "S" + (slot.point.slave ?? "—") + "  FC" + (slot.point.fc ?? "—")
                                    + "  " + panel.hex(slot.point.address ?? 0)
                                font.family: "Consolas"
                                Layout.maximumWidth: (slot.width - panel.gap - (panel.compact ? 20 : 28)) * .67
                            }
                            Caption {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignRight
                                text: slot.stateText
                                color: slot.alert ? panel.warn : slot.active ? panel.good : panel.muted
                            }
                        }
                    }
                    HoverHandler { id: hover }
                    ToolTip.visible: hover.hovered
                    ToolTip.delay: 450
                    ToolTip.text: panel.escaped((slot.point.name || "") + "   " + slot.reading + "\n"
                        + slot.stateText + "   " + (slot.point.time || ""))
                }
            }
            Caption {
                anchors.centerIn: parent
                visible: !grid.count
                text: panel.onlyAlarms ? "没有匹配的告警" : "没有匹配的点位"
                font.pixelSize: 14
            }
        }
    }
}
