pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import AncientPulse

CheckBox {
    id: check
    hoverEnabled: true
    spacing: 9
    indicator: PixelFrame {
        x: check.leftPadding
        y: Math.floor((check.height - height) / 2)
        width: 19
        height: 19
        step: 2
        fill: check.down ? Theme.tileRaised : Theme.background
        stroke: check.visualFocus || check.hovered || check.checked ? Theme.blue : Theme.border
        Rectangle {
            visible: check.checked
            anchors.centerIn: parent
            width: 9
            height: 9
            color: Theme.blue
        }
    }
}
