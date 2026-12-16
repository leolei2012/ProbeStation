import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Supplement a single point without adding columns to the selectable spreadsheet.
Item {
    id: details
    objectName: "sampleDetails"
    required property int headerHeight
    readonly property var sample: archive.currentSample
    required property bool selected
    readonly property int fieldsAcross: width >= 580 && height < 172 ? 4 : 2
    readonly property bool compact: width < 410 || height < 190
    visible: width >= 264 && height >= headerHeight + 38 * (4 / fieldsAcross) && !!sample.time
    clip: true
    Theme { id: skin }

    Rectangle {
        id: header
        width: parent.width
        height: details.headerHeight
        color: skin.inset
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: details.compact ? 12 : 18
            anchors.rightMargin: anchors.leftMargin
            spacing: details.compact ? 6 : 12
            Text {
                text: details.selected ? "当前行" : "最新采样"
                color: skin.textSecondary
                font.pixelSize: 12; font.weight: Font.DemiBold
            }
            Text {
                objectName: "sampleDetailTime"
                text: details.sample.time || ""
                font.family: "Consolas"; font.pixelSize: 12
                color: skin.textSecondary
            }
            Text {
                Layout.fillWidth: true
                text: details.width > 440 ? [details.sample.name, details.sample.source].filter(Boolean).join("   ·   ") : ""
                textFormat: Text.PlainText
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignRight
                color: skin.muted; font.pixelSize: 11
            }
        }
        Rectangle {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: 1; color: skin.stroke
        }
    }

    Grid {
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        width: parent.width
        columns: details.fieldsAcross
        Repeater {
            model: ["原始值", "物理值", "原始字", "告警"]
            delegate: Item {
                required property string modelData
                required property int index
                width: parent.width / details.fieldsAcross
                height: parent.height / (4 / details.fieldsAcross)
                readonly property string reading: [details.sample.raw, details.sample.physical,
                    details.sample.words, details.sample.alarm || "无告警"][index] || "—"
                Column {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: details.compact ? 12 : 20
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: details.compact ? 2 : 6
                    Text {
                        text: modelData
                        color: skin.muted
                        font.pixelSize: 11
                    }
                    Rectangle {
                        visible: index === 3
                        height: details.compact ? 22 : 24
                        radius: height / 2
                        width: Math.min(parent.width, alarmText.implicitWidth + 18)
                        color: details.sample.alarm ? skin.badSoft : skin.inset
                        border.color: details.sample.alarm ? skin.badStroke : skin.strokeSubtle
                        Text {
                            id: alarmText
                            anchors.centerIn: parent
                            width: Math.min(implicitWidth, parent.width - 12)
                            text: reading
                            textFormat: Text.PlainText
                            font.pixelSize: details.compact ? 11 : 12
                            font.weight: details.sample.alarm ? Font.DemiBold : Font.Medium
                            color: details.sample.alarm ? skin.bad : skin.textSecondary
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            HoverHandler { id: alarmOver }
                            ToolTip.visible: alarmOver.hovered && alarmText.truncated
                            ToolTip.text: "<qt>" + reading.replace(/&/g, "&amp;").replace(/</g, "&lt;") + "</qt>"
                        }
                    }
                    Text {
                        id: value
                        visible: index !== 3
                        width: parent.width
                        text: reading
                        textFormat: Text.PlainText
                        font.family: "Consolas"
                        font.pixelSize: details.compact ? 13 : index < 2 ? 18 : 14
                        font.weight: index === 1 ? Font.DemiBold : Font.Normal
                        color: skin.text
                        elide: Text.ElideRight
                        HoverHandler { id: over }
                        ToolTip.visible: over.hovered && value.truncated
                        ToolTip.text: "<qt>" + reading.replace(/&/g, "&amp;").replace(/</g, "&lt;") + "</qt>"
                    }
                }
                Rectangle {
                    visible: (index + 1) % details.fieldsAcross !== 0
                    anchors.right: parent.right
                    width: 1; height: parent.height
                    color: skin.strokeSubtle
                }
                Rectangle {
                    visible: details.fieldsAcross === 2 && index < 2
                    anchors.bottom: parent.bottom
                    height: 1; width: parent.width
                    color: skin.strokeSubtle
                }
            }
        }
    }
}
