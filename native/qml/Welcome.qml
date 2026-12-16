import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: welcome
    Theme { id: skin }

    // The project rail is hidden until the first project is opened.
    SettingsEntry {
        anchors { left: parent.left; bottom: parent.bottom; margins: 6 }
    }

    function baseName(path) {
        const clean = path.replace(/[\\/]+$/, "")
        const slash = Math.max(clean.lastIndexOf("/"), clean.lastIndexOf("\\"))
        return slash >= 0 ? clean.slice(slash + 1) : clean
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(620, parent.width - 48)
        spacing: 22

        // Hero oscilloscope stage
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 146
            Canvas {
                anchors.fill: parent
                property bool dark: skin.dark
                onDarkChanged: requestPaint()
                onWidthChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    const w = width, h = height, mid = h / 2

                    // Soft radial blue glow
                    const glow = ctx.createRadialGradient(w / 2, mid, 8, w / 2, mid, Math.min(w * 0.42, 185))
                    glow.addColorStop(0, dark ? "rgba(77,143,247,0.20)" : "rgba(26,115,232,0.13)")
                    glow.addColorStop(0.55, dark ? "rgba(77,143,247,0.05)" : "rgba(26,115,232,0.03)")
                    glow.addColorStop(1, "rgba(77,143,247,0)")
                    ctx.fillStyle = glow
                    ctx.fillRect(0, 0, w, h)

                    // Subtle center-fading dot grid
                    ctx.fillStyle = dark ? "rgba(255,255,255,0.055)" : "rgba(20,30,50,0.065)"
                    for (let x = 22; x < w - 16; x += 22)
                        for (let y = 16; y < h - 12; y += 22) {
                            const fade = Math.max(0, 1 - Math.abs(x - w / 2) / (w * 0.48))
                            if (fade > 0.08) {
                                ctx.globalAlpha = fade
                                ctx.beginPath()
                                ctx.arc(x, y, 1.1, 0, Math.PI * 2)
                                ctx.fill()
                            }
                        }
                    ctx.globalAlpha = 1

                    // Secondary emerald harmonic trace
                    const secGrad = ctx.createLinearGradient(0, 0, w, 0)
                    const secRgb = dark ? "52,211,153" : "21,128,61"
                    secGrad.addColorStop(0, "rgba(" + secRgb + ",0)")
                    secGrad.addColorStop(0.24, "rgba(" + secRgb + ",0.24)")
                    secGrad.addColorStop(0.5, "rgba(" + secRgb + ",0.36)")
                    secGrad.addColorStop(0.76, "rgba(" + secRgb + ",0.24)")
                    secGrad.addColorStop(1, "rgba(" + secRgb + ",0)")
                    ctx.strokeStyle = secGrad
                    ctx.lineWidth = 1.3
                    ctx.beginPath()
                    for (let x = 10; x <= w - 10; x += 4) {
                        const t = (x - w / 2) / 58
                        const env = Math.exp(-t * t * 0.14)
                        const y = mid + 14 - Math.cos(t * 2.1) * 14 * env
                        if (x === 10) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                    }
                    ctx.stroke()

                    // Primary glowing blue trace
                    const baseRgb = dark ? "77,143,247" : "26,115,232"
                    const glowStroke = ctx.createLinearGradient(0, 0, w, 0)
                    glowStroke.addColorStop(0, "rgba(" + baseRgb + ",0)")
                    glowStroke.addColorStop(0.24, "rgba(" + baseRgb + ",0.16)")
                    glowStroke.addColorStop(0.5, "rgba(" + baseRgb + ",0.28)")
                    glowStroke.addColorStop(0.76, "rgba(" + baseRgb + ",0.16)")
                    glowStroke.addColorStop(1, "rgba(" + baseRgb + ",0)")

                    ctx.strokeStyle = glowStroke
                    ctx.lineWidth = 7.5
                    ctx.beginPath()
                    for (let x = 10; x <= w - 10; x += 3) {
                        const t = (x - w / 2) / 50
                        const env = Math.exp(-t * t * 0.15)
                        const y = mid - (Math.sin(t * 2.8) * 24 + Math.sin(t * 6.5) * 9) * env
                        if (x === 10) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                    }
                    ctx.stroke()

                    const strokeGrad = ctx.createLinearGradient(0, 0, w, 0)
                    strokeGrad.addColorStop(0, "rgba(" + baseRgb + ",0)")
                    strokeGrad.addColorStop(0.2, "rgba(" + baseRgb + ",0.58)")
                    strokeGrad.addColorStop(0.5, "rgba(" + baseRgb + ",0.98)")
                    strokeGrad.addColorStop(0.8, "rgba(" + baseRgb + ",0.58)")
                    strokeGrad.addColorStop(1, "rgba(" + baseRgb + ",0)")

                    ctx.strokeStyle = strokeGrad
                    ctx.lineWidth = 2.0
                    ctx.beginPath()
                    for (let x = 10; x <= w - 10; x += 3) {
                        const t = (x - w / 2) / 50
                        const env = Math.exp(-t * t * 0.15)
                        const y = mid - (Math.sin(t * 2.8) * 24 + Math.sin(t * 6.5) * 9) * env
                        if (x === 10) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                    }
                    ctx.stroke()
                }
            }

            // Concentric glass ring
            Rectangle {
                anchors.centerIn: parent
                width: 84; height: 84; radius: 24
                color: skin.dark ? "#164d8ff7" : "#141a73e8"
                border.color: skin.dark ? "#384d8ff7" : "#2a1a73e8"
                border.width: 1
            }

            Rectangle {
                objectName: "welcomeLogo"
                anchors.centerIn: parent
                width: 66; height: 66; radius: 18
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "#4489f8" }
                    GradientStop { position: 1.0; color: "#1d5fd6" }
                }
                border.color: "#4dffffff"
                border.width: 1
                Canvas {
                    anchors.fill: parent
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.strokeStyle = "#ffffff"
                        ctx.lineWidth = 4.6
                        ctx.lineCap = "round"
                        ctx.lineJoin = "round"
                        ctx.beginPath()
                        ctx.moveTo(10, 35); ctx.lineTo(21, 35); ctx.lineTo(28, 17)
                        ctx.lineTo(39, 49); ctx.lineTo(45, 30); ctx.lineTo(56, 30)
                        ctx.stroke()
                    }
                }
            }
        }

        // Align each line to the same center as the logo and quick-start cards.
        Column {
            Layout.fillWidth: true
            spacing: 8
            Text {
                objectName: "welcomeTitle"
                anchors.horizontalCenter: parent.horizontalCenter
                text: "ProbeStation"
                color: skin.text
                font.family: "Segoe UI"
                font.pixelSize: 28
                font.weight: Font.Bold
            }
            Rectangle {
                objectName: "welcomeBadge"
                anchors.horizontalCenter: parent.horizontalCenter
                implicitHeight: 24; radius: 12
                implicitWidth: badgeText.implicitWidth + 22
                color: skin.accentSoft
                border.color: skin.accentStroke
                Text {
                    id: badgeText
                    anchors.centerIn: parent
                    text: "工业测控 · Modbus 协议采集 · 实时可视化工作台"
                    color: skin.accent
                    font.pixelSize: 12
                    font.weight: Font.Medium
                }
            }
            Text {
                objectName: "welcomeDescription"
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(implicitWidth, parent.width)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                topPadding: 2
                text: "每个工程对应一台独立设备，支持多工程并行采集、实时曲线与自定义看板。"
                color: skin.muted
                font.pixelSize: 13
            }
        }

        // 3 Interactive Quick-Start Cards (responsive 3-col -> 1-col on narrow windows)
        GridLayout {
            objectName: "welcomeActions"
            Layout.fillWidth: true
            Layout.topMargin: 4
            columns: welcome.width < 540 ? 1 : 3
            columnSpacing: 12
            rowSpacing: 10

            // Card 1: New Project (Primary accented card)
            Rectangle {
                Layout.fillWidth: true; Layout.preferredWidth: 1
                implicitHeight: welcome.width < 540 ? 88 : 112
                radius: 12
                color: newOver.hovered ? (skin.dark ? "#22324d" : "#eef4fe") : skin.surface
                border.width: 1
                border.color: newOver.hovered ? skin.accent : skin.accentStroke
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        Rectangle {
                            implicitWidth: 32; implicitHeight: 32; radius: 8
                            color: skin.accent
                            Canvas {
                                anchors.fill: parent
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.strokeStyle = "#ffffff"
                                    ctx.lineWidth = 2
                                    ctx.lineCap = "round"
                                    ctx.beginPath()
                                    ctx.moveTo(16, 10); ctx.lineTo(16, 22)
                                    ctx.moveTo(10, 16); ctx.lineTo(22, 16)
                                    ctx.stroke()
                                }
                            }
                        }
                        Item { Layout.fillWidth: true }
                        Text { text: "Ctrl+N"; color: skin.accent; font.pixelSize: 10; font.family: "Consolas"; opacity: 0.8 }
                    }
                    ColumnLayout {
                        spacing: 2
                        Text { text: "新建工程"; color: skin.text; font.pixelSize: 14; font.weight: Font.DemiBold }
                        Text { text: "配置 TCP / RTU 设备与点位"; color: skin.muted; font.pixelSize: 11; elide: Text.ElideRight; Layout.fillWidth: true }
                    }
                }
                HoverHandler { id: newOver; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: station.action("add") }
            }

            // Card 2: Open Project
            Rectangle {
                Layout.fillWidth: true; Layout.preferredWidth: 1
                implicitHeight: welcome.width < 540 ? 88 : 112
                radius: 12
                color: openOver.hovered ? skin.raised : skin.surface
                border.width: 1
                border.color: openOver.hovered ? (skin.dark ? "#4a4e59" : "#c1cbd9") : skin.stroke
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        Rectangle {
                            implicitWidth: 32; implicitHeight: 32; radius: 8
                            color: skin.inset
                            border.color: skin.strokeSubtle
                            Canvas {
                                anchors.fill: parent
                                property color ink: openOver.hovered ? skin.accent : skin.textSecondary
                                onInkChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.strokeStyle = ink
                                    ctx.lineWidth = 1.6
                                    ctx.lineJoin = "round"
                                    ctx.beginPath()
                                    ctx.moveTo(8, 11); ctx.lineTo(8, 22); ctx.lineTo(24, 22)
                                    ctx.lineTo(24, 13.5); ctx.lineTo(16, 13.5); ctx.lineTo(14, 11)
                                    ctx.closePath()
                                    ctx.stroke()
                                }
                            }
                        }
                        Item { Layout.fillWidth: true }
                        Text { text: "Ctrl+O"; color: skin.muted; font.pixelSize: 10; font.family: "Consolas" }
                    }
                    ColumnLayout {
                        spacing: 2
                        Text { text: "打开工程…"; color: skin.text; font.pixelSize: 14; font.weight: Font.DemiBold }
                        Text { text: "加载本地 .psproj 工程文件"; color: skin.muted; font.pixelSize: 11; elide: Text.ElideRight; Layout.fillWidth: true }
                    }
                }
                HoverHandler { id: openOver; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: projects.open() }
            }

            // Card 3: Try Demo
            Rectangle {
                objectName: "tryDemo"
                Layout.fillWidth: true; Layout.preferredWidth: 1
                implicitHeight: welcome.width < 540 ? 88 : 112
                radius: 12
                color: demoOver.hovered ? (skin.dark ? "#1b2e26" : "#edf9f2") : skin.surface
                border.width: 1
                border.color: demoOver.hovered ? skin.goodStroke : skin.stroke
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        Rectangle {
                            implicitWidth: 32; implicitHeight: 32; radius: 8
                            color: skin.goodSoft
                            border.color: skin.goodStroke
                            Canvas {
                                anchors.fill: parent
                                property color ink: skin.good
                                onInkChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.strokeStyle = ink
                                    ctx.lineWidth = 1.8
                                    ctx.lineCap = "round"
                                    ctx.lineJoin = "round"
                                    ctx.beginPath()
                                    ctx.moveTo(7, 17); ctx.lineTo(11, 17); ctx.lineTo(13.5, 11)
                                    ctx.lineTo(17.5, 22); ctx.lineTo(20, 15); ctx.lineTo(25, 15)
                                    ctx.stroke()
                                }
                            }
                        }
                        Item { Layout.fillWidth: true }
                        Text { text: "演示"; color: skin.good; font.pixelSize: 10; font.weight: Font.Medium }
                    }
                    ColumnLayout {
                        spacing: 2
                        Text { text: "体验模拟采集"; color: skin.text; font.pixelSize: 14; font.weight: Font.DemiBold }
                        Text { text: "无需硬件即可预览曲线与看板"; color: skin.muted; font.pixelSize: 11; elide: Text.ElideRight; Layout.fillWidth: true }
                    }
                }
                HoverHandler { id: demoOver; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: station.action("demo") }
            }
        }

        // Recent projects card
        Rectangle {
            visible: projects.recent.length > 0
            Layout.fillWidth: true
            Layout.topMargin: 2
            implicitHeight: recentCol.implicitHeight + 24
            radius: 12
            color: skin.surface
            border.color: skin.stroke

            ColumnLayout {
                id: recentCol
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 6; Layout.rightMargin: 6; Layout.bottomMargin: 4
                    Text {
                        text: "最近打开"
                        color: skin.muted
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: projects.recent.length + " 个工程"
                        color: skin.muted
                        font.pixelSize: 11
                    }
                }
                Repeater {
                    model: projects.recent.slice(0, 5)
                    delegate: Rectangle {
                        required property string modelData
                        Layout.fillWidth: true
                        implicitHeight: 38
                        radius: 8
                        color: over.hovered ? skin.raised : "transparent"
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10; anchors.rightMargin: 10
                            spacing: 10
                            Rectangle {
                                implicitWidth: 24; implicitHeight: 24; radius: 6
                                color: over.hovered ? skin.accentSoft : skin.inset
                                Text {
                                    anchors.centerIn: parent
                                    text: "P"
                                    color: over.hovered ? skin.accent : skin.muted
                                    font.pixelSize: 11
                                    font.weight: Font.Bold
                                }
                            }
                            Text {
                                text: welcome.baseName(modelData)
                                textFormat: Text.PlainText
                                color: skin.text
                                font.pixelSize: 13
                                font.weight: Font.Medium
                                Layout.maximumWidth: 210
                                elide: Text.ElideRight
                            }
                            Text {
                                Layout.fillWidth: true
                                text: modelData
                                textFormat: Text.PlainText
                                color: skin.muted
                                font.pixelSize: 11
                                font.family: "Consolas"
                                elide: Text.ElideMiddle
                                horizontalAlignment: Text.AlignRight
                            }
                            Text {
                                text: "→"
                                color: skin.accent
                                opacity: over.hovered ? 1 : 0
                                font.pixelSize: 13
                            }
                        }
                        HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: projects.openFile(modelData) }
                        ToolTip.visible: over.hovered
                        ToolTip.delay: 500
                        ToolTip.text: modelData
                    }
                }
            }
        }
    }
}
