import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: card
    Theme { id: skin }
    required property var tile
    required property int pos
    property bool preview: false
    required property bool editing
    required property bool dragged
    required property color accent
    required property var sample
    required property var series
    required property int columns
    required property real tileUnit
    signal configure(int pos)
    signal remove(int pos)
    signal resize(int pos, int delta)
    signal spanSet(int pos, int span)
    signal dragStarted(real sceneX, real sceneY)
    signal dragMoved(real sceneX, real sceneY)
    signal dragEnded()
    signal dragCanceled()

    objectName: "dashboardTile" + pos
    readonly property string kind: tile.kind || "value"
    readonly property bool standalone: kind === "note" || (kind === "timer" && !tile.writeOnFinish)
    readonly property bool hmiAction: kind === "button" || kind === "timer"
    readonly property bool useRaw: !!tile.raw
    readonly property bool online: !!(sample && sample.online)
    readonly property bool fresh: !!(sample && sample.fresh)
    readonly property string alarmMsg: (sample && sample.alarm) ? String(sample.alarm) : ""
    readonly property bool alarmed: alarmMsg.length > 0
    readonly property real numericValue: (sample ? (useRaw ? sample.number : sample.physical) : 0) || 0
    readonly property string unitText: useRaw ? "" : ((sample && sample.unit) ? String(sample.unit) : "")
    readonly property string fullDisplay: {
        if (!sample || !sample.name) return "—"
        if (useRaw) return sample.raw || "—"
        return sample.display || "—"
    }
    readonly property string numberPart: {
        if (!sample || !sample.name) return "—"
        if (useRaw) return sample.raw || "—"
        const d = sample.display || "—"
        return unitText && d.endsWith(" " + unitText) ? d.slice(0, -unitText.length - 1) : d
    }
    readonly property real rangeMin: Number(tile.minimum ?? 0)
    readonly property real rangeMax: Number(tile.maximum ?? 100)
    readonly property real ratio: rangeMax > rangeMin ? Math.max(0, Math.min(1, (numericValue - rangeMin) / (rangeMax - rangeMin))) : 0
    readonly property color effectiveInk: alarmed ? skin.bad : accent
    readonly property var tracePoints: series || []

    radius: 12
    color: skin.surface
    border.width: editing ? 1.5 : 1
    border.color: alarmed ? skin.badStroke
                : editing ? (cardHover.hovered ? skin.accent : skin.accentStroke)
                : cardHover.hovered ? (skin.dark ? "#464a56" : "#c4cedb") : skin.stroke
    opacity: dragged ? 0.28 : 1
    clip: true

    HoverHandler { id: cardHover }

    // Subtle ambient top wash for telemetry card depth (inset inside rounded border)
    Rectangle {
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 1 }
        height: 54
        radius: 11
        opacity: card.kind === "note" ? 0.0 : (skin.dark ? 0.08 : 0.055)
        gradient: Gradient {
            GradientStop { position: 0.0; color: card.effectiveInk }
            GradientStop { position: 1.0; color: "transparent" }
        }
    }

    // Crisp inset top accent bar — respects card radius: 12 corners cleanly
    Rectangle {
        anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 12; rightMargin: 12; topMargin: 1 }
        height: 2.5
        radius: 1.5
        color: card.effectiveInk
        opacity: card.kind === "note" ? 0.45 : (card.fresh || card.online ? 0.92 : 0.32)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 15
        anchors.rightMargin: 15
        anchors.topMargin: 13
        anchors.bottomMargin: 11
        spacing: 6

        // Card header
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            ColumnLayout {
                id: headerInfo
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 2
                Text {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: card.tile.title || (card.sample && card.sample.name ? card.sample.name
                          : card.kind === "timer" ? "定时器"
                          : card.kind === "note" ? "文字说明"
                          : card.kind === "button" ? "操作按钮" : "未命名组件")
                    textFormat: Text.PlainText
                    color: skin.text
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    visible: !card.standalone
                    text: (card.sample && card.sample.detail) ? card.sample.detail : "未绑定点位"
                    textFormat: Text.PlainText
                    color: skin.muted
                    font.pixelSize: 11
                    font.family: "Consolas"
                    elide: Text.ElideRight
                }
            }

            // Dedicated top-right drag handle pill in edit mode (6-dot vector grip)
            Rectangle {
                id: dragHandle
                visible: card.editing
                Layout.alignment: Qt.AlignTop
                implicitHeight: 24
                Layout.preferredHeight: 24
                implicitWidth: Math.max(54, dragRow.implicitWidth + 14)
                Layout.preferredWidth: Math.max(54, dragRow.implicitWidth + 14)
                radius: 6
                color: dragArea.containsMouse || dragArea.pressed ? skin.accentSoft : skin.inset
                border.color: dragArea.containsMouse || dragArea.pressed ? skin.accentStroke : skin.strokeSubtle
                RowLayout {
                    id: dragRow
                    anchors.centerIn: parent
                    spacing: 5
                    Canvas {
                        Layout.preferredWidth: 8; Layout.preferredHeight: 12
                        property color ink: dragArea.containsMouse || dragArea.pressed ? skin.accent : skin.muted
                        onInkChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d"); ctx.reset()
                            ctx.fillStyle = ink
                            for (let r = 0; r < 3; r++) {
                                for (let c = 0; c < 2; c++) {
                                    ctx.beginPath()
                                    ctx.arc(2 + c * 4, 2 + r * 4, 1.15, 0, Math.PI * 2)
                                    ctx.fill()
                                }
                            }
                        }
                    }
                    Text {
                        text: "拖动"
                        color: dragArea.containsMouse || dragArea.pressed ? skin.accent : skin.muted
                        font.pixelSize: 11; font.weight: Font.Medium
                    }
                }
                MouseArea {
                    id: dragArea
                    objectName: "boardDrag" + card.pos
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                    onPressed: e => {
                        const p = mapToItem(dashboard, e.x, e.y)
                        card.dragStarted(p.x, p.y)
                    }
                    onPositionChanged: e => {
                        if (!pressed) return
                        const p = mapToItem(dashboard, e.x, e.y)
                        card.dragMoved(p.x, p.y)
                    }
                    onReleased: card.dragEnded()
                    onCanceled: card.dragCanceled()
                }
            }

            // Alarm pill or live glowing status dot
            Rectangle {
                visible: !card.editing && !card.standalone && card.alarmed
                implicitHeight: 20; radius: 10
                implicitWidth: alarmChip.implicitWidth + 12
                color: skin.badSoft
                border.color: skin.badStroke
                Text {
                    id: alarmChip
                    anchors.centerIn: parent
                    text: card.alarmMsg
                    textFormat: Text.PlainText
                    color: skin.bad
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                }
            }

            Item {
                visible: !card.editing && !card.standalone && !card.alarmed
                Layout.preferredWidth: 16; Layout.preferredHeight: 16
                Layout.alignment: Qt.AlignTop
                Rectangle {
                    anchors.centerIn: parent
                    width: 14; height: 14; radius: 7
                    color: card.fresh ? skin.good : card.online ? card.accent : skin.muted
                    opacity: card.fresh ? 0.22 : 0.1
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: 7; height: 7; radius: 3.5
                    color: card.fresh ? skin.good : card.online ? card.accent : skin.muted
                }
            }
        }

        // Body content
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            // 1. VALUE TILE — large tabular hero readout + baseline unit + subtle status badge
            Column {
                visible: card.kind === "value"
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                width: parent.width
                spacing: 6
                Row {
                    width: parent.width
                    spacing: 7
                    Text {
                        id: heroNum
                        width: Math.min(implicitWidth, parent.width - (heroUnit.visible ? heroUnit.width + 7 : 0))
                        text: card.numberPart
                        textFormat: Text.PlainText
                        color: card.alarmed ? skin.bad : skin.text
                        font.family: "Consolas"
                        font.pixelSize: card.width > 340 ? 40 : 34
                        font.weight: Font.Bold
                        elide: Text.ElideRight
                    }
                    Text {
                        id: heroUnit
                        visible: card.unitText.length > 0 && !!(card.sample && card.sample.name)
                        anchors.baseline: heroNum.baseline
                        text: card.unitText
                        textFormat: Text.PlainText
                        color: skin.muted
                        font.pixelSize: 16
                        font.weight: Font.Medium
                    }
                }
                Rectangle {
                    height: 20; radius: 10
                    width: stateTag.implicitWidth + 14
                    color: card.alarmed ? skin.badSoft : card.fresh ? skin.goodSoft : skin.inset
                    border.color: card.alarmed ? skin.badStroke : card.fresh ? skin.goodStroke : skin.strokeSubtle
                    Text {
                        id: stateTag
                        anchors.centerIn: parent
                        text: card.alarmed ? "告警触发" : card.fresh ? "实时有效" : ((card.sample && card.sample.status) ? card.sample.status : "等待采样")
                        color: card.alarmed ? skin.bad : card.fresh ? skin.good : skin.muted
                        font.pixelSize: 10; font.weight: Font.Medium
                    }
                }
            }

            // 2. STATUS TILE — industrial status hero badge + sub-caption
            Column {
                visible: card.kind === "status"
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                width: parent.width
                spacing: 8
                Rectangle {
                    height: 48
                    radius: 12
                    width: Math.min(parent.width, statusInner.implicitWidth + 34)
                    readonly property bool isActive: card.fresh && card.numericValue !== 0
                    color: card.alarmed ? skin.badSoft
                         : isActive ? skin.goodSoft : skin.inset
                    border.color: card.alarmed ? skin.badStroke
                                : isActive ? skin.goodStroke : skin.stroke
                    RowLayout {
                        id: statusInner
                        anchors.centerIn: parent
                        spacing: 11
                        Item {
                            Layout.preferredWidth: 20; Layout.preferredHeight: 20
                            Rectangle {
                                anchors.centerIn: parent
                                width: 20; height: 20; radius: 10
                                color: card.alarmed ? skin.bad : (card.fresh && card.numericValue !== 0 ? skin.good : skin.muted)
                                opacity: 0.24
                            }
                            Rectangle {
                                anchors.centerIn: parent
                                width: 10; height: 10; radius: 5
                                color: card.alarmed ? skin.bad : (card.fresh && card.numericValue !== 0 ? skin.good : skin.muted)
                            }
                        }
                        Text {
                            text: card.fullDisplay
                            textFormat: Text.PlainText
                            color: card.alarmed ? skin.bad : (card.fresh && card.numericValue !== 0 ? skin.good : skin.text)
                            font.pixelSize: 21
                            font.weight: Font.Bold
                            elide: Text.ElideRight
                        }
                    }
                }
                Text {
                    text: card.alarmed ? ("告警: " + card.alarmMsg)
                        : card.fresh ? (card.numericValue !== 0 ? "状态信号已激活 · 通信正常" : "状态信号待机 · 通信正常")
                        : ((card.sample && card.sample.status) ? card.sample.status : "等待设备采样")
                    color: card.alarmed ? skin.bad : skin.muted
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    width: parent.width
                }
            }

            // 3. GAUGE TILE — cockpit semicircular dial with dual-pass neon glow + ticks
            Item {
                visible: card.kind === "gauge"
                anchors.fill: parent
                readonly property real dialRadius: Math.max(24, Math.min(width * 0.43, height - 24))
                readonly property real baseLine: Math.round((height + dialRadius - 8) / 2)

                Canvas {
                    id: gaugeCanvas
                    anchors.fill: parent
                    property real progress: card.ratio
                    property color strokeColor: card.effectiveInk
                    property color trackColor: skin.dark ? "#2e3139" : "#e5eaf2"
                    property color tickColor: skin.muted
                    onProgressChanged: requestPaint()
                    onStrokeColorChanged: requestPaint()
                    onTrackColorChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        const r = parent.dialRadius
                        if (r < 20) return
                        const cx = width / 2
                        const cy = parent.baseLine
                        const lineW = Math.min(10, Math.max(6, r * 0.145))
                        const endAngle = Math.PI + Math.PI * progress

                        // Background track
                        ctx.lineCap = "round"
                        ctx.lineWidth = lineW
                        ctx.strokeStyle = trackColor
                        ctx.beginPath()
                        ctx.arc(cx, cy, r, Math.PI, Math.PI * 2, false)
                        ctx.stroke()

                        // Precision inner ticks
                        const tickR = r - lineW * 0.72 - 4
                        if (tickR > 16) {
                            ctx.strokeStyle = tickColor
                            ctx.globalAlpha = 0.45
                            ctx.lineWidth = 1
                            ctx.beginPath()
                            for (let i = 0; i <= 16; i++) {
                                const a = Math.PI + (Math.PI * i / 16)
                                const len = i % 4 === 0 ? 5.5 : 2.5
                                ctx.moveTo(cx + tickR * Math.cos(a), cy + tickR * Math.sin(a))
                                ctx.lineTo(cx + (tickR - len) * Math.cos(a), cy + (tickR - len) * Math.sin(a))
                            }
                            ctx.stroke()
                            ctx.globalAlpha = 1
                        }

                        // Soft outer glow pass + crisp solid arc pass
                        if (progress > 0.002) {
                            ctx.lineWidth = lineW + 6
                            ctx.strokeStyle = Qt.rgba(strokeColor.r, strokeColor.g, strokeColor.b, 0.18)
                            ctx.beginPath()
                            ctx.arc(cx, cy, r, Math.PI, endAngle, false)
                            ctx.stroke()

                            ctx.lineWidth = lineW
                            ctx.strokeStyle = strokeColor
                            ctx.beginPath()
                            ctx.arc(cx, cy, r, Math.PI, endAngle, false)
                            ctx.stroke()
                        }

                        // Glowing indicator cap with crisp white core
                        const kx = cx + r * Math.cos(endAngle)
                        const ky = cy + r * Math.sin(endAngle)
                        ctx.fillStyle = Qt.rgba(strokeColor.r, strokeColor.g, strokeColor.b, 0.34)
                        ctx.beginPath()
                        ctx.arc(kx, ky, lineW * 0.95, 0, Math.PI * 2)
                        ctx.fill()
                        ctx.fillStyle = "#ffffff"
                        ctx.beginPath()
                        ctx.arc(kx, ky, lineW * 0.36, 0, Math.PI * 2)
                        ctx.fill()
                    }
                }

                Column {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: Math.max(2, parent.baseLine - height - 2)
                    spacing: 1
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: card.numberPart
                        textFormat: Text.PlainText
                        color: card.effectiveInk
                        font.family: "Consolas"
                        font.pixelSize: Math.min(24, Math.max(16, Math.round(parent.parent.dialRadius * 0.38)))
                        font.weight: Font.Bold
                    }
                    Text {
                        visible: card.unitText.length > 0 && !!(card.sample && card.sample.name)
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: card.unitText
                        textFormat: Text.PlainText
                        color: skin.muted
                        font.pixelSize: 11
                    }
                }

                Text {
                    x: Math.max(0, parent.width / 2 - parent.dialRadius - 4)
                    y: parent.baseLine + 5
                    text: card.rangeMin
                    color: skin.muted; font.pixelSize: 10; font.family: "Consolas"
                }
                Text {
                    x: Math.min(parent.width - width, parent.width / 2 + parent.dialRadius - width + 4)
                    y: parent.baseLine + 5
                    text: card.rangeMax
                    color: skin.muted; font.pixelSize: 10; font.family: "Consolas"
                }
            }

            // 4. LEVEL TILE — hero value + percentage pill + graduated ruler capsule meter
            ColumnLayout {
                visible: card.kind === "level"
                anchors.fill: parent
                spacing: 7
                Item { Layout.fillHeight: true }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Row {
                        spacing: 5
                        Text {
                            id: lvlNum
                            text: card.numberPart
                            textFormat: Text.PlainText
                            color: card.effectiveInk
                            font.family: "Consolas"; font.pixelSize: 28; font.weight: Font.Bold
                        }
                        Text {
                            visible: card.unitText.length > 0 && !!(card.sample && card.sample.name)
                            anchors.baseline: lvlNum.baseline
                            text: card.unitText
                            color: skin.muted; font.pixelSize: 13; font.weight: Font.Medium
                        }
                    }
                    Item { Layout.fillWidth: true }
                    Rectangle {
                        implicitHeight: 22; radius: 11
                        implicitWidth: pctText.implicitWidth + 14
                        color: skin.inset
                        border.color: skin.strokeSubtle
                        Text {
                            id: pctText
                            anchors.centerIn: parent
                            text: Math.round(card.ratio * 100) + "%"
                            color: card.effectiveInk
                            font.family: "Consolas"; font.pixelSize: 11; font.weight: Font.DemiBold
                        }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 13; radius: 6.5
                    color: skin.dark ? "#2c2f36" : "#e6ebf2"
                    Rectangle {
                        width: Math.max(card.ratio > 0 ? 12 : 0, parent.width * card.ratio)
                        height: parent.height; radius: 6.5
                        color: card.effectiveInk
                        Rectangle {
                            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 2 }
                            height: 3; radius: 1.5
                            color: "#ffffff"; opacity: 0.28
                        }
                    }
                }
                // Graduated 5-tick ruler bar
                Item {
                    Layout.fillWidth: true
                    implicitHeight: 5
                    Repeater {
                        model: 5
                        Rectangle {
                            required property int index
                            x: Math.round((parent.width - 1) * index / 4)
                            y: 0
                            width: 1
                            height: index === 0 || index === 2 || index === 4 ? 5 : 3
                            color: skin.muted
                            opacity: index === 0 || index === 2 || index === 4 ? 0.65 : 0.35
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: card.rangeMin; color: skin.muted; font.pixelSize: 10; font.family: "Consolas" }
                    Item { Layout.fillWidth: true }
                    Text { text: Math.round((card.rangeMin + card.rangeMax) / 2); color: skin.muted; font.pixelSize: 10; font.family: "Consolas"; opacity: 0.7 }
                    Item { Layout.fillWidth: true }
                    Text { text: card.rangeMax; color: skin.muted; font.pixelSize: 10; font.family: "Consolas" }
                }
                Item { Layout.fillHeight: true }
            }

            // 5. TREND TILE — hero readout + oscilloscope grid + gradient area sparkline
            ColumnLayout {
                visible: card.kind === "trend"
                anchors.fill: parent
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Row {
                        spacing: 5
                        Text {
                            id: trNum
                            text: card.numberPart
                            textFormat: Text.PlainText
                            color: card.effectiveInk
                            font.family: "Consolas"; font.pixelSize: 24; font.weight: Font.Bold
                        }
                        Text {
                            visible: card.unitText.length > 0 && !!(card.sample && card.sample.name)
                            anchors.baseline: trNum.baseline
                            text: card.unitText
                            color: skin.muted; font.pixelSize: 12; font.weight: Font.Medium
                        }
                    }
                    Item { Layout.fillWidth: true }
                    Rectangle {
                        visible: card.tracePoints.length >= 2
                        implicitHeight: 20; radius: 10
                        implicitWidth: ptCnt.implicitWidth + 12
                        color: skin.inset
                        border.color: skin.strokeSubtle
                        Text {
                            id: ptCnt
                            anchors.centerIn: parent
                            text: card.tracePoints.length + " 点"
                            color: skin.muted; font.pixelSize: 10; font.family: "Consolas"
                        }
                    }
                }
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Canvas {
                        id: spark
                        anchors.fill: parent
                        property var points: card.tracePoints
                        property color line: card.effectiveInk
                        property color gridCol: skin.strokeSubtle
                        property bool raw: card.useRaw
                        onPointsChanged: requestPaint()
                        onLineChanged: requestPaint()
                        onRawChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            if (width < 20 || height < 16) return

                            // Subtle oscilloscope gridlines (always visible for structured instrument feel)
                            ctx.strokeStyle = gridCol
                            ctx.lineWidth = 1
                            ctx.beginPath()
                            for (let r = 1; r <= 3; r++) {
                                const gy = Math.round(height * r / 4) + 0.5
                                ctx.moveTo(0, gy); ctx.lineTo(width, gy)
                            }
                            for (let c = 1; c <= 5; c++) {
                                const gx = Math.round(width * c / 6) + 0.5
                                ctx.moveTo(gx, 2); ctx.lineTo(gx, height - 2)
                            }
                            ctx.stroke()

                            if (!points || points.length < 2) return
                            let lo = Infinity, hi = -Infinity
                            const vals = []
                            for (const item of points) {
                                if (item.valid === false) continue
                                const v = Number(raw ? item.raw : item.physical)
                                if (!isFinite(v)) continue
                                vals.push(v)
                                if (v < lo) lo = v
                                if (v > hi) hi = v
                            }
                            if (vals.length < 2) return
                            const span = hi > lo ? hi - lo : 1
                            const padTop = 8, padBot = 6
                            const usableH = Math.max(8, height - padTop - padBot)
                            const px = i => (i / (vals.length - 1)) * (width - 8) + 4
                            const py = v => height - padBot - ((v - lo) / span) * usableH

                            const grad = ctx.createLinearGradient(0, padTop, 0, height)
                            grad.addColorStop(0, Qt.rgba(line.r, line.g, line.b, 0.26))
                            grad.addColorStop(1, Qt.rgba(line.r, line.g, line.b, 0.0))
                            ctx.beginPath()
                            ctx.moveTo(px(0), height - padBot)
                            for (let i = 0; i < vals.length; i++) ctx.lineTo(px(i), py(vals[i]))
                            ctx.lineTo(px(vals.length - 1), height - padBot)
                            ctx.closePath()
                            ctx.fillStyle = grad
                            ctx.fill()

                            ctx.strokeStyle = line
                            ctx.lineWidth = 2.0
                            ctx.lineJoin = "round"
                            ctx.lineCap = "round"
                            ctx.beginPath()
                            for (let i = 0; i < vals.length; i++) {
                                if (i === 0) ctx.moveTo(px(i), py(vals[i]))
                                else ctx.lineTo(px(i), py(vals[i]))
                            }
                            ctx.stroke()

                            const lx = px(vals.length - 1)
                            const ly = py(vals[vals.length - 1])
                            ctx.fillStyle = Qt.rgba(line.r, line.g, line.b, 0.34)
                            ctx.beginPath()
                            ctx.arc(lx, ly, 5.5, 0, Math.PI * 2)
                            ctx.fill()
                            ctx.fillStyle = "#ffffff"
                            ctx.beginPath()
                            ctx.arc(lx, ly, 2.2, 0, Math.PI * 2)
                            ctx.fill()
                        }
                    }
                    Rectangle {
                        visible: card.tracePoints.length < 2
                        anchors.centerIn: parent
                        height: 24; radius: 12
                        width: waitLabel.implicitWidth + 20
                        color: skin.inset
                        border.color: skin.strokeSubtle
                        Text {
                            id: waitLabel
                            anchors.centerIn: parent
                            text: "正在采集趋势点…"
                            color: skin.muted; font.pixelSize: 11
                        }
                    }
                }
            }

            // 6. NOTE TILE
            Text {
                visible: card.kind === "note"
                anchors.fill: parent
                text: card.tile.text || "可在编辑模式中添加说明文字。"
                textFormat: Text.PlainText
                color: skin.textSecondary
                font.pixelSize: 13
                lineHeight: 1.5
                wrapMode: Text.Wrap
                elide: Text.ElideRight
            }

            // 7. CONTROL TILE
            ColumnLayout {
                visible: card.kind === "control"
                anchors.fill: parent
                spacing: 8
                Item { Layout.fillHeight: true }
                Text {
                    text: "当前读数  " + card.fullDisplay
                    textFormat: Text.PlainText
                    color: skin.text
                    font.family: "Consolas"; font.pixelSize: 14; font.weight: Font.DemiBold
                }
                ActionButton {
                    Layout.fillWidth: true
                    text: (card.sample && card.sample.writable) ? "写入目标值…" : "当前不可写入"
                    primary: !!(card.sample && card.sample.writable)
                    enabled: !card.editing && !card.preview && !!(card.sample && card.sample.writable)
                    onClicked: station.writePoint(card.tile.key || "")
                }
                Item { Layout.fillHeight: true }
            }

            // 7B. HMI BUTTON & TIMER CONTROLS
            HmiControl {
                visible: card.hmiAction
                anchors.fill: parent
                tile: card.tile
                position: card.pos
                locked: card.editing || card.preview
                writable: !!(card.sample && card.sample.writable)
                pointName: (card.sample && card.sample.name) ? card.sample.name : ""
                accent: card.accent
            }

            // 8. QML WIDGET HOST
            Loader {
                id: widgetLoader
                objectName: "boardWidgetLoader" + card.pos
                anchors.fill: parent
                active: card.kind === "qml"
                visible: active
                sourceComponent: WidgetHost {
                    preview: card.preview
                    fileName: card.tile.widget || ""
                    pointKey: card.tile.key || ""
                    title: card.tile.title || (card.sample && card.sample.name ? card.sample.name : "小组件")
                    minimum: card.rangeMin
                    maximum: card.rangeMax
                    accent: card.accent
                    useRaw: card.useRaw
                    editing: card.editing || card.preview
                    sample: card.sample || ({})
                }
            }
        }

        // Subtle footer divider
        Rectangle {
            visible: !card.standalone || card.editing
            Layout.fillWidth: true
            implicitHeight: 1
            color: skin.strokeSubtle
        }

        // Normal footer
        RowLayout {
            visible: !card.editing && !card.standalone
            Layout.fillWidth: true
            spacing: 6
            Text {
                text: (card.sample && card.sample.time) ? card.sample.time : ((card.sample && card.sample.status) ? card.sample.status : "等待采样")
                color: skin.muted; font.pixelSize: 11; font.family: "Consolas"
            }
            Item { Layout.fillWidth: true }
            Text {
                visible: !!(card.sample && card.sample.raw)
                text: "RAW " + ((card.sample && card.sample.raw) ? card.sample.raw : "—")
                textFormat: Text.PlainText
                color: skin.muted; font.pixelSize: 11; font.family: "Consolas"
                elide: Text.ElideRight
            }
        }

        // Edit footer
        RowLayout {
            visible: card.editing
            Layout.fillWidth: true
            spacing: 4
            Rectangle {
                visible: card.width >= 210
                implicitHeight: 22; radius: 6
                implicitWidth: spanChip.implicitWidth + 12
                color: skin.inset
                border.color: skin.strokeSubtle
                Text {
                    id: spanChip
                    anchors.centerIn: parent
                    text: (Number(card.tile.span || 1)) + " 列"
                    color: skin.muted; font.pixelSize: 11; font.family: "Consolas"; font.weight: Font.Medium
                }
            }
            Item { Layout.fillWidth: true }
            ActionButton { objectName: "boardNarrow" + card.pos; text: "−"; compact: true; implicitHeight: 24; horizontalPadding: 7; enabled: Number(card.tile.span || 1) > 1; onClicked: card.resize(card.pos, -1) }
            ActionButton { objectName: "boardWiden" + card.pos; text: "+"; compact: true; implicitHeight: 24; horizontalPadding: 7; enabled: Number(card.tile.span || 1) < 4; onClicked: card.resize(card.pos, 1) }
            ActionButton { objectName: "boardConfigure" + card.pos; text: "设置"; compact: true; implicitHeight: 24; horizontalPadding: 8; onClicked: card.configure(card.pos) }
            ActionButton { objectName: "boardRemove" + card.pos; text: "移除"; compact: true; danger: true; implicitHeight: 24; horizontalPadding: 8; onClicked: card.remove(card.pos) }
        }
    }

    // Right-edge column resize grip
    MouseArea {
        id: resizeGrip
        objectName: "boardResize" + card.pos
        visible: card.editing
        anchors { right: parent.right; top: parent.top; bottom: parent.bottom; topMargin: 12; bottomMargin: 12 }
        width: 10
        z: 6
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SizeHorCursor
        property real startX: 0
        property real startWidth: 0
        onPressed: e => {
            startX = mapToItem(dashboard, e.x, 0).x
            startWidth = card.width
        }
        onPositionChanged: e => {
            if (!pressed) return
            const dx = mapToItem(dashboard, e.x, 0).x - startX
            const target = Math.max(1, Math.min(card.columns, Math.round((startWidth + dx + 12) / Math.max(80, card.tileUnit))))
            card.spanSet(card.pos, target)
        }
        Rectangle {
            anchors.centerIn: parent
            width: parent.containsMouse || parent.pressed ? 4 : 2
            height: 36; radius: 2
            color: parent.containsMouse || parent.pressed ? skin.accent : skin.stroke
        }
    }
}
