import QtQuick
import QtQuick.Controls.Basic

ScrollBar {
    id: bar
    Theme { id: skin }
    policy: ScrollBar.AsNeeded
    hoverEnabled: true
    implicitWidth: orientation === Qt.Vertical ? 9 : 40
    implicitHeight: orientation === Qt.Horizontal ? 9 : 40
    padding: 2

    background: Item {}
    contentItem: Rectangle {
        implicitWidth: bar.orientation === Qt.Vertical ? (bar.hovered || bar.pressed ? 6 : 4) : 32
        implicitHeight: bar.orientation === Qt.Horizontal ? (bar.hovered || bar.pressed ? 6 : 4) : 32
        radius: 3
        color: bar.pressed ? skin.accent : bar.hovered ? skin.muted : skin.stroke
        opacity: bar.size < 1.0 ? (bar.active || bar.hovered || bar.pressed ? 0.88 : 0.42) : 0
    }
}
