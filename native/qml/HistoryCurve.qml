import QtQuick
import ProbeStation 1.0

Rectangle {
    objectName: "historyCurveCard"
    Theme { id: skin }
    implicitHeight: 238
    color: skin.bg

    Rectangle {
        id: frame
        anchors { fill: parent; leftMargin: 12; rightMargin: 12; bottomMargin: 8 }
        color: skin.surface
        border.color: skin.stroke
        radius: 11

        Plot {
            id: plot
            objectName: "historyPlot"
            anchors.fill: parent
            anchors.margins: 4
            visible: archive.hasData && !archive.querying
            Component.onCompleted: archive.attachHistory(this)
        }
        // Subtle oscilloscope grid backdrop when empty or querying
        Canvas {
            visible: !archive.hasData || archive.querying
            anchors.fill: parent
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
            visible: !archive.hasData || archive.querying
            anchors.centerIn: parent
            width: Math.min(parent.width - 32, emptyText.implicitWidth + 32)
            height: emptyText.implicitHeight + 20
            radius: 10
            color: skin.inset
            border.color: skin.strokeSubtle
            Text {
                id: emptyText
                anchors.centerIn: parent
                width: Math.min(implicitWidth, parent.width - 20)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: archive.querying ? "正在查询历史数据…"
                    : archive.fields.length && !archive.selectedFields.length ? "选择点位后显示历史曲线"
                    : archive.summary || "该时间段内没有采样记录"
                font.pixelSize: 13
                color: skin.muted
            }
        }
    }
}
