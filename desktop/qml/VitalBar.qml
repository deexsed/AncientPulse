import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AncientPulse

ColumnLayout {
    id: vital
    required property string title
    required property string value
    required property real ratio
    required property color tint
    spacing: 6
    RowLayout {
        Layout.fillWidth: true
        HudText { text: vital.title; color: Theme.muted; pixelSize: 12; Layout.fillWidth: true }
        HudText { text: vital.value; pixelSize: 15 }
    }
    ProgressBar {
        Layout.fillWidth: true
        implicitHeight: 8
        value: vital.ratio
        Accessible.name: vital.title + " " + vital.value
        background: Rectangle { color: Theme.background; border.color: Theme.border }
        contentItem: Item {
            Rectangle { width: parent.width * vital.ratio; height: parent.height; color: vital.tint }
        }
    }
}
