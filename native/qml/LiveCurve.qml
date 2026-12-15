import QtQuick
import QtQuick.Layouts
import ProbeStation 1.0

Rectangle {
    objectName: "liveCurveCard"
    Theme { id: skin }
    implicitHeight: 330
    color: skin.bg
    Rectangle {
        id: frame
        anchors { fill: parent; leftMargin: 12; rightMargin: 12; bottomMargin: 8 }
        color: skin.surface
        border.color: skin.stroke
        radius: 9
    }

    Plot {
        id: chart
        objectName: "livePlot"
        anchors.fill: frame; anchors.margins: 4
        visible: liveData.traceCount > 0
        Component.onCompleted: liveData.attachPlot(this)
    }
    // Subtle oscilloscope grid backdrop when no curve is selected
    Canvas {
        visible: liveData.traceCount === 0
        anchors.fill: frame
        property color gridCol: skin.strokeSubtle
        onGridColChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d"); ctx.reset()
            ctx.strokeStyle = gridCol; ctx.lineWidth = 1
            ctx.beginPath()
            for (let r = 1; r <= 3; r++) {
                const y = Math.round(height * r / 4) + 0.5
                ctx.moveTo(16, y); ctx.lineTo(width - 16, y)
            }
            for (let c = 1; c <= 7; c++) {
                const x = Math.round(width * c / 8) + 0.5
                ctx.moveTo(x, 12); ctx.lineTo(x, height - 12)
            }
            ctx.stroke()
        }
    }
    Rectangle {
        visible: liveData.traceCount === 0
        anchors.centerIn: parent
        height: emptyCurveCol.implicitHeight + 22
        width: Math.min(parent.width - 32, emptyCurveCol.implicitWidth + 36)
        radius: 10
        color: skin.inset
        border.color: skin.strokeSubtle
        ColumnLayout {
            id: emptyCurveCol
            anchors.centerIn: parent
            spacing: 4
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: "尚未选择观测曲线"
                color: skin.textSecondary; font.pixelSize: 13; font.weight: Font.Medium
            }
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: "在实时观测表中勾选要对比的点位。"
                color: skin.muted; font.pixelSize: 12
            }
        }
    }
    TapHandler { onDoubleTapped: chart.resetView() }
}
