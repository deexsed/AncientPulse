pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

RowLayout {
    id: page
    required property var session
    property string selected: ""
    property var events: []
    spacing: 12

    function refresh() {
        session.refreshHistory()
        const rows = session.matches
        if (!rows.some(row => row.id === selected))
            selected = rows.length ? rows[0].id : ""
        events = selected ? session.timeline(selected) : []
    }
    onVisibleChanged: if (visible) refresh()
    onSelectedChanged: events = selected ? session.timeline(selected) : []
    Timer { interval: 2500; repeat: true; running: page.visible; onTriggered: page.refresh() }

    Panel {
        Layout.fillHeight: true
        Layout.fillWidth: true
        Layout.preferredWidth: 2
        ColumnLayout {
            anchors.fill: parent
            Label { text: qsTr("Последние матчи"); font.pixelSize: 20; font.weight: Font.DemiBold }
            Label {
                visible: !page.session.matches.length
                text: page.session.status.database ? qsTr("Матчи ещё не записаны") : qsTr("База истории недоступна")
                color: "#a4b4c6"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 4
                model: page.session.matches
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: matchRow
                    required property var modelData
                    width: ListView.view.width - 12
                    highlighted: page.selected === modelData.id
                    onClicked: page.selected = modelData.id
                    Accessible.name: modelData.hero + " " + modelData.result
                    contentItem: ColumnLayout {
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            text: matchRow.modelData.hero || qsTr("Матч %1").arg(matchRow.modelData.id)
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            text: matchRow.modelData.result + " · " + matchRow.modelData.duration + " · " + matchRow.modelData.kda
                            color: "#a4b4c6"
                        }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            text: matchRow.modelData.updated + " · GPM " + matchRow.modelData.gpm + " · " + qsTr("Состояние %1").arg(matchRow.modelData.net)
                            color: "#a4b4c6"
                            font.pixelSize: 12
                        }
                    }
                }
            }
        }
    }
    Panel {
        Layout.fillHeight: true
        Layout.fillWidth: true
        Layout.preferredWidth: 3
        ColumnLayout {
            anchors.fill: parent
            Label { text: qsTr("События матча"); font.pixelSize: 20; font.weight: Font.DemiBold }
            Label {
                visible: !page.events.length
                text: page.selected ? qsTr("Для этого матча ещё нет событий") : qsTr("Выберите матч")
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: "#a4b4c6"
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                model: page.events
                spacing: 8
                clip: true
                ScrollBar.vertical: ScrollBar {}
                delegate: RowLayout {
                    id: eventRow
                    required property var modelData
                    width: ListView.view.width - 12
                    spacing: 14
                    Label { text: eventRow.modelData.time; color: "#aee7d4"; Layout.preferredWidth: 51; Layout.alignment: Qt.AlignTop }
                    Label {
                        text: eventRow.modelData.label + (eventRow.modelData.detail ? " · " + eventRow.modelData.detail : "")
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
}
