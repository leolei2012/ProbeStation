import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    objectName: "stationRoot"
    Theme { id: skin }
    color: skin.bg

    readonly property bool fullBoard: station.fullScreen && station.page === 1

    Connections {
        target: station
        function onToggleProjectNavigation() {
            if (root.fullBoard || station.deviceList.length === 0) return
            if (root.width + (station.sidebar ? station.sidebarWidth : 0) < 920) {
                if (picker.opened) picker.close()
                else {
                    pickerSearch.text = ""
                    picker.open()
                    pickerSearch.forceActiveFocus()
                }
            } else {
                station.sidebar = !station.sidebar
            }
        }
    }

    ListModel { id: reminders }
    Connections {
        target: hmi
        function onNotice(message) { reminders.append({ message: message }) }
    }
    Rectangle {
        id: notice
        objectName: "hmiNotice"
        visible: reminders.count > 0
        anchors { right: parent.right; top: parent.top; margins: 16 }
        z: 20
        width: Math.min(436, parent.width - 32)
        height: noticeRow.implicitHeight + 22
        radius: 11
        color: skin.dark ? "#25272d" : "#ffffff"
        border.color: skin.accentStroke
        clip: true
        Rectangle {
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom; leftMargin: 4; topMargin: 8; bottomMargin: 8 }
            width: 3
            radius: 1.5
            color: skin.accent
        }
        RowLayout {
            id: noticeRow
            anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 15; rightMargin: 12 }
            spacing: 10
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    text: "HMI 提醒"
                    color: skin.accent
                    font.pixelSize: 11; font.weight: Font.DemiBold
                }
                Text {
                    text: reminders.count ? reminders.get(0).message : ""
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                    color: skin.text
                }
            }
            ActionButton {
                objectName: "hmiNoticeDismiss"
                text: reminders.count > 1 ? "下一条 (" + (reminders.count - 1) + ")" : "知道了"
                compact: true
                primary: true
                onClicked: reminders.remove(0)
            }
        }
    }
    Popup {
        id: picker
        objectName: "projectPicker"
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.min(82, Math.round(parent.height * 0.11))
        width: Math.min(480, parent ? parent.width - 40 : 480)
        modal: true
        focus: true
        padding: 12
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        Overlay.modal: Rectangle { color: skin.overlayDim }
        background: Rectangle {
            color: skin.dark ? "#24252a" : "#ffffff"
            border.color: skin.stroke
            radius: 13
        }
        property var matches: {
            const needle = pickerSearch.text.trim().toLowerCase()
            const list = []
            for (const entry of station.deviceList) {
                const text = (entry.name + " " + entry.deviceName + " " + entry.endpoint).toLowerCase()
                if (!needle || text.includes(needle)) list.push(entry)
            }
            return list
        }
        contentItem: ColumnLayout {
            spacing: 8
            TextBox {
                id: pickerSearch
                searchable: true
                Layout.fillWidth: true
                placeholderText: "切换已打开的工程（输入名称或地址）…"
                Keys.onReturnPressed: {
                    const hit = picker.matches[pickerList.currentIndex] || picker.matches[0]
                    if (hit) { station.choose(hit.id); picker.close() }
                }
                Keys.onDownPressed: pickerList.incrementCurrentIndex()
                Keys.onUpPressed: pickerList.decrementCurrentIndex()
            }
            ListView {
                id: pickerList
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(280, Math.max(44, contentHeight))
                clip: true
                spacing: 2
                model: picker.matches
                currentIndex: 0
                ScrollBar.vertical: SlimScrollBar {}
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    width: pickerList.width
                    height: 44
                    radius: 8
                    color: index === pickerList.currentIndex ? skin.accentSoft : over.hovered ? skin.hover : "transparent"
                    border.width: index === pickerList.currentIndex ? 1 : 0
                    border.color: skin.accentStroke
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12; anchors.rightMargin: 12
                        spacing: 10
                        Rectangle {
                            implicitWidth: 8; implicitHeight: 8; radius: 4
                            readonly property var info: station.projectStates[modelData.id] || ({})
                            color: info.tone === "bad" ? skin.bad : info.tone === "warn" ? skin.warn : info.tone === "good" ? skin.good : skin.muted
                        }
                        Text {
                            text: modelData.name
                            textFormat: Text.PlainText
                            color: index === pickerList.currentIndex ? skin.accent : skin.text
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                        }
                        Text {
                            text: modelData.endpoint
                            textFormat: Text.PlainText
                            color: skin.muted
                            font.pixelSize: 11
                            font.family: "Consolas"
                            elide: Text.ElideMiddle
                            Layout.maximumWidth: 190
                        }
                    }
                    HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: { station.choose(modelData.id); picker.close() } }
                }
            }
            Text {
                visible: picker.matches.length === 0
                text: "没有匹配的已打开工程"
                color: skin.muted
                font.pixelSize: 12
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 6; Layout.bottomMargin: 6
            }
        }
    }

    Welcome {
        anchors.fill: parent
        visible: station.selected <= 0
    }

    Item {
        anchors.fill: parent
        visible: station.selected > 0
        Item {
            id: pageContent
            objectName: "pageContent"
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
                bottom: parent.bottom
                leftMargin: root.fullBoard ? 0 : 12
                rightMargin: root.fullBoard ? 0 : 12
                topMargin: root.fullBoard ? 0 : 8
                bottomMargin: root.fullBoard ? 0 : 8
            }
            Repeater {
                model: ["LivePage.qml", "BoardPage.qml", "HistoryPage.qml", "ExperimentPage.qml", "StoragePage.qml", "FirmwarePage.qml"]
                delegate: Loader {
                    required property int index
                    required property string modelData
                    anchors.fill: parent
                    active: station.selected > 0 && (station.page === index || status === Loader.Ready)
                    visible: station.selected > 0 && station.page === index
                    source: modelData
                }
            }
        }
    }
}
