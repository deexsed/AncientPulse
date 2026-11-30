pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import AncientPulse

SpinBox {
    id: spin
    hoverEnabled: true
    background: PixelFrame {
        fill: Theme.background
        stroke: spin.activeFocus ? Theme.blue : Theme.border
    }
    down.indicator: StepControl {
        x: spin.mirrored ? spin.width - width : 0
        pressed: spin.down.pressed
    }
    up.indicator: StepControl {
        x: spin.mirrored ? 0 : spin.width - width
        pressed: spin.up.pressed
        plus: true
    }

    component StepControl: PixelFrame {
        required property bool pressed
        property bool plus: false
        y: 0
        implicitWidth: 32
        width: 32
        height: spin.height
        step: 3
        fill: pressed ? Theme.background : Theme.tile
        stroke: pressed ? Theme.blue : Theme.border
        Rectangle { anchors.centerIn: parent; width: 10; height: 2; color: Theme.text }
        Rectangle { visible: parent.plus; anchors.centerIn: parent; width: 2; height: 10; color: Theme.text }
    }
}
