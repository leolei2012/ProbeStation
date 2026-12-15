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
                    Text {
                        id: value
                        width: parent.width
                        text: reading
                        textFormat: Text.PlainText
                        font.family: index < 3 ? "Consolas" : Qt.application.font.family
                        font.pixelSize: details.compact ? 13 : index < 2 ? 18 : 14
                        color: index === 3 ? (details.sample.alarm ? skin.bad : skin.textSecondary) : skin.text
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
