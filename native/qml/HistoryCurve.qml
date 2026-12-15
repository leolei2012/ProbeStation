import QtQuick
import ProbeStation 1.0

Rectangle {
    objectName: "historyCurveCard"
    Theme { id: skin }
    implicitHeight: 238
    color: skin.bg

    Rectangle {
        anchors { fill: parent; leftMargin: 12; rightMargin: 12; bottomMargin: 8 }
        color: skin.surface
        border.color: skin.stroke
        radius: 9

        Plot {
            id: plot
            objectName: "historyPlot"
            anchors.fill: parent
            anchors.margins: 4
            visible: archive.hasData && !archive.querying
            Component.onCompleted: archive.attachHistory(this)
        }
        Text {
            visible: !archive.hasData || archive.querying
            anchors.centerIn: parent
            text: archive.querying ? "正在查询历史数据…"
                : archive.fields.length && !archive.selectedFields.length ? "选择点位后显示历史曲线"
                : archive.summary || "该时间段内没有采样记录"
            font.pixelSize: 13
            color: skin.muted
        }
    }
}
