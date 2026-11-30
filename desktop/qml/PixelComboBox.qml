pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import AncientPulse

ComboBox {
    id: combo
    hoverEnabled: true
    padding: 8
    leftPadding: 10
    rightPadding: 27
    implicitWidth: Math.max(110, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(34, implicitContentHeight + topPadding + bottomPadding)
    contentItem: Item {
        implicitWidth: caption.implicitWidth
        implicitHeight: caption.implicitHeight
        HudText {
            id: caption
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: combo.displayText
            pixelSize: 13
            overflow: PixelText.Elide
            Accessible.ignored: true
        }
    }
    indicator: Item {
        x: combo.width - width - 9
        y: Math.floor((combo.height - height) / 2)
        width: 10
        height: 6
        Rectangle { width: 10; height: 2; color: Theme.muted }
        Rectangle { x: 2; y: 2; width: 6; height: 2; color: Theme.muted }
        Rectangle { x: 4; y: 4; width: 2; height: 2; color: Theme.muted }
    }
    background: PixelFrame {
        fill: combo.down || combo.hovered ? Theme.tileRaised : Theme.tile
        stroke: combo.visualFocus || combo.down ? Theme.blue : Theme.border
    }
}
