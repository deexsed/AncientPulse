pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AncientPulse

ApplicationWindow {
    id: window
    required property var session
    required property bool canHide
    property int section: 0
    property bool setupPrompted: false
    readonly property var status: session.status
    readonly property bool linked: !!status.selectedChannel
    readonly property bool gsi: status.gsiAge >= 0 && status.gsiAge < 8
    readonly property bool compact: width < 830
    width: 1210
    height: 850
    minimumWidth: 645
    minimumHeight: 550
    title: Qt.application.displayName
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

    function maybeOpenSetup() {
        if (visible && !setupPrompted && !session.setupComplete) {
            setupPrompted = true
            setup.open()
        }
    }

    Component.onCompleted: Qt.callLater(maybeOpenSetup)
    onVisibleChanged: if (visible) Qt.callLater(maybeOpenSetup)

    SetupWizard {
        id: setup
        parent: Overlay.overlay
        session: window.session
        onOpenDevice: window.section = 2
        onOpenLiveMatch: window.section = 0
    }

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
            Rectangle { height: 2; width: parent.width; anchors.bottom: parent.bottom; color: Theme.border }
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
                smooth: false
            }
            HudText {
                text: window.title
                pixelSize: window.compact ? 18 : 22
            }
            Item { Layout.fillWidth: true }
            PixelFrame {
                Layout.preferredWidth: window.compact ? 275 : 330
                Layout.preferredHeight: 40
                fill: Theme.background
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 4
                    spacing: 2
                    Repeater {
                        model: [qsTr("Live match"), qsTr("History"), qsTr("Device")]
                        delegate: PixelButton {
                            id: tab
                            required property int index
                            required property string modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            text: modelData
                            font.pixelSize: 13
                            leftPadding: 5
                            rightPadding: 5
                            active: window.section === index
                            onClicked: window.section = index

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
            PixelButton {
                visible: window.canHide
                text: "⌄"
                font.pixelSize: 18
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
        MatchPage {
            session: window.session
            onOpenDevice: window.section = 2
            onOpenSetup: setup.open()
        }
        HistoryPage { session: window.session }
        DevicePage {
            session: window.session
            onOpenSetup: setup.open()
        }
    }

    footer: Pane {
        padding: 0
        implicitHeight: 34
        background: Rectangle {
            color: Theme.surface
            Rectangle { height: 2; width: parent.width; color: Theme.border }
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            spacing: 8
            Rectangle { implicitWidth: 6; implicitHeight: 6; color: window.gsi ? Theme.green : Theme.muted }
            HudText {
                text: window.gsi ? qsTr("Dota 2 connected") : qsTr("Waiting for Dota 2")
                color: Theme.muted
                pixelSize: 12
            }
            HudText { text: "·"; color: Theme.muted; pixelSize: 12 }
            Rectangle { implicitWidth: 6; implicitHeight: 6; color: window.linked ? Theme.blue : Theme.muted }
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
