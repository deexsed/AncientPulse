import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ApplicationWindow {
    id: window
    required property var session
    required property bool canHide
    width: 960
    height: 730
    minimumWidth: 640
    minimumHeight: 530
    title: "GSIstat Tracker"
    color: "#10141b"
    font.family: "Segoe UI"
    font.pixelSize: 14
    palette.window: color
    palette.windowText: "#eef2f7"
    palette.text: "#eef2f7"
    palette.base: "#161c25"
    palette.button: "#253140"
    palette.buttonText: "#eef2f7"
    palette.highlight: "#89d4bd"
    palette.highlightedText: "#10141b"
    palette.mid: "#364252"
    onClosing: close => {
        if (canHide) {
            close.accepted = false
            hide()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 18
        RowLayout {
            Layout.fillWidth: true
            Label {
                text: "GSIstat Tracker"
                font.pixelSize: 26
                font.weight: Font.DemiBold
                Layout.fillWidth: true
            }
            Rectangle {
                implicitWidth: connectionText.implicitWidth + 25
                implicitHeight: 33
                radius: 16
                color: "#202d36"
                Label {
                    id: connectionText
                    anchors.centerIn: parent
                    text: window.session.status.connection
                    color: "#aee7d4"
                }
            }
        }
        TabBar {
            id: nav
            Layout.fillWidth: true
            TabButton { text: qsTr("Матч") }
            TabButton { text: qsTr("История") }
            TabButton { text: qsTr("Устройство") }
        }
        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: nav.currentIndex
            MatchPage { session: window.session }
            HistoryPage { session: window.session }
            DevicePage { session: window.session }
        }
    }
}
