import QtQuick

Item {
    id: root
    readonly property bool ranged: tileData.maximum > tileData.minimum
    readonly property real ratio: !tileData.valid || !ranged ? -1
        : Math.max(0, Math.min(1, (tileData.value - tileData.minimum) / (tileData.maximum - tileData.minimum)))
    readonly property color muted: tileData.dark ? "#8c94a3" : "#647082"
    readonly property color ink: !tileData.valid ? muted : tileData.alarm
                                 ? (tileData.dark ? "#f87171" : "#c82a36") : tileData.accent
    readonly property real radius: Math.max(1, Math.min((width - 16) / 2, height - 23))
    readonly property real baselineY: Math.round((height + radius - 10) / 2)

    Canvas {
        anchors.fill: parent
        property real progress: root.ratio
        property color ink: root.ink
        property color track: tileData.dark ? "#2e3139" : "#e5eaf2"
        onProgressChanged: requestPaint()
        onInkChanged: requestPaint()
        onTrackChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const r = root.radius
            if (r < 16) return
            const line = Math.min(11, Math.max(5, r * .103))
            const start = Math.PI
            const end = start * (1 + progress)
            ctx.translate(width / 2, root.baselineY)
            ctx.lineCap = "round"
            ctx.lineWidth = line
            ctx.strokeStyle = track
            ctx.beginPath()
            ctx.arc(0, 0, r, start, 2 * Math.PI)
            ctx.stroke()
            if (progress > 0) {
                ctx.lineWidth = line + 5
                ctx.strokeStyle = Qt.rgba(ink.r, ink.g, ink.b, 0.18)
                ctx.beginPath()
                ctx.arc(0, 0, r, start, end)
                ctx.stroke()

                ctx.lineWidth = line
                ctx.strokeStyle = ink
                ctx.beginPath()
                ctx.arc(0, 0, r, start, end)
                ctx.stroke()
            }
            if (progress >= 0) {
                const kx = r * Math.cos(end)
                const ky = r * Math.sin(end)
                ctx.fillStyle = Qt.rgba(ink.r, ink.g, ink.b, 0.34)
                ctx.beginPath()
                ctx.arc(kx, ky, line * .95, 0, 2 * Math.PI)
                ctx.fill()
                ctx.fillStyle = "#ffffff"
                ctx.beginPath()
                ctx.arc(kx, ky, line * .36, 0, 2 * Math.PI)
                ctx.fill()
            }
            const marks = r > 63 ? 20 : 10
            const edge = r - line / 2 - 4
            ctx.strokeStyle = root.muted
            ctx.lineWidth = 1
            ctx.beginPath()
            for (let i = 0; i <= marks; i++) {
                const a = start * (1 + i / marks)
                const inner = edge - (i % (marks / 4) === 0 ? 5 : 2)
                ctx.moveTo(edge * Math.cos(a), edge * Math.sin(a))
                ctx.lineTo(inner * Math.cos(a), inner * Math.sin(a))
            }
            ctx.stroke()
        }
    }
    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        width: root.radius * 1.22
        height: root.radius * .54
        y: root.baselineY - height - 3
        textFormat: Text.PlainText
        text: tileData.valid ? tileData.display : "—"
        font.family: "Consolas"
        font.weight: Font.DemiBold
        font.pixelSize: Math.max(12, Math.round(height * .89))
        fontSizeMode: Text.Fit
        minimumPixelSize: 10
        elide: Text.ElideMiddle
        color: root.ink
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.baselineY - 2
        width: root.radius
        text: !tileData.valid ? (tileData.online ? "无数据" : "离线") : root.ranged ? tileData.unit : "量程无效"
        textFormat: Text.PlainText
        font.pixelSize: root.radius < 65 ? 11 : 12
        color: root.muted
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
    }
    Repeater {
        model: 2
        Text {
            required property int index
            width: root.radius * .45
            x: root.width / 2 + (index ? root.radius - width + 4 : -root.radius - 4)
            y: root.baselineY + 4
            text: index ? tileData.maximum : tileData.minimum
            font.pixelSize: 10
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 9
            font.family: "Consolas"
            color: root.muted
            horizontalAlignment: index ? Text.AlignRight : Text.AlignLeft
            elide: Text.ElideMiddle
        }
    }
}
