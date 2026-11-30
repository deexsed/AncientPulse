pragma ComponentBehavior: Bound
import QtQuick
import AncientPulse

Item {
    id: frame
    property color fill: Theme.surface
    property color stroke: Theme.border
    property int step: 4
    property int edge: 1
    readonly property int cut: Math.min(step, Math.floor(Math.min(width, height) / 3))

    Rectangle { x: frame.cut; width: Math.max(0, frame.width - 2 * x); height: frame.height; color: frame.stroke }
    Rectangle { y: frame.cut; width: frame.width; height: Math.max(0, frame.height - 2 * y); color: frame.stroke }
    Rectangle {
        x: frame.cut + frame.edge
        y: frame.edge
        width: Math.max(0, frame.width - 2 * x)
        height: Math.max(0, frame.height - 2 * y)
        color: frame.fill
    }
    Rectangle {
        x: frame.edge
        y: frame.cut + frame.edge
        width: Math.max(0, frame.width - 2 * x)
        height: Math.max(0, frame.height - 2 * y)
        color: frame.fill
    }
}
