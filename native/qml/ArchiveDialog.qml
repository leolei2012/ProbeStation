import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: dialog
    Theme { id: skin }
    property string uid: ""
    property string contextText: ""
    function edit(record) {
        uid = record ? record.uid : ""
        titleField.text = record ? record.title : ""
        notes.text = record ? record.notes : ""
        locked.checked = record ? record.locked : true
        contextText = record ? record.device + "\n" + record.period
                             : station.deviceName + "\n" + archive.beginText + "  →  " + archive.endText
        open()
        titleField.forceActiveFocus()
        titleField.selectAll()
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(496, parent ? parent.width - 38 : 496)
    modal: true
    focus: true
    padding: 22
    closePolicy: Popup.CloseOnEscape
    Overlay.modal: Rectangle { color: skin.overlayDim }
    background: Rectangle {
        color: skin.dark ? "#24252a" : "#ffffff"
        border.color: skin.stroke
        radius: 14
    }
    contentItem: ColumnLayout {
        spacing: 14
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Rectangle { implicitWidth: 8; implicitHeight: 8; radius: 4; color: skin.accent }
            Text {
                text: dialog.uid ? "编辑实验" : "存为实验"
                color: skin.text; font.pixelSize: 16; font.weight: Font.DemiBold
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: skin.strokeSubtle }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: ctxText.implicitHeight + 16
            radius: 8
            color: skin.inset
            border.color: skin.strokeSubtle
            Text {
                id: ctxText
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 12; rightMargin: 12 }
                text: dialog.contextText
                color: skin.textSecondary; font.pixelSize: 12; lineHeight: 1.45
                textFormat: Text.PlainText; wrapMode: Text.Wrap
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 5
            Text { text: "实验名称"; color: skin.muted; font.pixelSize: 12; font.weight: Font.Medium }
            TextBox {
                id: titleField
                objectName: "experimentName"
                Layout.fillWidth: true
                placeholderText: "例如：满载温升测试 #1"
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 5
            Text { text: "备注与实验条件"; color: skin.muted; font.pixelSize: 12; font.weight: Font.Medium }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 108
                color: notes.activeFocus ? skin.surface : skin.inset
                border.color: notes.activeFocus ? skin.accent : skin.stroke
                radius: 8
                Behavior on border.color { ColorAnimation { duration: 100 } }
                ScrollView {
                    anchors.fill: parent
                    anchors.margins: 6
                    clip: true
                    TextArea {
                        id: notes
                        font.pixelSize: 13
                        placeholderText: "记录环境温度、工况或关键观察…"
                        wrapMode: TextEdit.Wrap
                        textFormat: TextEdit.PlainText
                        color: skin.text
                        placeholderTextColor: skin.muted
                        background: null
                    }
                }
            }
        }
        ArchiveCheck {
            id: locked
            text: "锁定实验，清理数据时保留这段采样"
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            ActionButton { text: "取消"; onClicked: dialog.close() }
            ActionButton {
                objectName: "saveExperiment"
                text: "保存"
                primary: true
                enabled: titleField.text.trim().length > 0
                onClicked: {
                    archive.saveExperiment(dialog.uid, titleField.text, notes.text, locked.checked)
                    dialog.close()
                }
            }
        }
    }
}
