pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import GSIstat.Tracker

ColumnLayout {
    id: chart
    required property var points
    spacing: 8
    Canvas {
        id: graph
        Layout.fillWidth: true
        Layout.preferredHeight: 102
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        Connections { target: chart; function onPointsChanged() { graph.requestPaint() } }
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            const data = chart.points
            if (!data.length)
                return
            const bottom = height - 1
            const dx = width / data.length
            const maximumHits = Math.max(1, ...data.map(point => point.hits))
            const maximumGpm = Math.max(1, ...data.map(point => point.gpm))
            ctx.strokeStyle = Theme.border
            ctx.lineWidth = 1
            for (let i = 1; i <= 3; ++i) {
                ctx.beginPath()
                ctx.moveTo(0, height * i / 3 - 1)
                ctx.lineTo(width, height * i / 3 - 1)
                ctx.stroke()
            }
            ctx.fillStyle = Theme.blue
            for (let i = 0; i < data.length; ++i) {
                if (data[i].hits < 0)
                    continue
                const h = Math.max(2, 0.85 * height * data[i].hits / maximumHits)
                ctx.fillRect(dx * (i + 0.28), bottom - h, dx * 0.44, h)
            }
            ctx.strokeStyle = Theme.gold
            ctx.lineWidth = 2
            ctx.beginPath()
            let connected = false
            for (let i = 0; i < data.length; ++i) {
                if (data[i].gpm < 0) {
                    connected = false
                    continue
                }
                const x = dx * (i + 0.5)
                const y = bottom - 0.85 * height * data[i].gpm / maximumGpm
                if (connected)
                    ctx.lineTo(x, y)
                else {
                    ctx.moveTo(x - 2, y)
                    ctx.lineTo(x + 2, y)
                }
                connected = true
            }
            ctx.stroke()
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 0
        Repeater {
            model: chart.points
            HudText {
                required property var modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                horizontalAlignment: Qt.AlignHCenter
                text: modelData.minute + ":00"
                color: Theme.muted
                pixelSize: 11
                ToolTip.text: qsTr("Last hits: %1 · GPM: %2").arg(modelData.hits < 0 ? "—" : modelData.hits)
                    .arg(modelData.gpm < 0 ? "—" : modelData.gpm)
                ToolTip.visible: minuteHover.hovered
                HoverHandler { id: minuteHover }
            }
        }
    }
}
