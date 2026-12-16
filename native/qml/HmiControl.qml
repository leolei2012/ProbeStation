import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: control
    required property var tile
    required property int position
    required property bool locked
    required property bool writable
    required property string pointName
    required property color accent
    readonly property bool timerMode: tile.kind === "timer"
    readonly property var clock: timerMode && tile.timerId ? hmi.timers[tile.timerId] || ({}) : ({})
    readonly property bool running: clock.state === "running"
    readonly property bool paused: clock.state === "paused"
    readonly property bool done: clock.state === "finished"
    readonly property bool writes: !timerMode || !!tile.writeOnFinish
    readonly property int totalSeconds: Math.max(1, Number(tile.seconds ?? 1))
    readonly property int secondsLeft: Math.max(0, Number(clock.seconds ?? tile.seconds ?? 0))
    readonly property real timerRatio: done ? 1 : Math.max(0, Math.min(1, (totalSeconds - secondsLeft) / totalSeconds))
    Theme { id: skin }
    spacing: 6

    Item { Layout.fillHeight: true }
    RowLayout {
        visible: control.timerMode
        Layout.fillWidth: true
        Text {
            function digits(n) { return n < 10 ? "0" + n : String(n) }
            text: digits(Math.floor(control.secondsLeft / 3600)) + ":" + digits(Math.floor(control.secondsLeft / 60) % 60) + ":" + digits(control.secondsLeft % 60)
            font.family: "Consolas"
            font.pixelSize: 25
            font.weight: Font.DemiBold
            color: control.done ? skin.good : control.paused ? skin.warn : control.accent
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 13
            Layout.fillWidth: true
        }
        Rectangle {
            implicitHeight: 22; radius: 11
            implicitWidth: stLabel.implicitWidth + 14
            color: control.running ? skin.goodSoft : control.paused ? skin.warnSoft : control.done ? skin.accentSoft : skin.inset
            border.color: control.running ? skin.goodStroke : control.paused ? skin.warnStroke : control.done ? skin.accentStroke : skin.strokeSubtle
            Text {
                id: stLabel
                anchors.centerIn: parent
                text: control.running ? "计时中" : control.paused ? "已暂停" : control.done ? "已到时" : "未开始"
                color: control.running ? skin.good : control.paused ? skin.warn : control.done ? skin.accent : skin.muted
                font.pixelSize: 11; font.weight: Font.Medium
            }
        }
    }
    Rectangle {
        visible: control.timerMode
        Layout.fillWidth: true
        implicitHeight: 4
        radius: 2
        color: skin.dark ? "#2c2f36" : "#e6ebf2"
        Rectangle {
            height: parent.height
            radius: 2
            width: control.timerRatio > 0 ? Math.max(4, parent.width * control.timerRatio) : 0
            color: control.done ? skin.good : control.paused ? skin.warn : control.accent
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        Text {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: control.writes ? control.pointName : "到点提醒"
            textFormat: Text.PlainText
            color: skin.textSecondary
            font.pixelSize: 12
            elide: Text.ElideRight
        }
        Rectangle {
            visible: control.writes
            implicitHeight: 20; radius: 5
            implicitWidth: writeTag.implicitWidth + 10
            color: skin.inset
            border.color: skin.strokeSubtle
            Text {
                id: writeTag
                anchors.centerIn: parent
                text: (control.timerMode ? "到点写入 " : "写入 ") + (control.tile.writeValue || "—")
                textFormat: Text.PlainText
                color: skin.text
                font.family: "Consolas"
                font.pixelSize: 11
                font.weight: Font.Medium
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        ActionButton {
            objectName: (control.timerMode ? "hmiStart" : "hmiPress") + control.position
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: !control.timerMode ? control.tile.caption || "写入"
                : control.running ? "暂停" : control.paused ? "继续" : control.done ? "重新开始" : "开始"
            primary: !control.running
            enabled: !control.locked && (!control.writes || control.writable || control.running)
            onClicked: hmi.command(control.position, !control.timerMode ? "press" : control.running ? "pause" : "start")
        }
        ActionButton {
            objectName: "hmiReset" + control.position
            visible: control.timerMode
            text: "重置"
            enabled: !control.locked && !!control.clock.state
            onClicked: hmi.command(control.position, "reset")
        }
    }
    Item { Layout.fillHeight: true }
}
