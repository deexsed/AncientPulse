pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ScrollView {
    id: page
    required property var session
    readonly property var match: session.match
    readonly property bool active: match.hero !== undefined
    contentWidth: availableWidth
    clip: true

    ColumnLayout {
        width: page.availableWidth
        spacing: 14

        Panel {
            Layout.fillWidth: true
            RowLayout {
                anchors.fill: parent
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5
                    Label {
                        text: !page.active
                              ? (page.session.status.gsiAge < 0 ? qsTr("Ожидание Dota 2")
                                 : page.session.status.gsiAge >= 8 ? qsTr("Поток GSI прервался") : qsTr("Ожидание матча"))
                              : page.match.hero
                        font.pixelSize: 29
                        font.weight: Font.DemiBold
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                    Label {
                        color: "#a4b4c6"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: page.active ? qsTr("Уровень %1").arg(page.match.level) + (page.match.paused ? qsTr(" · пауза") : "")
                                          : page.session.status.config
                    }
                }
                ColumnLayout {
                    visible: page.active
                    Label { text: page.match.time ?? ""; font.pixelSize: 24; Layout.alignment: Qt.AlignRight }
                    Label { text: page.match.score ?? ""; color: "#aee7d4"; Layout.alignment: Qt.AlignRight }
                }
            }
        }
        GridLayout {
            visible: page.active
            Layout.fillWidth: true
            columns: width > 740 ? 4 : 3
            rowSpacing: 8
            columnSpacing: 8
            Repeater {
                model: page.active ? [
                    [qsTr("Здоровье"), page.match.hp], [qsTr("Мана"), page.match.mp],
                    ["K / D / A", page.match.kda], [qsTr("Золото"), page.match.gold],
                    [qsTr("Состояние"), page.match.net], ["GPM / XPM", page.match.gpm + " / " + page.match.xpm],
                    [qsTr("Стоимость выкупа"), page.match.buyback], [qsTr("КД выкупа"), page.match.buybackCd]
                ] : []
                Panel {
                    id: metric
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 6
                        Label { text: metric.modelData[0]; color: "#a4b4c6"; Layout.fillWidth: true; elide: Text.ElideRight }
                        Label { text: metric.modelData[1]; font.pixelSize: 18; Layout.fillWidth: true; elide: Text.ElideRight }
                    }
                }
            }
        }
        RowLayout {
            visible: page.active
            Layout.fillWidth: true
            spacing: 12
            Repeater {
                model: page.active ? [
                    { title: qsTr("Способности"), rows: page.match.abilities },
                    { title: qsTr("Предметы"), rows: page.match.items }
                ] : []
                Panel {
                    id: group
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.alignment: Qt.AlignTop
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 10
                        Label { text: group.modelData.title; font.pixelSize: 19; font.weight: Font.DemiBold }
                        Label { visible: !group.modelData.rows.length; text: qsTr("Данных пока нет"); color: "#a4b4c6" }
                        Repeater {
                            model: group.modelData.rows
                            RowLayout {
                                id: abilityOrItem
                                required property var modelData
                                Layout.fillWidth: true
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Label { text: abilityOrItem.modelData.name; Layout.fillWidth: true; wrapMode: Text.Wrap }
                                    Label { text: abilityOrItem.modelData.details; color: "#a4b4c6"; font.pixelSize: 12 }
                                }
                                Label { text: abilityOrItem.modelData.cooldown; color: "#aee7d4" }
                            }
                        }
                    }
                }
            }
        }
    }
}
