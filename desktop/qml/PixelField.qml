pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import AncientPulse

TextField {
    id: field
    padding: 8
    leftPadding: 11
    rightPadding: 11
    implicitHeight: Math.max(34, contentHeight + topPadding + bottomPadding)
    background: PixelFrame {
        fill: field.activeFocus ? Theme.tile : Theme.background
        stroke: field.activeFocus ? Theme.blue : Theme.border
    }
}
