import QtQuick
import QtQuick.Layouts
import ProbeStation 1.0

RowLayout {
    id: tools
    required property Plot targetPlot
    enabled: targetPlot.visible
    spacing: 4
    ActionButton {
        objectName: "curveTicks"
        text: "刻度"
        subtle: true; compact: true
        implicitHeight: 24
        onClicked: tools.targetPlot.editTicks()
    }
    ActionButton {
        objectName: "curveFitY"
        text: "适配 Y"
        subtle: true; compact: true
        implicitHeight: 24
        onClicked: tools.targetPlot.fitY()
    }
    ActionButton {
        objectName: "curveReset"
        text: "显示全部"
        subtle: true; compact: true
        implicitHeight: 24
        onClicked: tools.targetPlot.resetView()
    }
}
