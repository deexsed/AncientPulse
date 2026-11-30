pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import AncientPulse

Button {
    id: button
    property bool active: false
    hoverEnabled: true
    padding: 8
    leftPadding: 12
    rightPadding: 12
    implicitHeight: Math.max(34, implicitContentHeight + topPadding + bottomPadding)
    contentItem: Item {
        implicitWidth: caption.implicitWidth
        implicitHeight: caption.implicitHeight
        HudText {
            id: caption
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: button.text
            pixelSize: button.font.pixelSize
            horizontalAlignment: Qt.AlignHCenter
            overflow: PixelText.Elide
            color: button.enabled ? Theme.text : Theme.muted
            Accessible.ignored: true
        }
    }
    background: PixelFrame {
        fill: button.down ? Theme.background : button.active || button.hovered ? Theme.tileRaised : Theme.tile
        stroke: button.visualFocus || button.active ? Theme.blue : button.hovered ? Theme.muted : Theme.border
        opacity: button.enabled ? 1 : 0.65
        Rectangle {
            visible: button.active
            x: 6
            y: parent.height - 3
            width: Math.max(0, parent.width - 12)
            height: 2
            color: Theme.blue
        }
    }
}
