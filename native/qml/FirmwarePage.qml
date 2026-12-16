import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    objectName: "firmwarePage"
    Theme { id: skin }
    property var files: []
    property var info: ({})
    property var task: ({})
    property string selectedFile: ""
    readonly property bool narrow: width < 700
    readonly property bool busy: !!task.busy
    readonly property bool thisProject: task.device_id === station.selected
    readonly property bool showProgress: !!task.device_id && (thisProject || busy)
    readonly property string problem: {
        if (busy) return ""
        if (task.reason) return task.reason
        if (!info.sha256) return "请先选择有效的 BIN 固件"
        if (!unit.acceptableInput || !chunk.acceptableInput) return "请填写有效的站号和分块大小"
        if (info.bytes > Number(chunk.text) * 65535) return "分块过小，请调大每包字节数"
        return ""
    }

    function selectFile(name) {
        selectedFile = name
        info = name ? station.firmwareInfo(name) : ({})
    }
    function reload(preferred) {
        files = station.firmwareFiles()
        const name = preferred || selectedFile
        selectFile(files.some(f => f.file === name) ? name : (files[0]?.file || ""))
    }
    function refreshTarget() {
        task = station.firmwareStatus()
        unit.text = String(task.unit || 1)
        chunk.text = "128"
        reload()
    }
    Component.onCompleted: refreshTarget()
    onVisibleChanged: if (visible && unit) refreshTarget()
    Connections {
        target: station
        function onSelectionChanged() {
            page.selectedFile = ""
            if (page.visible) page.refreshTarget()
        }
        function onStateChanged() { if (page.visible) page.task = station.firmwareStatus() }
        function onFirmwareChanged() { if (page.visible) page.task = station.firmwareStatus() }
        function onFirmwareLibraryChanged() { if (page.visible) page.reload() }
    }
    component Heading: Text {
        textFormat: Text.PlainText
        color: skin.text
        font.pixelSize: 15
        font.weight: Font.DemiBold
        elide: Text.ElideRight
    }
    component Hint: Text {
        textFormat: Text.PlainText
        color: skin.muted
        font.pixelSize: 12
    }
    component Rule: Rectangle {
        Layout.fillWidth: true
        implicitHeight: 1
        color: skin.strokeSubtle
    }

    Flickable {
        id: scroll
        anchors.fill: parent
        contentWidth: width
        contentHeight: grid.implicitHeight + 8
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: SlimScrollBar {}

        GridLayout {
            id: grid
            width: parent.width - (scroll.contentHeight > scroll.height ? 12 : 0)
            columns: page.narrow ? 1 : 2
            columnSpacing: 12
            rowSpacing: 12

            // Left Card: Firmware Library
            Rectangle {
                radius: 12
                color: skin.surface
                border.color: skin.stroke
                Layout.fillWidth: true
                Layout.preferredWidth: grid.width * 0.42
                Layout.minimumWidth: Math.min(288, grid.width)
                Layout.alignment: Qt.AlignTop
                implicitHeight: library.implicitHeight + 36

                ColumnLayout {
                    id: library
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 18 }
                    spacing: 12

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Rectangle { implicitWidth: 7; implicitHeight: 7; radius: 3.5; color: skin.accent }
                        Heading { text: "固件库" }
                        Rectangle {
                            implicitHeight: 20; radius: 10
                            implicitWidth: libCnt.implicitWidth + 12
                            color: skin.inset
                            border.color: skin.strokeSubtle
                            Text {
                                id: libCnt
                                anchors.centerIn: parent
                                text: String(page.files.length)
                                color: skin.muted; font.pixelSize: 11; font.family: "Consolas"; font.weight: Font.DemiBold
                            }
                        }
                        Item { Layout.fillWidth: true }
                        ActionButton { compact: true; text: "刷新"; subtle: true; onClicked: page.reload() }
                        ActionButton {
                            objectName: "firmwareImport"
                            text: "导入 BIN…"; compact: true
                            enabled: !page.busy
                            onClicked: {
                                const name = station.importFirmware()
                                if (name) page.selectFile(name)
                            }
                        }
                    }

                    Rule {}

                    ListView {
                        id: list
                        objectName: "firmwareFiles"
                        Layout.fillWidth: true
                        Layout.preferredHeight: page.files.length ? Math.min(Math.max(152, page.height - 332), Math.max(152, count * 60)) : 152
                        clip: true
                        spacing: 6
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: SlimScrollBar {}
                        model: page.files
                        delegate: Rectangle {
                            required property var modelData
                            readonly property bool chosen: page.selectedFile === modelData.file
                            width: list.width - (list.contentHeight > list.height ? 8 : 0)
                            height: 54
                            radius: 9
                            color: chosen ? skin.accentSoft : hit.hovered ? skin.raised : skin.inset
                            border.color: chosen ? skin.accentStroke : skin.strokeSubtle

                            Rectangle {
                                visible: parent.chosen
                                x: 4; anchors.verticalCenter: parent.verticalCenter
                                width: 3; height: 22; radius: 1.5
                                color: skin.accent
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 13; anchors.rightMargin: 12
                                spacing: 10
                                Rectangle {
                                    implicitWidth: 32; implicitHeight: 22; radius: 5
                                    color: parent.parent.chosen ? skin.accent : skin.surface
                                    border.color: parent.parent.chosen ? skin.accent : skin.strokeSubtle
                                    Text {
                                        anchors.centerIn: parent
                                        text: "BIN"
                                        color: parent.parent.parent.chosen ? skin.accentText : skin.muted
                                        font.pixelSize: 10; font.family: "Consolas"; font.weight: Font.Bold
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 2
                                    Heading {
                                        text: modelData.file
                                        Layout.fillWidth: true; font.pixelSize: 13
                                        color: parent.parent.parent.chosen ? skin.accent : skin.text
                                        elide: Text.ElideMiddle
                                    }
                                    Hint {
                                        text: modelData.size + "   ·   " + modelData.date
                                        font.pixelSize: 11; font.family: "Consolas"
                                    }
                                }
                            }
                            HoverHandler { id: hit; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: page.selectFile(modelData.file) }
                        }
                        Column {
                            visible: list.count === 0
                            anchors.centerIn: parent
                            spacing: 6
                            Heading { anchors.horizontalCenter: parent.horizontalCenter; text: "还没有固件"; font.pixelSize: 14 }
                            Hint { text: "导入 .bin 文件后可查看 CRC32 / SHA-256 校验" }
                        }
                    }

                    // Recessed checksum verification card
                    Rectangle {
                        visible: !!page.selectedFile
                        Layout.fillWidth: true
                        implicitHeight: verifyCol.implicitHeight + 20
                        radius: 9
                        color: skin.inset
                        border.color: page.info.error ? skin.badStroke : skin.strokeSubtle
                        ColumnLayout {
                            id: verifyCol
                            anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 12; rightMargin: 10 }
                            spacing: 7
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Rectangle {
                                    implicitWidth: 6; implicitHeight: 6; radius: 3
                                    color: page.info.error ? skin.bad : skin.good
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: page.info.error || ("CRC32   " + Number(page.info.checksum || 0).toString(16).toUpperCase().padStart(8, "0"))
                                    textFormat: Text.PlainText
                                    color: page.info.error ? skin.bad : skin.text
                                    font.family: "Consolas"; font.pixelSize: 12; font.weight: Font.DemiBold
                                    wrapMode: Text.Wrap
                                }
                                ActionButton {
                                    text: "移除"; danger: true; subtle: true; compact: true
                                    implicitHeight: 24
                                    enabled: !page.busy && !!page.info.sha256
                                    onClicked: station.firmwareAction("remove", page.selectedFile, page.info.sha256, 0, 0)
                                }
                            }
                            Hint { visible: !!page.info.sha256; text: "SHA-256 摘要"; font.pixelSize: 11 }
                            TextEdit {
                                Layout.fillWidth: true
                                visible: !!page.info.sha256
                                Layout.maximumWidth: Math.ceil(hashMetrics.advanceWidth("0".repeat(32))) + 2
                                FontMetrics { id: hashMetrics; font.family: "Consolas"; font.pixelSize: 12 }
                                text: page.info.sha256 || ""
                                wrapMode: TextEdit.WrapAnywhere
                                color: skin.textSecondary
                                font.family: "Consolas"; font.pixelSize: 12
                                readOnly: true
                                selectByMouse: true
                            }
                        }
                    }

                    Hint { text: "本机固件库由所有工程共用"; font.pixelSize: 11; Layout.fillWidth: true; wrapMode: Text.Wrap }
                }
            }

            // Right Card: Device OTA Upgrade Console
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredWidth: grid.width * 0.58
                Layout.minimumWidth: 0
                Layout.alignment: Qt.AlignTop
                implicitHeight: details.implicitHeight + 36
                radius: 12
                color: skin.surface
                border.color: skin.stroke

                ColumnLayout {
                    id: details
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 18 }
                    spacing: 13

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Rectangle { implicitWidth: 7; implicitHeight: 7; radius: 3.5; color: skin.good }
                        Heading { text: "设备升级"; Layout.fillWidth: true }
                        Rectangle {
                            implicitHeight: 22; radius: 11
                            implicitWidth: modeBadge.implicitWidth + 14
                            color: page.busy ? skin.accentSoft : skin.inset
                            border.color: page.busy ? skin.accentStroke : skin.strokeSubtle
                            Text {
                                id: modeBadge
                                anchors.centerIn: parent
                                text: page.busy ? "IAP 传输中" : "Modbus IAP"
                                color: page.busy ? skin.accent : skin.muted
                                font.pixelSize: 11; font.family: "Consolas"; font.weight: Font.Medium
                            }
                        }
                    }

                    Rule {}

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: targetBox.implicitHeight + 20
                        radius: 9
                        color: skin.inset
                        border.color: skin.strokeSubtle
                        ColumnLayout {
                            id: targetBox
                            anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 13; rightMargin: 13 }
                            spacing: 4
                            Hint { text: "目标设备"; font.pixelSize: 11 }
                            Heading { text: station.deviceName; Layout.fillWidth: true; font.pixelSize: 16 }
                            Hint { text: station.endpoint; font.family: "Consolas"; Layout.fillWidth: true; wrapMode: Text.Wrap }
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2; rowSpacing: 6; columnSpacing: 12
                        Hint { text: "从站地址  ·  1–247" }
                        Hint { text: "每包字节  ·  1–128" }
                        TextBox {
                            id: unit; objectName: "firmwareUnit"; Layout.fillWidth: true; Layout.minimumWidth: 0
                            font.family: "Consolas"
                            enabled: !page.busy
                            validator: IntValidator { bottom: 1; top: 247 }
                        }
                        TextBox {
                            id: chunk; objectName: "firmwareChunk"; Layout.fillWidth: true; Layout.minimumWidth: 0
                            font.family: "Consolas"
                            enabled: !page.busy
                            validator: IntValidator { bottom: 1; top: 128 }
                        }
                    }

                    Rule {}

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Hint { text: page.info.bytes ? "选定固件  ·  " + page.info.bytes + " 字节" : "选定固件" }
                        Heading {
                            text: page.selectedFile || "尚未选择"
                            font.pixelSize: 14; font.family: page.selectedFile ? "Consolas" : Qt.application.font.family
                            Layout.fillWidth: true; elide: Text.ElideMiddle
                        }
                    }

                    // Callout + Start action
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: startBar.implicitHeight + 18
                        radius: 9
                        color: page.problem ? skin.inset : skin.warnSoft
                        border.color: page.problem ? skin.strokeSubtle : skin.warnStroke
                        RowLayout {
                            id: startBar
                            anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 12; rightMargin: 10 }
                            spacing: 10
                            Hint {
                                text: page.problem || (page.busy ? "升级期间请保持连接与供电" : "请核对设备型号和站号，升级期间切勿断电")
                                Layout.fillWidth: true; wrapMode: Text.Wrap
                                color: page.problem ? skin.muted : skin.warn
                            }
                            ActionButton {
                                objectName: "firmwareStart"
                                visible: !page.busy
                                text: "开始升级…"; primary: true
                                enabled: !page.busy && !page.problem
                                onClicked: station.firmwareAction("upgrade", page.selectedFile, page.info.sha256, Number(unit.text), Number(chunk.text))
                            }
                        }
                    }

                    Rule {}

                    // Progress section
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Heading {
                            text: !page.showProgress ? "升级进度" : ({running:"正在升级", stopping:"正在停止", completed:"传输完成", failed:"升级失败", aborted:"升级已中止"})[page.task.state] || "升级进度"
                            font.pixelSize: 14
                            color: page.task.state === "failed" && page.showProgress ? skin.bad
                                 : page.task.state === "completed" && page.showProgress ? skin.good : skin.text
                            Layout.fillWidth: true
                        }
                        Text {
                            text: page.showProgress ? (page.task.progress || 0) + "%" : "暂无任务"
                            font.family: page.showProgress ? "Consolas" : Qt.application.font.family
                            font.pixelSize: page.showProgress ? 14 : 12
                            font.weight: page.showProgress ? Font.Bold : Font.Normal
                            color: page.task.state === "completed" && page.showProgress ? skin.good
                                 : page.task.state === "failed" && page.showProgress ? skin.bad : skin.muted
                        }
                        ActionButton {
                            text: "中止升级"; compact: true; danger: true
                            visible: page.busy && page.thisProject
                            enabled: page.task.state === "running"
                            onClicked: station.firmwareAction("abort", "", "", 0, 0)
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true; implicitHeight: 10; radius: 5
                        color: skin.inset; border.color: skin.strokeSubtle
                        Rectangle {
                            height: parent.height; radius: 5
                            width: page.showProgress ? parent.width * (page.task.progress || 0) / 100 : 0
                            color: page.task.state === "failed" ? skin.bad : page.task.state === "completed" ? skin.good : skin.accent
                            Rectangle {
                                visible: parent.width > 8
                                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 2 }
                                height: 2.5; radius: 1.25; color: "#ffffff"; opacity: 0.25
                            }
                        }
                    }

                    Hint {
                        visible: page.showProgress; Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.family: "Consolas"
                        text: (page.task.device || "") + "  ·  站 " + (page.task.slave_id || "") + "  ·  " + (page.task.file || "")
                    }
                    Hint {
                        visible: page.showProgress && !!page.task.message
                        text: page.task.message || ""
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        color: page.task.state === "failed" ? skin.bad : skin.textSecondary
                    }
                }
            }
        }
    }
}
