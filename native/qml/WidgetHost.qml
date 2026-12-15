import QtQuick
import QtQuick.Controls.Basic

Item {
    id: host
    objectName: "widgetHost"
    required property string fileName
    required property string pointKey
    required property string title
    required property real minimum
    required property real maximum
    required property color accent
    required property bool useRaw
    required property bool editing
    property string problem: ""
    property bool loaded: false
    property bool ready: false
    required property var sample
    property bool preview: false
    readonly property bool shouldRun: visible && (preview || (station.page === 1 && panels.current === 0))
    Theme { id: skin }

    // Simple, read-only fields. No service, project or write API in the component context.
    QtObject {
        id: stream
        readonly property string title: host.title
        readonly property string name: host.sample.name || ""
        readonly property string group: host.sample.groupName || ""
        readonly property int address: host.sample.address ?? -1
        readonly property string unit: host.useRaw ? "" : (host.sample.unit || "")
        readonly property string raw: host.sample.raw || "—"
        readonly property string display: {
            if (host.useRaw) return raw
            const label = host.sample.display || "—"
            return unit && label.endsWith(" " + unit) ? label.slice(0, -unit.length - 1) : label
        }
        readonly property real value: (host.useRaw ? host.sample.number : host.sample.physical) ?? 0
        readonly property bool valid: !!host.sample.fresh
        readonly property bool online: !!host.sample.online
        readonly property string time: host.sample.time || ""
        readonly property string alarm: host.sample.alarm || ""
        readonly property bool dark: skin.dark
        readonly property bool useRaw: host.useRaw
        readonly property color accent: host.accent
        readonly property real minimum: host.minimum
        readonly property real maximum: host.maximum
    }
    Item {
        id: container
        objectName: "widgetContent"
        anchors.fill: parent
        clip: true
        enabled: !host.editing
    }
    function reload() {
        if (!ready) return
        if (!shouldRun) {
            widgets.clear(container)
            loaded = false
            return
        }
        problem = widgets.mount(container, fileName, stream)
        loaded = problem === ""
    }
    onShouldRunChanged: if (ready) reload()
    onFileNameChanged: if (ready) reload()
    Component.onCompleted: { ready = true; reload() }
    Component.onDestruction: { ready = false; widgets.clear(container) }
    Connections {
        target: widgets
        function onChanged() { host.reload() }
    }
    Column {
        visible: host.problem.length > 0
        anchors.centerIn: parent
        width: parent.width
        spacing: 4
        Text {
            width: parent.width
            color: skin.muted
            font.pixelSize: 12
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WrapAnywhere
            maximumLineCount: 2
            elide: Text.ElideRight
            text: host.problem === "untrusted" ? host.fileName + " 尚未获得信任" : host.problem
        }
        ActionButton {
            anchors.horizontalCenter: parent.horizontalCenter
            text: host.problem === "untrusted" ? "确认来源…" : "重新扫描"
            onClicked: {
                if (host.problem !== "untrusted") widgets.scan()
                else if (widgets.trust(host.fileName)) host.reload()
            }
        }
    }
}
