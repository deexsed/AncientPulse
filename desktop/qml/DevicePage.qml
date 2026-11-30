pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import AncientPulse

ScrollView {
    id: page
    required property var session
    signal openSetup()
    readonly property var status: session.status
    contentWidth: availableWidth
    clip: true

    function applyPreferences() {
        const saved = session.preferences
        ssid.text = saved.ssid ?? ""
        idle.value = saved.idle ?? 120
        hp.value = saved.hp ?? 25
        for (let i = 0; i < notices.count; ++i) {
            const option = notices.itemAt(i) as CheckBox
            option.checked = !!((saved.notices ?? 126) & (1 << (i + 1)))
        }
    }
    Connections {
        target: page.session
        function onPreferencesChanged() { page.applyPreferences() }
    }
    onVisibleChanged: if (visible && session.preferences.idle === undefined && !!status.selectedChannel)
                          session.loadPreferences("")

    FileDialog {
        id: firmware
        title: qsTr("Choose an ESP32-C3 app image")
        options: FileDialog.DontUseNativeDialog
        nameFilters: [qsTr("Firmware image (*.bin)")]
        onAccepted: confirmUpload.open()
    }
    Dialog {
        id: confirmUpload
        anchors.centerIn: Overlay.overlay
        title: qsTr("Install firmware?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        modal: true
        background: PixelFrame { stroke: Theme.blue }
        HudText {
            text: qsTr("The ESP32 will restart once the image is verified.")
            overflow: PixelText.Wrap
            width: 325
        }
        onAccepted: page.session.uploadFirmware(firmware.selectedFile)
    }

    ColumnLayout {
        width: page.availableWidth
        spacing: 14
        Panel {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    HudText { text: qsTr("Connection diagnostics"); pixelSize: 20; Layout.fillWidth: true }
                    PixelButton {
                        id: copy
                        text: copyReset.running ? qsTr("Copied") : qsTr("Copy report")
                        onClicked: { page.session.copyDiagnostics(); copyReset.restart() }
                    }
                    Timer { id: copyReset; interval: 1900 }
                }
                HudText {
                    Layout.fillWidth: true
                    overflow: PixelText.Wrap
                    color: page.status.listening ? Theme.muted : Theme.red
                    text: page.status.listening ? qsTr("GSI listener · 127.0.0.1:8080")
                                                : qsTr("Local port 8080 is unavailable. Close the other GSI bridge and check again in Dota 2 setup.")
                }
                HudText {
                    Layout.fillWidth: true; overflow: PixelText.Wrap
                    text: page.status.config
                }
                PixelButton {
                    text: qsTr("Dota 2 setup")
                    onClicked: page.openSetup()
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Panel {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        padding: 12
                        background: PixelFrame { fill: Theme.tile }
                        ColumnLayout {
                            anchors.fill: parent
                            HudText { text: qsTr("Dota 2 packets"); color: Theme.muted }
                            HudText { text: String(page.status.receivedCount ?? 0); pixelSize: 23; color: Theme.blue }
                            HudText {
                                Layout.fillWidth: true; overflow: PixelText.Wrap; color: Theme.muted
                                text: page.status.gsiAge < 0 ? qsTr("No packets yet")
                                    : qsTr("Last packet %1s ago").arg(page.status.gsiAge)
                            }
                        }
                    }
                    Panel {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        padding: 12
                        background: PixelFrame { fill: Theme.tile }
                        ColumnLayout {
                            anchors.fill: parent
                            HudText { text: qsTr("ESP32 acknowledgements"); color: Theme.muted }
                            HudText { text: String(page.status.deliveredCount ?? 0); pixelSize: 23; color: Theme.green }
                            HudText {
                                Layout.fillWidth: true; overflow: PixelText.Wrap; color: Theme.muted
                                text: page.status.deliveredAge < 0 ? qsTr("No acknowledgements yet")
                                    : qsTr("%1 · %2s ago").arg(page.status.channel).arg(page.status.deliveredAge)
                            }
                        }
                    }
                }
                HudText {
                    visible: !!page.status.address
                    text: qsTr("ESP32 address · %1").arg(page.status.address)
                    color: Theme.muted
                }
                HudText {
                    visible: !page.status.selectedChannel
                    Layout.fillWidth: true; overflow: PixelText.Wrap
                    color: Theme.gold
                    text: qsTr("Connect the ESP32 with a data cable, or put both devices on the same Wi-Fi network.")
                }
                PixelCheckBox {
                    text: qsTr("Start in the tray with Windows")
                    checked: page.status.autostart
                    onClicked: page.session.setAutostart(checked)
                }
            }
        }
        Panel {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 10
                HudText { text: qsTr("ESP32 settings"); pixelSize: 20 }
                RowLayout {
                    Layout.fillWidth: true
                    PixelField { id: ssid; Layout.fillWidth: true; placeholderText: qsTr("2.4 GHz Wi-Fi network"); maximumLength: 32 }
                    PixelField {
                        id: password
                        Layout.fillWidth: true
                        placeholderText: qsTr("New Wi-Fi password")
                        echoMode: TextInput.Password
                        maximumLength: 63
                    }
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: width >= 670 ? 4 : 2
                    rowSpacing: 6
                    HudText { text: qsTr("Screen timeout (seconds)"); Layout.fillWidth: true }
                    PixelSpinBox { id: idle; from: 15; to: 3600; value: 120; editable: true; Accessible.name: qsTr("Screen timeout in seconds") }
                    HudText { text: qsTr("Low-health threshold (%)"); Layout.fillWidth: true }
                    PixelSpinBox { id: hp; from: 5; to: 75; value: 25; editable: true; Accessible.name: qsTr("Low-health threshold in percent") }
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    Repeater {
                        id: notices
                        model: [qsTr("Items"), qsTr("Assists"), qsTr("Level up"), qsTr("Kills"), qsTr("Deaths"), qsTr("Low health")]
                        PixelCheckBox {
                            required property string modelData
                            text: modelData
                            checked: true
                        }
                    }
                }
                PixelCheckBox { id: recover; text: qsTr("Set up using the ESP32 recovery network") }
                PixelField {
                    id: recovery
                    Layout.fillWidth: true
                    visible: recover.checked
                    placeholderText: qsTr("Enter the recovery key shown on the TFT")
                    echoMode: TextInput.Password
                    maximumLength: 12
                }
                RowLayout {
                    Layout.fillWidth: true
                    PixelButton { text: qsTr("Read from ESP32"); onClicked: page.session.loadPreferences(recover.checked ? recovery.text : "") }
                    Item { Layout.fillWidth: true }
                    PixelButton {
                        text: qsTr("Save settings")
                        enabled: recover.checked ? recovery.text.length === 12 : page.session.preferences.idle !== undefined
                        onClicked: {
                            let mask = 0
                            for (let i = 0; i < notices.count; ++i) {
                                const option = notices.itemAt(i) as CheckBox
                                if (option.checked) mask |= 1 << (i + 1)
                            }
                            page.session.savePreferences({ssid: ssid.text, password: password.text,
                                idle: idle.value, hp: hp.value, notices: mask}, recover.checked ? recovery.text : "")
                            password.clear()
                        }
                    }
                }
            }
        }
        Panel {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                HudText { text: qsTr("Firmware update"); pixelSize: 20 }
                PixelButton { text: qsTr("Choose firmware"); enabled: page.status.progress < 0; onClicked: firmware.open() }
                ProgressBar {
                    Layout.fillWidth: true
                    visible: page.status.progress >= 0
                    id: uploadProgress
                    from: 0; to: 100; value: Math.max(0, page.status.progress)
                    implicitHeight: 10
                    background: PixelFrame { fill: Theme.background; step: 2 }
                    contentItem: Item {
                        Rectangle {
                            x: 2; y: 2
                            width: Math.floor(Math.max(0, parent.width - 4) * uploadProgress.visualPosition)
                            height: Math.max(0, parent.height - 4)
                            color: Theme.blue
                        }
                    }
                }
            }
        }
    }
}
