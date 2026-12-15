// 绑定演示设备的四个地址。切换到实际设备时，请核对站号、数据区、量程和工程单位。
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Rectangle {
    id: panel
    objectName: "driveConsole"
    color: "#101518"
    radius: 14
    clip: true
    implicitWidth: 960
    implicitHeight: 500

    readonly property var frequency: probe.byAddress["12288"] || ({})
    readonly property var speed: probe.byAddress["12289"] || ({})
    readonly property var voltage: probe.byAddress["12290"] || ({})
    readonly property var status: probe.byAddress["12291"] || ({})
    readonly property real rpmRange: 3000
    readonly property color accent: "#65e0c3"
    readonly property color warn: "#ff887f"
    readonly property color muted: "#99a9af"
    readonly property color ink: "#f2f6f7"
    readonly property bool connected: probe.running && probe.online
    readonly property bool turning: valid(status) && Number(status.raw) === 1
    readonly property bool compact: height < 410 || width < 790
    readonly property int inset: compact ? 13 : 22
    readonly property int gap: compact ? 10 : 16
    readonly property var bound: [frequency, speed, voltage, status]
    readonly property string alarms: bound.filter(p => valid(p) && p.alarm)
        .map(p => p.name + "  " + p.alarm).join("     ·     ")
    readonly property int missing: bound.filter(p => !p.key).length
    readonly property string info: {
        if (!probe.running) return "采集已停止"
        if (!probe.online) return "离线，等待通信恢复"
        if (alarms.length) return alarms
        if (missing) return "有 " + missing + " 个点位未绑定"
        if (bound.some(p => p.paused)) return "部分分组已暂停"
        if (bound.some(p => !valid(p))) return "等待有效采样"
        return "实时采集"
    }
    readonly property color signalColor: alarms.length ? warn
        : bound.every(p => valid(p)) ? accent : muted
    function valid(point) {
        return connected && point.valid === true && !point.paused && point.value !== null
               && Number.isFinite(point.value)
    }
    function reading(point) {
        if (!valid(point)) return "—"
        return point.display || String(point.value)
    }

    component Caption: Text {
        color: panel.muted
        font.family: "Microsoft YaHei UI"
        font.pixelSize: panel.compact ? 12 : 14
        elide: Text.ElideRight
        textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter
    }
    component Card: Rectangle {
        color: "#182024"
        radius: 12
        border.color: "#293339"
        clip: true
    }
    component ReadingCard: Card {
        id: field
        required property string title
        required property string address
        required property var sample
        required property color tint
        readonly property bool live: panel.valid(sample)
        readonly property color tone: !live ? panel.muted : sample.alarm ? panel.warn : tint
        property var history: []
        property string previousTime: ""
        // 每个采样时刻只追加一次。切换点位或中断采集后重新开始。
        readonly property string identity: probe.deviceName + "/" + (sample.key || "")
        onIdentityChanged: {
            history = []
            previousTime = ""
        }
        function updateHistory() {
            if (!live) {
                history = []
                previousTime = ""
            } else if (sample.time && previousTime !== sample.time) {
                history = history.slice(-49).concat([sample.value])
                previousTime = sample.time
            }
        }
        onSampleChanged: updateHistory()
        onLiveChanged: updateHistory()
        onHistoryChanged: trend.requestPaint()
        onToneChanged: trend.requestPaint()

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: Math.min(panel.inset, parent.height * .13)
            spacing: 3
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Caption { text: field.title; color: panel.ink; font.weight: Font.Medium }
                Item { Layout.fillWidth: true }
                Caption { text: field.address; font.family: "Consolas"; font.pixelSize: 12 }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 8
                Caption {
                    text: panel.reading(field.sample)
                    color: !field.live || field.sample.alarm ? field.tone : panel.ink
                    font.family: "Consolas"
                    font.pixelSize: Math.min(field.height * .34, field.width * .115, 68)
                    font.weight: Font.DemiBold
                    minimumPixelSize: 14
                    fontSizeMode: Text.HorizontalFit
                    Layout.maximumWidth: field.width * .48
                }
                Caption { text: field.sample.unit || ""; color: field.tone }
                Item { Layout.fillWidth: true }
                Canvas {
                    id: trend
                    Layout.preferredWidth: field.width * .30
                    Layout.preferredHeight: field.height * .35
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        let ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        const points = field.history
                        if (points.length < 2 || !field.live) return
                        const lo = Math.min(...points)
                        const hi = Math.max(...points)
                        const span = Math.max(hi-lo, 1e-6)
                        ctx.beginPath()
                        for (let i = 0; i < points.length; ++i) {
                            const x = 2 + (width - 4) * i / (points.length - 1)
                            const y = height * (.5 - .78 * (points[i] - (hi+lo)/2) / span)
                            if (i === 0) ctx.moveTo(x,y)
                            else ctx.lineTo(x,y)
                        }
                        ctx.lineWidth = 2
                        ctx.strokeStyle = field.tone
                        ctx.lineJoin = "round"
                        ctx.stroke()
                    }
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: panel.inset
        spacing: panel.gap
        RowLayout {
            spacing: 10
            Layout.fillWidth: true
            Rectangle {
                implicitHeight: 9
                implicitWidth: 9
                radius: 5
                color: panel.signalColor
            }
            Caption {
                text: probe.deviceName
                color: panel.ink
                font.pixelSize: panel.compact ? 16 : 20
                font.weight: Font.DemiBold
                Layout.maximumWidth: panel.width * .32
            }
            Caption {
                Layout.fillWidth: true
                color: panel.signalColor
                text: panel.info
            }
            Caption {
                text: panel.speed.time ? "采样  " + panel.speed.time : ""
                font.pixelSize: panel.compact ? 11 : 13
                Layout.maximumWidth: panel.width * .37
            }
        }
        RowLayout {
            Layout.fillHeight: true
            Layout.fillWidth: true
            spacing: panel.gap
            Card {
                Layout.fillHeight: true
                Layout.preferredWidth: (panel.width - 2 * panel.inset - panel.gap) * .55
                readonly property bool active: panel.valid(panel.speed)
                id: speedCard
                readonly property color tint: !active ? panel.muted : panel.speed.alarm ? panel.warn : panel.accent
                RowLayout {
                    id: speedTitle
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: panel.inset
                    Caption { text: "电机转速"; color: panel.ink; font.weight: Font.Medium }
                    Item { Layout.fillWidth: true }
                    Caption { text: "0x3001"; font.family: "Consolas"; font.pixelSize: 12 }
                }
                Item {
                    anchors.top: speedTitle.bottom
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    Canvas {
                        id: dial
                        anchors.centerIn: parent
                        width: Math.min(parent.width * .96, parent.height * 1.06)
                        height: width
                        readonly property real end: speedCard.active
                            ? Math.max(0, Math.min(1, panel.speed.value / panel.rpmRange)) : 0
                        readonly property color tone: speedCard.tint
                        onWidthChanged: requestPaint()
                        onEndChanged: requestPaint()
                        onToneChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.clearRect(0,0,width,height)
                            const cx = width / 2
                            const cy = height * .52
                            const radius = width * .425
                            const base = Math.PI * .75
                            const arc = Math.PI * 1.5
                            const thickness = Math.max(8, width * .039)
                            ctx.lineCap = "round"
                            ctx.lineWidth = thickness
                            ctx.beginPath()
                            ctx.arc(cx,cy,radius,base,base+arc)
                            ctx.strokeStyle = "#303c42"
                            ctx.stroke()
                            if (end > 0) {
                                ctx.beginPath()
                                ctx.arc(cx,cy,radius,base,base+arc*end)
                                ctx.strokeStyle = tone
                                ctx.stroke()
                            }

                            ctx.textAlign = "center"
                            ctx.textBaseline = "middle"
                            ctx.font = Math.max(10,Math.round(width*.035)) + "px Consolas"
                            ctx.lineCap = "butt"
                            const outer = radius - thickness*.98
                            for (let step=0; step<=60; ++step) {
                                const angle = base + arc * step/60
                                const c = Math.cos(angle), s = Math.sin(angle)
                                const major = step % 10 === 0
                                const inner = outer - thickness*(major ? .73 : .32)
                                ctx.beginPath()
                                ctx.moveTo(cx+c*outer, cy+s*outer)
                                ctx.lineTo(cx+c*inner, cy+s*inner)
                                ctx.lineWidth = major ? 2 : 1
                                ctx.strokeStyle = major ? "#9badb5" : "#536773"
                                ctx.stroke()
                                if (major) {
                                    ctx.fillStyle = "#9badb5"
                                    const textRadius = width * .286
                                    ctx.fillText(String(Math.round(step*panel.rpmRange/60)),
                                                 cx+c*textRadius,cy+s*textRadius)
                                }
                            }
                        }
                        Column {
                            anchors.centerIn: parent
                            anchors.verticalCenterOffset: parent.height * .037
                            spacing: 0
                            Caption {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: dial.width * .435
                                horizontalAlignment: Text.AlignHCenter
                                font.family: "Consolas"
                                font.pixelSize: dial.width * .155
                                font.weight: Font.Bold
                                minimumPixelSize: 16
                                fontSizeMode: Text.HorizontalFit
                                text: panel.reading(panel.speed)
                                color: speedCard.active && !panel.speed.alarm ? panel.ink : speedCard.tint
                            }
                            Caption {
                                anchors.horizontalCenter: parent.horizontalCenter
                                font.pixelSize: Math.max(13, dial.width * .045)
                                text: panel.speed.unit || "rpm"
                                color: speedCard.tint
                            }
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: panel.gap
                ReadingCard {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 100
                    title: "实际频率"
                    address: "0x3000"
                    sample: panel.frequency
                    tint: panel.accent
                }
                ReadingCard {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 100
                    title: "母线电压"
                    address: "0x3002"
                    sample: panel.voltage
                    tint: "#8ebcff"
                }
                Card {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(96,Math.max(54,panel.height*.16))
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: panel.inset
                        anchors.rightMargin: panel.inset
                        spacing: 10
                        Caption { text: "运行状态"; color: panel.ink }
                        Item { Layout.fillWidth: true }
                        Rectangle {
                            width: 8
                            height: 8
                            radius: 4
                            color: panel.valid(panel.status) && panel.status.alarm ? panel.warn
                                : panel.turning ? panel.accent : panel.muted
                        }
                        Caption {
                            text: panel.reading(panel.status)
                            color: panel.valid(panel.status) && panel.status.alarm ? panel.warn
                                : panel.turning ? panel.accent : panel.muted
                            font.pixelSize: panel.compact ? 18 : 23
                            font.weight: Font.DemiBold
                            Layout.maximumWidth: parent.width*.52
                        }
                    }
                }
            }
        }
    }
}
