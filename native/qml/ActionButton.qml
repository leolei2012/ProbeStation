import QtQuick
import QtQuick.Controls.Basic

Button {
    id: control
    Theme { id: skin }
    property bool primary: false
    property bool subtle: false
    property bool danger: false
    property bool compact: false
    readonly property bool activeToggle: checked && !primary
    horizontalPadding: compact ? 10 : 13
    verticalPadding: compact ? 4 : 6
    implicitHeight: compact ? 28 : 32
    font.pixelSize: compact ? 12 : 13
    font.weight: primary || activeToggle ? Font.DemiBold : Font.Medium
    hoverEnabled: true
    opacity: enabled ? 1 : 0.42

    background: Rectangle {
        implicitWidth: compact ? 28 : 34
        implicitHeight: control.implicitHeight
        radius: compact ? 6 : 8
        border.width: control.primary && !control.visualFocus ? 0
                    : control.subtle && !control.hovered && !control.down && !control.activeToggle && !control.visualFocus ? 0 : 1
        border.color: {
            if (control.visualFocus) return skin.accent
            if (control.danger && (control.activeToggle || control.hovered)) return skin.badStroke
            if (control.activeToggle) return skin.accentStroke
            if (control.hovered && control.enabled) return skin.dark ? "#464a54" : "#c5cedb"
            return skin.stroke
        }
        color: {
            if (control.primary) {
                if (control.danger)
                    return control.down ? "#b91c1c" : control.hovered ? "#ef4444" : skin.bad
                return control.down ? skin.accentPressed : control.hovered ? skin.accentHover : skin.accent
            }
            if (control.activeToggle) {
                if (control.danger) return control.hovered ? (skin.dark ? "#43252a" : "#fbd8db") : skin.badSoft
                return control.hovered ? (skin.dark ? "#243754" : "#dce9fd") : skin.accentSoft
            }
            if (control.subtle) {
                if (control.danger && control.hovered) return skin.badSoft
                return control.down ? skin.hover : control.hovered ? skin.raised : "transparent"
            }
            if (control.danger && control.hovered) return skin.badSoft
            return control.down ? skin.hover : control.hovered ? skin.raised : skin.surface
        }
    }

    contentItem: Text {
        text: control.text
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        font: control.font
        color: {
            if (control.primary) return skin.accentText
            if (control.danger && (control.activeToggle || control.hovered)) return skin.bad
            if (control.activeToggle) return skin.accent
            if (control.subtle) return control.hovered ? skin.text : skin.muted
            return skin.text
        }
        elide: Text.ElideRight
    }

    HoverHandler { cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
}
