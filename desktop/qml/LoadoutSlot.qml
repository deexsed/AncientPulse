pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AncientPulse

PixelFrame {
    id: card
    required property var slot
    fill: Theme.tile
    readonly property color accent: slot.ultimate ? Theme.gold : slot.neutral ? Theme.blue : slot.ready ? Theme.green : Theme.tile
    implicitHeight: 54
    implicitWidth: 190
    RowLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 9
        Rectangle {
            color: card.accent
            Layout.preferredHeight: 25
            Layout.preferredWidth: 3
        }
        Rectangle {
            Layout.preferredWidth: 41
            Layout.preferredHeight: 41
            color: Theme.background
            Image {
                anchors.fill: parent
                anchors.margins: 2
                source: "image://atlas/" + encodeURIComponent(card.slot.key)
                fillMode: Image.PreserveAspectFit
                opacity: card.slot.muted ? 0.43 : 1
                smooth: false
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3
            HudText {
                text: card.slot.name
                Layout.fillWidth: true
                pixelSize: 14
                overflow: PixelText.Elide
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                visible: card.slot.level >= 0
                Repeater {
                    model: Math.max(card.slot.ultimate ? 3 : 4, card.slot.level)
                    Rectangle {
                        required property int index
                        height: 5
                        width: 6
                        color: index < card.slot.level ? (card.slot.ultimate ? Theme.gold : Theme.blue) : Theme.border
                    }
                }
            }
            HudText {
                visible: card.slot.level < 0 && !!card.slot.details
                text: card.slot.details
                Layout.fillWidth: true
                color: Theme.muted
                pixelSize: 11
                overflow: PixelText.Elide
            }
        }
        ColumnLayout {
            visible: !!card.slot.cooldown || !!card.slot.seen
            spacing: 2
            HudText { visible: !!card.slot.cooldown; text: card.slot.cooldown; color: Theme.gold; pixelSize: 14 }
            HudText { visible: !!card.slot.seen; text: card.slot.seen; color: Theme.muted; pixelSize: 11 }
        }
    }
    HoverHandler { id: hover }
    ToolTip.visible: hover.hovered
    ToolTip.delay: 350
    ToolTip.text: slot.name + (slot.details ? " · " + slot.details : "") +
        (slot.seen ? "\n" + qsTr("First seen at %1").arg(slot.seen) : "")
    Accessible.name: slot.name + (slot.details ? " · " + slot.details : "")
}
