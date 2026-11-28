pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import GSIstat.Tracker

ApplicationWindow {
    id: window
    required property var session
    required property bool canHide
    property int section: 0
    readonly property var status: session.status
    readonly property bool linked: !!status.selectedChannel
    readonly property bool gsi: status.gsiAge >= 0 && status.gsiAge < 8
    readonly property bool compact: width < 830
    width: 1210
    height: 850
    minimumWidth: 645
    minimumHeight: 550
    title: "GSIstat Tracker"
    color: Theme.background
    palette.window: Theme.background
    palette.windowText: Theme.text
    palette.text: Theme.text
    palette.base: Theme.background
    palette.button: Theme.tile
    palette.buttonText: Theme.text
    palette.highlight: Theme.blue
    palette.highlightedText: Theme.background
    palette.mid: Theme.border
    palette.placeholderText: Theme.muted

    onClosing: close => {
        if (canHide) {
            close.accepted = false
            hide()
        }
    }

    Shortcut { sequence: "Alt+1"; onActivated: window.section = 0 }
    Shortcut { sequence: "Alt+2"; onActivated: window.section = 1 }
    Shortcut { sequence: "Alt+3"; onActivated: window.section = 2 }

    header: Pane {
        padding: 0
        implicitHeight: 69
        background: Rectangle {
            color: Theme.surface
            Rectangle { height: 1; width: parent.width; anchors.bottom: parent.bottom; color: Theme.border }
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: window.compact ? 14 : 24
            anchors.rightMargin: window.compact ? 14 : 24
            spacing: 12
            Image {
                source: "qrc:/assets/app-icon.png"
                Layout.preferredWidth: 42
                Layout.preferredHeight: 42
                sourceSize.width: 84
                sourceSize.height: 84
            }
            HudText {
                text: "GSIstat"
                pixelSize: 22
            }
            Item { Layout.fillWidth: true }
            Rectangle {
                Layout.preferredWidth: window.compact ? 275 : 330
                Layout.preferredHeight: 40
                radius: 10
                color: Theme.background
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 4
                    spacing: 2
                    Repeater {
                        model: [qsTr("Live match"), qsTr("History"), qsTr("Device")]
                        delegate: Button {
                            id: tab
                            required property int index
                            required property string modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            text: modelData
                            readonly property bool selected: window.section === index
                            onClicked: window.section = index
                            contentItem: HudText {
                                text: tab.text
                                horizontalAlignment: Qt.AlignHCenter
                                color: tab.selected ? Theme.text : Theme.muted
                                pixelSize: 14
                                Accessible.ignored: true
                            }
                            background: Rectangle {
                                radius: 7
                                color: tab.selected ? Theme.tile : tab.hovered ? Theme.surface : "transparent"
                                border.color: tab.visualFocus ? Theme.blue : "transparent"
                            }
                        }
                    }
                }
            }
            Item { Layout.fillWidth: true }
            HudText {
                visible: !window.compact
                text: window.gsi && window.status.gameLive ? qsTr("LIVE") : qsTr("STANDBY")
                color: window.gsi && window.status.gameLive ? Theme.green : Theme.muted
                pixelSize: 13
            }
            ToolButton {
                visible: window.canHide
                text: "⌄"
                font.pixelSize: 21
                Accessible.name: qsTr("Hide in tray")
                ToolTip.visible: hovered
                ToolTip.text: Accessible.name
                onClicked: window.hide()
            }
        }
    }

    StackLayout {
        anchors.fill: parent
        anchors.margins: window.compact ? 14 : 24
        currentIndex: window.section
        MatchPage { session: window.session; onOpenDevice: window.section = 2 }
        HistoryPage { session: window.session }
        DevicePage { session: window.session }
    }

    footer: Pane {
        padding: 0
        implicitHeight: 34
        background: Rectangle {
            color: Theme.surface
            Rectangle { height: 1; width: parent.width; color: Theme.border }
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            spacing: 8
            Rectangle { implicitWidth: 6; implicitHeight: 6; radius: 3; color: window.gsi ? Theme.green : Theme.muted }
            HudText {
                text: window.gsi ? qsTr("Dota 2 connected") : qsTr("Waiting for Dota 2")
                color: Theme.muted
                pixelSize: 12
            }
            HudText { text: "·"; color: Theme.muted; pixelSize: 12 }
            Rectangle { implicitWidth: 6; implicitHeight: 6; radius: 3; color: window.linked ? Theme.blue : Theme.muted }
            HudText { text: window.status.connection; color: Theme.muted; pixelSize: 12; overflow: PixelText.Elide }
            Item { Layout.fillWidth: true }
            HudText {
                visible: !!window.status.operation
                text: window.status.operation
                color: window.status.operationOk ? Theme.green : Theme.red
                pixelSize: 12
                overflow: PixelText.Elide
                Layout.maximumWidth: window.width * 0.42
            }
        }
    }
}
