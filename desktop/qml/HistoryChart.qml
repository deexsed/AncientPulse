pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AncientPulse

ColumnLayout {
    id: chart
    required property var points
    required property var markers
    required property int duration
    readonly property int end: Math.max(60, duration, points.length ? points[points.length - 1].clock : 0)
    readonly property int maxHits: points.reduce((max, point) => Math.max(max, point.hits), 0)
    readonly property int maxNet: points.reduce((max, point) => Math.max(max, point.net), 0)
    spacing: 5

    function time(clock) {
        return Math.floor(clock / 60) + ":" + String(clock % 60).padStart(2, "0")
    }

    Canvas {
        id: graph
        Layout.fillWidth: true
        Layout.preferredHeight: 130
        readonly property var nearest: {
            if (!hover.hovered || !chart.points.length) return null
            const clock = (hover.point.position.x - 5) / Math.max(1, width - 10) * chart.end
            const point = chart.points.reduce((best, sample) =>
                Math.abs(sample.clock - clock) < Math.abs(best.clock - clock) ? sample : best)
            return Math.abs(point.clock - clock) <= 40 ? point : null
        }

        function xAt(clock) {
            return Math.round(5 + (width - 10) * clock / chart.end)
        }

        function drawSeries(ctx, field, max, color, thickness) {
            let previous = null
            ctx.strokeStyle = color
            ctx.fillStyle = color
            ctx.lineWidth = thickness
            for (const sample of chart.points) {
                if (sample[field] < 0) {
                    previous = null
                    continue
                }
                const x = xAt(sample.clock)
                const y = Math.round(height - 10 - (height - 22) * sample[field] / Math.max(1, max))
                if (previous && Math.floor(sample.clock / 60) - Math.floor(previous.clock / 60) === 1) {
                    ctx.beginPath()
                    ctx.moveTo(previous.x, previous.y)
                    ctx.lineTo(x, y)
                    ctx.stroke()
                }
                ctx.fillRect(x - 1, y - 1, 3, 3)
                previous = {x: x, y: y, clock: sample.clock}
            }
        }

        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onNearestChanged: requestPaint()
        Connections {
            target: chart
            function onPointsChanged() { graph.requestPaint() }
            function onMarkersChanged() { graph.requestPaint() }
            function onEndChanged() { graph.requestPaint() }
        }
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            ctx.fillStyle = Theme.background
            ctx.fillRect(0, 0, width, height)
            ctx.fillStyle = Theme.border
            for (let i = 0; i < 4; ++i)
                ctx.fillRect(5, Math.round(10 + i * (height - 20) / 3), width - 10, 1)
            drawSeries(ctx, "hits", chart.maxHits, Theme.blue, 3)
            drawSeries(ctx, "net", chart.maxNet, Theme.gold, 1)
            for (const event of chart.markers) {
                if (event.clock < 0 || event.clock > chart.end) continue
                ctx.fillStyle = event.kind === "deaths" ? Theme.red : event.kind === "item" ? Theme.gold : Theme.green
                ctx.fillRect(xAt(event.clock) - 1, 1, 3, 6)
            }
            if (nearest) {
                ctx.fillStyle = Theme.muted
                ctx.fillRect(xAt(nearest.clock), 9, 1, height - 17)
            }
        }
        HoverHandler { id: hover }
        ToolTip.visible: !!graph.nearest
        ToolTip.delay: 110
        ToolTip.text: graph.nearest ? qsTr("%1 · LH %2 · Net worth %3").arg(graph.nearest.time)
            .arg(graph.nearest.hits < 0 ? "—" : graph.nearest.hits)
            .arg(graph.nearest.net < 0 ? "—" : (graph.nearest.estimated ? "≈" : "") + graph.nearest.net)
            : ""
        Accessible.name: qsTr("Minute chart of cumulative last hits and net worth")
    }
    RowLayout {
        Layout.fillWidth: true
        HudText { text: "0:00"; color: Theme.muted; pixelSize: 11 }
        Item { Layout.fillWidth: true }
        HudText { text: chart.time(Math.floor(chart.end / 2)); color: Theme.muted; pixelSize: 11 }
        Item { Layout.fillWidth: true }
        HudText { text: chart.time(chart.end); color: Theme.muted; pixelSize: 11 }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 12
        HudText {
            text: qsTr("Last hits · %1 max").arg(chart.maxHits)
            visible: chart.points.some(point => point.hits >= 0)
            color: Theme.blue
            pixelSize: 12
        }
        HudText {
            text: qsTr("Net worth · %1 max").arg(chart.maxNet)
            visible: chart.points.some(point => point.net >= 0)
            color: Theme.gold
            pixelSize: 12
        }
    }
    RowLayout {
        visible: chart.markers.length > 0
        Layout.fillWidth: true
        spacing: 11
        HudText { text: qsTr("Markers"); color: Theme.muted; pixelSize: 11 }
        HudText { text: qsTr("Deaths"); color: Theme.red; pixelSize: 11 }
        HudText { text: qsTr("Items"); color: Theme.gold; pixelSize: 11 }
        HudText { text: qsTr("Objectives"); color: Theme.green; pixelSize: 11 }
    }
}
