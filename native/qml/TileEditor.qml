import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: editor
    objectName: "boardEditor"
    required property var accents
    required property int availableColumns
    Theme { id: skin }
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(960, parent ? parent.width - 24 : 960)
    height: Math.min(642, parent ? parent.height - 24 : 642)
    modal: true
    focus: true
    padding: 18
    closePolicy: Popup.CloseOnEscape
    Overlay.modal: Rectangle { color: skin.overlayDim }
    background: Rectangle {
        color: skin.dark ? "#24252a" : "#ffffff"
        border.color: skin.stroke
        radius: 15
    }

    property int editIndex: -1
    property string selectedKind: "value"
    property string selectedFile: ""
    property string pointKey: ""
    property string selectedAccent: "blue"
    property string submissionError: ""
    readonly property bool showLibrary: width >= 830
    readonly property bool narrow: width < 615
    readonly property bool timerMode: selectedKind === "timer"
    readonly property bool preset: selectedKind === "button" || (timerMode && operation.currentIndex === 1)
    readonly property bool hasPoint: selectedKind !== "note" && (!timerMode || preset)
    readonly property bool usesRange: ["level", "gauge", "qml"].includes(selectedKind)
    readonly property bool rangeOk: !usesRange || (minimum.text.trim() !== "" && maximum.text.trim() !== ""
        && isFinite(Number(minimum.text)) && isFinite(Number(maximum.text)) && isFinite(Number(maximum.text)-Number(minimum.text))
        && Number(maximum.text) > Number(minimum.text))
    readonly property var types: {
        const controls = [
            { kind: "button", label: "操作按钮", icon: "↗", group: "操作" },
            { kind: "timer", label: "定时器", icon: "◷", group: "操作" },
            { kind: "control", label: "手动输入值", icon: "✎", group: "操作" }
        ]
        const files = widgets.names.map(file => ({kind: "qml", file: file,
                          label: file.slice(0, -4), icon: "◇", group: "QML 组件"}))
        const basic = [
            { kind: "value", label: "数值卡片", icon: "#", group: "基础显示" },
            { kind: "gauge", label: "仪表盘", icon: "◴", group: "基础显示" },
            { kind: "level", label: "液位条", icon: "▥", group: "基础显示" },
            { kind: "status", label: "状态标签", icon: "●", group: "基础显示" },
            { kind: "trend", label: "趋势图", icon: "∿", group: "基础显示" },
            { kind: "note", label: "文字说明", icon: "T", group: "基础显示" }
        ]
        return controls.concat(files, basic)
    }
    readonly property int selectedType: types.findIndex(t => t.kind === selectedKind && (t.file || "") === selectedFile)
    readonly property var points: {
        const needle = search.text.trim().toLowerCase()
        return board.points.filter(p => !needle || p.text.toLowerCase().includes(needle))
    }
    readonly property var point: hasPoint ? points.find(p => p.key === pointKey) || null : null
    readonly property var draft: ({
        kind: selectedKind, widget: selectedFile, key: point ? point.key : "",
        raw: display.currentIndex === 1, title: titleField.text.trim(), text: noteField.text,
        minimum: usesRange && rangeOk ? Number(minimum.text) : 0,
        maximum: usesRange && rangeOk ? Number(maximum.text) : 100,
        span: spanBox.currentIndex + 1, color: selectedAccent,
        seconds: Number(seconds.text), writeOnFinish: timerMode && operation.currentIndex === 1,
        writeValue: target.text.trim(), caption: captionField.text.trim()
    })
    readonly property string errorMessage: {
        if (!visible) return ""
        if (selectedType < 0) return "此小组件文件不可用，请重新选择或导入"
        if (hasPoint && !point) return points.length ? "请选择绑定点位" : "没有匹配的点位"
        if (timerMode && (!/^[0-9]+$/.test(seconds.text) || draft.seconds < 1 || draft.seconds > 2147483647))
            return "请填写有效的正整数秒数"
        if (preset) {
            const error = board.presetError(pointKey, draft.writeValue)
            if (error) return error
        }
        if (selectedKind === "control" && !point.writable) return "请选择可写点位"
        if (selectedKind === "note" && !draft.text.trim() && !draft.title) return "请输入标题或说明内容"
        if (!rangeOk) return "请输入有效量程，最大值应大于最小值"
        return submissionError
    }
    readonly property string watchedKey: visible && point ? point.key : ""
    onWatchedKeyChanged: board.previewPoint(watchedKey, visible && selectedKind === "trend")
    onSelectedKindChanged: if (visible) board.previewPoint(watchedKey, selectedKind === "trend")
    onDraftChanged: submissionError = ""
    function chooseType(t) {
        if (!t) return
        selectedFile = t.file || ""
        selectedKind = t.kind
        if (editIndex < 0) spanBox.currentIndex = t.kind === "trend" ? 1 : 0
        if (hasPoint && !pointKey && points.length) pointKey = points[0].key
        if ((preset || selectedKind === "control") && !point?.writable) {
            const writable = points.find(p => p.writable)
            if (writable) pointKey = writable.key
        }
    }
    function configure(index, item) {
        editIndex = index
        widgets.scan()
        search.text = ""
        pointKey = item ? item.key || "" : (board.points[0]?.key || "")
        selectedFile = item ? item.widget || "" : (widgets.names.includes("数字读数.qml") ? "数字读数.qml" : "")
        selectedKind = item ? item.kind : selectedFile ? "qml" : "value"
        spanBox.currentIndex = Math.max(0, Number(item?.span || 1) - 1)
        display.currentIndex = item?.raw ? 1 : 0
        titleField.text = item?.title || ""
        noteField.text = item?.text || ""
        minimum.text = String(item?.minimum ?? 0)
        maximum.text = String(item?.maximum ?? 100)
        selectedAccent = item?.color || "blue"
        seconds.text = String(item?.seconds ?? 60)
        operation.currentIndex = item?.writeOnFinish ? 1 : 0
        target.text = item?.writeValue ?? "1"
        captionField.text = item?.caption || ""
        submissionError = ""
        open()
        form.contentY = 0
    }
    onOpened: {
        library.positionViewAtBeginning()
        if (editIndex >= 0 && selectedType >= 0)
            library.positionViewAtIndex(selectedType, ListView.Contain)
    }
    function commit() {
        if (errorMessage) return
        const quick = !board.editing
        if (quick) board.edit(false)
        if (!board.put(editIndex, draft) || (quick && !board.save(board.title))) {
            const problem = board.error || "无法保存组件"
            if (quick) board.cancelEdit()
            submissionError = problem
            return
        }
        close()
    }
    component LabelText: Text {
        color: skin.muted
        font.pixelSize: 12
        verticalAlignment: Text.AlignVCenter
    }

    contentItem: ColumnLayout {
        spacing: 13
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Rectangle { implicitWidth: 8; implicitHeight: 8; radius: 4; color: skin.accent }
            Text {
                Layout.fillWidth: true
                text: editor.editIndex >= 0 ? "编辑小组件" : "添加小组件"
                font.pixelSize: 16; font.weight: Font.DemiBold; color: skin.text
                elide: Text.ElideRight
            }
            ActionButton {
                objectName: "tileWidgetImport"
                text: "导入 QML 文件…"
                compact: true
                onClicked: {
                    const name = widgets.importFile()
                    if (name) {
                        editor.chooseType({kind:"qml", file:name})
                        library.positionViewAtIndex(editor.selectedType, ListView.Contain)
                    }
                }
            }
            ActionButton {
                objectName: "tileWidgetScan"
                text: "刷新"
                compact: true; subtle: true
                onClicked: widgets.scan()
            }
            ActionButton {
                id: closeEditorBtn
                compact: true; subtle: true
                implicitWidth: 28; implicitHeight: 28; horizontalPadding: 0
                Accessible.name: "关闭"
                onClicked: editor.close()
                contentItem: Item {
                    Canvas {
                        anchors.centerIn: parent; width: 12; height: 12
                        property color ink: closeEditorBtn.hovered ? skin.text : skin.muted
                        onInkChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d"); ctx.reset()
                            ctx.strokeStyle = ink; ctx.lineWidth = 1.6; ctx.lineCap = "round"
                            ctx.beginPath()
                            ctx.moveTo(2.5, 2.5); ctx.lineTo(9.5, 9.5)
                            ctx.moveTo(9.5, 2.5); ctx.lineTo(2.5, 9.5)
                            ctx.stroke()
                        }
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: skin.strokeSubtle }
        RowLayout {
            Layout.fillHeight: true
            Layout.fillWidth: true
            spacing: 16
            Rectangle {
                visible: editor.showLibrary
                Layout.preferredWidth: 166
                Layout.fillHeight: true
                radius: 10
                color: skin.inset
                border.color: skin.strokeSubtle
                clip: true

                ListView {
                    id: library
                    objectName: "tileLibrary"
                    anchors.fill: parent
                    anchors.margins: 6
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: editor.types
                    spacing: 2
                    currentIndex: -1
                    ScrollBar.vertical: SlimScrollBar {}
                    delegate: Column {
                        required property var modelData
                        required property int index
                        width: library.width - (library.contentHeight > library.height ? 8 : 0)
                        LabelText {
                            visible: index === 0 || editor.types[index - 1]?.group !== modelData.group
                            text: modelData.group
                            leftPadding: 8; topPadding: index === 0 ? 2 : 8; bottomPadding: 4
                            font.pixelSize: 11; font.weight: Font.DemiBold
                        }
                        AbstractButton {
                            id: typeButton
                            objectName: "tileKind_" + (modelData.file || modelData.kind)
                            readonly property bool chosen: index === editor.selectedType
                            height: 31; width: parent.width
                            hoverEnabled: true
                            text: modelData.label
                            onClicked: editor.chooseType(modelData)
                            background: Rectangle {
                                radius: 7
                                color: typeButton.chosen ? skin.accentSoft : typeButton.hovered ? skin.hover : "transparent"
                                border.width: typeButton.chosen || typeButton.visualFocus ? 1 : 0
                                border.color: typeButton.visualFocus ? skin.accent : skin.accentStroke
                                Rectangle {
                                    visible: typeButton.chosen
                                    x: 3; anchors.verticalCenter: parent.verticalCenter
                                    width: 3; height: 14; radius: 1.5
                                    color: skin.accent
                                }
                            }
                            contentItem: RowLayout {
                                spacing: 8
                                Canvas {
                                    Layout.leftMargin: 10
                                    Layout.preferredWidth: 14; Layout.preferredHeight: 14
                                    property string kind: modelData.kind
                                    property color ink: typeButton.chosen ? skin.accent : typeButton.hovered ? skin.text : skin.muted
                                    onKindChanged: requestPaint()
                                    onInkChanged: requestPaint()
                                    onPaint: {
                                        const ctx = getContext("2d"); ctx.reset()
                                        ctx.strokeStyle = ink; ctx.fillStyle = ink
                                        ctx.lineWidth = 1.35; ctx.lineCap = "round"; ctx.lineJoin = "round"
                                        ctx.beginPath()
                                        if (kind === "button") {
                                            ctx.roundedRect(1.5, 3.5, 11, 7, 2.2, 2.2)
                                            ctx.moveTo(5.5, 7); ctx.lineTo(8.5, 7)
                                        } else if (kind === "timer") {
                                            ctx.arc(7, 7.6, 4.8, 0, Math.PI * 2)
                                            ctx.moveTo(7, 5); ctx.lineTo(7, 7.6); ctx.lineTo(9.2, 8.8)
                                            ctx.moveTo(5.4, 1.5); ctx.lineTo(8.6, 1.5)
                                        } else if (kind === "control") {
                                            ctx.moveTo(2, 4.5); ctx.lineTo(12, 4.5)
                                            ctx.moveTo(2, 9.5); ctx.lineTo(12, 9.5)
                                            ctx.stroke()
                                            ctx.beginPath(); ctx.arc(5.5, 4.5, 1.6, 0, Math.PI * 2); ctx.fill()
                                            ctx.beginPath(); ctx.arc(9.2, 9.5, 1.6, 0, Math.PI * 2); ctx.fill()
                                            return
                                        } else if (kind === "qml") {
                                            ctx.moveTo(7, 1.5); ctx.lineTo(12.2, 7); ctx.lineTo(7, 12.5); ctx.lineTo(1.8, 7); ctx.closePath()
                                        } else if (kind === "value") {
                                            ctx.moveTo(5, 2.2); ctx.lineTo(3.8, 11.8)
                                            ctx.moveTo(10.2, 2.2); ctx.lineTo(9, 11.8)
                                            ctx.moveTo(2.2, 5.2); ctx.lineTo(11.8, 5.2)
                                            ctx.moveTo(1.8, 8.8); ctx.lineTo(11.4, 8.8)
                                        } else if (kind === "gauge") {
                                            ctx.arc(7, 9.2, 5.2, Math.PI, Math.PI * 2)
                                            ctx.moveTo(7, 9.2); ctx.lineTo(10.2, 6)
                                        } else if (kind === "level") {
                                            ctx.roundedRect(4.5, 1.6, 5, 10.8, 1.5, 1.5)
                                            ctx.stroke()
                                            ctx.fillRect(5.7, 6.2, 2.6, 4.9)
                                            return
                                        } else if (kind === "status") {
                                            ctx.arc(7, 7, 5, 0, Math.PI * 2)
                                            ctx.stroke()
                                            ctx.beginPath(); ctx.arc(7, 7, 2.2, 0, Math.PI * 2); ctx.fill()
                                            return
                                        } else if (kind === "trend") {
                                            ctx.moveTo(1.5, 9.8); ctx.lineTo(4.8, 6.4); ctx.lineTo(7.4, 8.2); ctx.lineTo(12.4, 3.2)
                                        } else {
                                            ctx.moveTo(2.5, 3.5); ctx.lineTo(11.5, 3.5)
                                            ctx.moveTo(2.5, 7); ctx.lineTo(11.5, 7)
                                            ctx.moveTo(2.5, 10.5); ctx.lineTo(8.5, 10.5)
                                        }
                                        ctx.stroke()
                                    }
                                }
                                Text {
                                    Layout.fillWidth: true; Layout.rightMargin: 6
                                    color: typeButton.chosen ? skin.accent : skin.text
                                    font.weight: typeButton.chosen ? Font.DemiBold : Font.Normal
                                    font.pixelSize: 13; text: modelData.label; elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                }
                            }
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                        }
                    }
                }
            }
            Flickable {
                id: form
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: fields.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: SlimScrollBar {}
                GridLayout {
                    id: fields
                    width: form.width - (form.contentHeight > form.height ? 10 : 0)
                    columns: editor.narrow ? 1 : 2
                    columnSpacing: 18; rowSpacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 354
                        Layout.minimumWidth: 0
                        Layout.alignment: Qt.AlignTop
                        spacing: 12
                        RowLayout {
                            visible: editor.showLibrary
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                text: editor.types[editor.selectedType]?.label || "文件不可用"
                                textFormat: Text.PlainText
                                color: skin.text; font.pixelSize: 15; font.weight: Font.DemiBold
                                Layout.fillWidth: true; elide: Text.ElideRight
                            }
                            Rectangle {
                                visible: editor.selectedType >= 0
                                implicitHeight: 20; radius: 10
                                implicitWidth: grpPill.implicitWidth + 12
                                color: skin.accentSoft
                                border.color: skin.accentStroke
                                Text {
                                    id: grpPill
                                    anchors.centerIn: parent
                                    text: editor.types[editor.selectedType]?.group || ""
                                    color: skin.accent; font.pixelSize: 10; font.weight: Font.Medium
                                }
                            }
                        }
                        ChoiceBox {
                            objectName: "tileType"
                            visible: !editor.showLibrary
                            Layout.fillWidth: true
                            model: editor.types.map(t => t.group + "  ·  " + t.label)
                            currentIndex: editor.selectedType
                            onActivated: i => editor.chooseType(editor.types[i])
                        }
                        GridLayout {
                            columns: 2
                            Layout.fillWidth: true
                            columnSpacing: 10; rowSpacing: 10
                            LabelText { text: "标题" }
                            TextBox {
                                id: titleField; objectName: "tileTitle"
                                Layout.fillWidth: true
                                placeholderText: editor.timerMode ? "定时器" : editor.hasPoint ? "默认使用点位名称" : "备注"
                            }
                            LabelText { visible: editor.timerMode; text: "倒计时" }
                            TextBox {
                                id: seconds; objectName: "tileSeconds"; visible: editor.timerMode
                                Layout.fillWidth: true; placeholderText: "时长（秒）"
                                rightPadding: 32
                                LabelText { anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter; text: "秒" }
                            }
                            LabelText { visible: editor.timerMode; text: "到点动作" }
                            ChoiceBox {
                                id: operation; objectName: "tileOperation"; visible: editor.timerMode
                                Layout.fillWidth: true; model: ["提醒我", "提醒并写入指定值"]
                            }
                            LabelText { visible: editor.hasPoint; text: "筛选点位" }
                            TextBox {
                                id: search; objectName: "tilePointSearch"
                                searchable: true
                                visible: editor.hasPoint; Layout.fillWidth: true
                                placeholderText: "按名称、分组或地址筛选…"
                                onTextEdited: {
                                    if (!editor.points.some(p => p.key === editor.pointKey))
                                        editor.pointKey = editor.points[0]?.key || ""
                                }
                            }
                            LabelText { visible: editor.hasPoint; text: "绑定点位" }
                            ChoiceBox {
                                id: pointBox; objectName: "tilePoint"
                                visible: editor.hasPoint; Layout.fillWidth: true
                                model: editor.points.map(p => p.text)
                                currentIndex: editor.points.findIndex(p => p.key === editor.pointKey)
                                onActivated: i => editor.pointKey = editor.points[i]?.key || ""
                            }
                            LabelText { visible: editor.selectedKind === "button"; text: "按钮文字" }
                            TextBox {
                                id: captionField; objectName: "tileCaption"; visible: editor.selectedKind === "button"
                                Layout.fillWidth: true; placeholderText: "例如 启动"
                            }
                            LabelText { visible: editor.preset; text: "写入原始值" }
                            TextBox {
                                id: target; objectName: "tileTarget"; visible: editor.preset
                                Layout.fillWidth: true; placeholderText: editor.point?.type || "请输入原始值"
                            }
                            LabelText { visible: editor.hasPoint && !editor.preset && editor.selectedKind !== "control"; text: "显示数值" }
                            ChoiceBox {
                                id: display; objectName: "tileDisplay"
                                visible: editor.hasPoint && !editor.preset && editor.selectedKind !== "control"
                                Layout.fillWidth: true; model: ["物理值（含单位）", "原始值"]
                            }
                            LabelText { visible: editor.usesRange; text: "显示范围" }
                            RowLayout {
                                visible: editor.usesRange; Layout.fillWidth: true; spacing: 6
                                TextBox { id: minimum; objectName: "tileMinimum"; Layout.fillWidth: true; Layout.minimumWidth: 0; placeholderText: "最小值" }
                                LabelText { text: "至" }
                                TextBox { id: maximum; objectName: "tileMaximum"; Layout.fillWidth: true; Layout.minimumWidth: 0; placeholderText: "最大值" }
                            }
                            LabelText { text: "组件宽度" }
                            ChoiceBox {
                                id: spanBox; objectName: "tileWidth"
                                Layout.fillWidth: true
                                model: ["1 列", "2 列", "3 列", "4 列"]
                            }
                            LabelText { visible: editor.selectedKind === "note"; text: "说明内容"; Layout.alignment: Qt.AlignTop }
                            Rectangle {
                                visible: editor.selectedKind === "note"
                                Layout.fillWidth: true; implicitHeight: 106
                                color: skin.inset; border.color: noteField.activeFocus ? skin.accent : skin.stroke; radius: 8
                                ScrollView {
                                    anchors.fill: parent; anchors.margins: 6; clip: true
                                    ScrollBar.vertical: SlimScrollBar {}
                                    TextArea {
                                        id: noteField; objectName: "tileNote"; font.pixelSize: 13
                                        wrapMode: TextEdit.Wrap; textFormat: TextEdit.PlainText; color: skin.text
                                        placeholderText: "操作要点、实验说明等"; placeholderTextColor: skin.muted; background: null
                                    }
                                }
                            }
                            LabelText { text: "主题色" }
                            Row {
                                spacing: 8
                                Repeater {
                                    model: editor.accents
                                    delegate: AbstractButton {
                                        required property var modelData
                                        required property int index
                                        objectName: "tileAccent" + index
                                        width: 23; height: 23
                                        Accessible.name: modelData.label
                                        background: Rectangle {
                                            radius: width / 2; color: modelData.color
                                            border.width: editor.selectedAccent === modelData.key ? 2 : 0
                                            border.color: skin.text
                                            Rectangle {
                                                visible: editor.selectedAccent === modelData.key
                                                anchors.centerIn: parent; width: 7; height: 7; radius: 4; color: "#ffffff"
                                            }
                                        }
                                        onClicked: editor.selectedAccent = modelData.key
                                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                                    }
                                }
                            }
                        }
                        Rectangle {
                            readonly property string noteText: editor.selectedKind === "qml"
                                ? (projects.path ? "保存界面时，组件文件会复制到工程的 HMI/widgets 目录。" : "首次保存工程时会一并复制组件文件。")
                                : editor.timerMode ? "手动开始计时，切换页面后继续；关闭工程会取消计时。"
                                : editor.selectedKind === "button" ? "运行时点击按钮，会直接向绑定点位写入原始值。"
                                : editor.selectedKind === "control" ? "点击后打开写入窗口，可手动输入不同的值。" : ""
                            visible: noteText !== ""
                            Layout.fillWidth: true
                            implicitHeight: tipRow.implicitHeight + 14
                            radius: 8
                            color: skin.inset
                            border.color: skin.strokeSubtle
                            RowLayout {
                                id: tipRow
                                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 10; rightMargin: 10 }
                                spacing: 7
                                Rectangle { implicitWidth: 5; implicitHeight: 5; radius: 2.5; color: skin.accent; Layout.alignment: Qt.AlignTop; Layout.topMargin: 5 }
                                LabelText {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    lineHeight: 1.32
                                    font.pixelSize: 12
                                    textFormat: Text.PlainText
                                    text: parent.parent.noteText
                                }
                            }
                        }
                    }
                    TilePreview {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 336
                        Layout.minimumWidth: 0
                        Layout.preferredHeight: 362
                        Layout.alignment: Qt.AlignTop
                        active: editor.visible
                        point: editor.point
                        draft: editor.draft
                        validRange: editor.rangeOk
                        columns: editor.availableColumns
                        accent: (editor.accents.find(a => a.key === editor.selectedAccent) || editor.accents[0]).color
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: skin.strokeSubtle }
        RowLayout {
            spacing: 9
            Text {
                objectName: "tileError"; Layout.fillWidth: true; wrapMode: Text.Wrap
                maximumLineCount: 2; elide: Text.ElideRight; font.pixelSize: 12
                color: skin.bad; text: editor.errorMessage; textFormat: Text.PlainText
            }
            ActionButton { objectName: "tileCancel"; text: "取消"; onClicked: editor.close() }
            ActionButton {
                objectName: "tileApply"
                text: editor.editIndex >= 0 ? "更新组件" : "添加到 HMI"
                primary: true
                enabled: editor.errorMessage === ""
                onClicked: editor.commit()
            }
        }
    }
}
