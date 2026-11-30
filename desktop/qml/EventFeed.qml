pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AncientPulse

ColumnLayout {
    id: feed
    required property var events
    property string emptyText: qsTr("No events captured yet")
    property int filter: 0
    property bool showObjectives: false
    readonly property var objectiveKinds: ["roshan_killed", "aegis_picked_up", "aegis_denied", "tormentor_killed"]
    readonly property var filtered: events.filter(event => {
        if (filter === 1)
            return ["kills", "deaths", "assists", "low_hp"].includes(event.kind)
        if (filter === 2)
            return ["item", "item_ready"].includes(event.kind)
        if (filter === 3)
            return ["level", "ultimate", "finish"].includes(event.kind)
        if (filter === 4)
            return objectiveKinds.includes(event.kind)
        return true
    })
    spacing: 12

    component FeedText: HudText {
        property bool centered: false
        property bool wrap: false
        pixelSize: 14
        horizontalAlignment: centered ? Qt.AlignHCenter : Qt.AlignLeft
        overflow: wrap ? PixelText.Wrap : PixelText.Elide
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 5
        Repeater {
            model: feed.showObjectives
                ? [qsTr("All"), qsTr("Combat"), qsTr("Items"), qsTr("Progress"), qsTr("Objectives")]
                : [qsTr("All"), qsTr("Combat"), qsTr("Items"), qsTr("Progress")]
            delegate: PixelButton {
                id: category
                required property int index
                required property string modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                text: modelData
                active: feed.filter === index
                onClicked: feed.filter = index
                padding: 6
                contentItem: FeedText {
                    text: category.text
                    color: category.active ? Theme.blue : Theme.muted
                    centered: true
                    pixelSize: 12
                    Accessible.ignored: true
                }

            }
        }
    }
    FeedText {
        visible: !feed.filtered.length
        Layout.fillWidth: true
        text: feed.events.length ? qsTr("No events in this category") : feed.emptyText
        color: Theme.muted
        wrap: true
    }
    ListView {
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        spacing: 3
        model: feed.filtered
        ScrollBar.vertical: ScrollBar {}
        delegate: PixelFrame {
            id: row
            required property var modelData
            readonly property color accent: row.modelData.kind === "deaths" || row.modelData.kind === "low_hp" ? Theme.red
                : row.modelData.kind === "item" || row.modelData.kind === "item_ready" ? Theme.gold
                : row.modelData.kind === "kills" || feed.objectiveKinds.includes(row.modelData.kind) ? Theme.green : Theme.blue
            width: ListView.view.width - 8
            height: Math.max(47, rowContent.implicitHeight + 12)
            fill: Theme.tile
            RowLayout {
                id: rowContent
                anchors.fill: parent
                anchors.margins: 9
                spacing: 8
                Rectangle { Layout.preferredWidth: 3; Layout.preferredHeight: 18; color: row.accent }
                HudText {
                    text: row.modelData.time
                    color: row.accent
                    pixelSize: 13
                    Layout.preferredWidth: 52
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    FeedText { text: row.modelData.label; Layout.fillWidth: true }
                    FeedText {
                        visible: !!row.modelData.detail
                        text: row.modelData.detail || ""
                        Layout.fillWidth: true
                        pixelSize: 11
                        color: Theme.muted
                    }
                }
            }
        }
    }
}
