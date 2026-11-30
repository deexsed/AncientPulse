pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AncientPulse

Dialog {
    id: wizard
    required property var session
    signal openDevice()
    signal openLiveMatch()

    readonly property var status: session.status
    readonly property bool fresh: status.gsiAge >= 0 && status.gsiAge < 8
    property bool confirmed: false

    anchors.centerIn: parent
    width: Math.min(576, parent.width - 36)
    padding: 24
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    Accessible.name: qsTr("Set up Dota 2")
    background: PixelFrame { fill: Theme.surface; stroke: Theme.border }

    onAboutToShow: confirmed = fresh
    onFreshChanged: if (visible && fresh) confirmed = true
    onOpened: primary.forceActiveFocus(Qt.TabFocusReason)

    component CheckRow: RowLayout {
        id: row
        required property string label
        required property string result
        required property color tint
        spacing: 10

        Rectangle { implicitWidth: 7; implicitHeight: 7; color: row.tint }
        HudText {
            Layout.fillWidth: true
            text: row.label
            pixelSize: 14
            overflow: PixelText.Wrap
        }
        HudText {
            text: row.result
            color: row.tint
            pixelSize: 13
        }
    }

    component Instruction: HudText {
        Layout.fillWidth: true
        color: Theme.muted
        pixelSize: 16
        lineSpacing: 7
        overflow: PixelText.Wrap
    }

    contentItem: ColumnLayout {
        spacing: 20

        HudText {
            Layout.fillWidth: true
            text: wizard.confirmed ? qsTr("Dota 2 connected") : qsTr("Set up Dota 2")
            pixelSize: 26
            overflow: PixelText.Wrap
        }

        Panel {
            Layout.fillWidth: true
            padding: 14
            background: PixelFrame { fill: Theme.background }
            contentItem: ColumnLayout {
                spacing: 10

                CheckRow {
                    Layout.fillWidth: true
                    label: qsTr("Steam installation")
                    result: wizard.status.dotaFound ? qsTr("Found") : qsTr("Not found")
                    tint: wizard.status.dotaFound ? Theme.green : Theme.gold
                }
                CheckRow {
                    Layout.fillWidth: true
                    label: qsTr("GSI configuration")
                    result: wizard.status.configReady ? qsTr("Installed")
                        : !wizard.status.listening ? qsTr("Port unavailable")
                        : wizard.status.dotaFound ? qsTr("Needs attention") : qsTr("Pending")
                    tint: wizard.status.configReady ? Theme.green : Theme.gold
                }
                CheckRow {
                    Layout.fillWidth: true
                    label: qsTr("First Dota 2 data")
                    result: wizard.confirmed ? qsTr("Received") : qsTr("Waiting")
                    tint: wizard.confirmed ? Theme.green : Theme.muted
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 12

            Instruction {
                text: {
                    if (wizard.confirmed) {
                        return wizard.status.selectedChannel
                            ? qsTr("Game data is ready. You can manage the connected ESP32 on the Device page.")
                            : qsTr("Game data is ready. You can use Ancient Pulse on Windows or connect an ESP32 any time.")
                    }
                    if (!wizard.status.dotaFound) {
                        return qsTr("Install Dota 2 from your Steam Library, finish the download, then check again.")
                    }
                    if (!wizard.status.listening) {
                        return qsTr("Close the other GSI bridge or app using local port 8080, then check again.")
                    }
                    if (!wizard.status.configReady) {
                        return qsTr("%1 Check access to the Dota 2 folder, then check again.").arg(wizard.status.config)
                    }
                    return qsTr("In Steam, open Dota 2 properties. Under General, add this to Launch Options:")
                }
            }
            Panel {
                Layout.fillWidth: true
                visible: !wizard.confirmed && wizard.status.configReady
                padding: 10
                background: PixelFrame { fill: Theme.background }
                contentItem: RowLayout {
                    spacing: 10
                    HudText {
                        id: launchOption
                        Layout.fillWidth: true
                        text: "-gamestateintegration"
                        color: Theme.blue
                        pixelSize: 16
                        preserveCase: true
                    }
                    PixelButton {
                        Layout.minimumWidth: 98
                        text: copyFeedback.running ? qsTr("Copied") : qsTr("Copy")
                        Accessible.name: copyFeedback.running ? qsTr("Launch option copied") : qsTr("Copy launch option")
                        onClicked: {
                            launchOption.copyText()
                            copyFeedback.restart()
                        }
                    }
                    Timer { id: copyFeedback; interval: 1800 }
                }
            }
            Instruction {
                visible: !wizard.confirmed && wizard.status.configReady
                text: qsTr("Start Dota 2 (restart it if open), then open a hero demo or play a match.")
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            PixelButton {
                text: !wizard.confirmed ? qsTr("Set up later")
                    : wizard.status.selectedChannel ? qsTr("Device settings") : qsTr("Set up ESP32")
                onClicked: {
                    if (wizard.confirmed) {
                        wizard.session.completeSetup()
                        wizard.openDevice()
                    }
                    wizard.close()
                }
            }
            Item { Layout.fillWidth: true }
            PixelButton {
                id: primary
                active: true
                text: wizard.confirmed ? qsTr("Open Live match") : qsTr("Check again")
                onClicked: {
                    if (wizard.confirmed) {
                        wizard.session.completeSetup()
                        wizard.openLiveMatch()
                        wizard.close()
                    } else {
                        wizard.session.configureGsi()
                    }
                }
            }
        }
    }
}
