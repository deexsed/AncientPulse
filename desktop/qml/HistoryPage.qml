pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import GSIstat.Tracker

ColumnLayout {
    id: page
    required property var session
    property string selected: ""
    property var events: []
    readonly property var filtered: session.matches.filter(row => {
        const term = search.text.trim().toLowerCase()
        const outcome = resultFilter.currentIndex
        return (!term || row.hero.toLowerCase().includes(term) || row.id.includes(term)) &&
               (outcome === 0 || row.resultKey === (outcome === 1 ? "win" : "loss"))
    })
    readonly property var selectedMatch: filtered.find(row => row.id === selected)
    readonly property int wins: session.matches.filter(row => row.resultKey === "win").length
    readonly property int losses: session.matches.filter(row => row.resultKey === "loss").length
    spacing: 14

    function refresh() {
        session.refreshHistory()
        updateEvents()
    }
    function updateEvents() {
        const next = selected ? session.timeline(selected) : []
        if (JSON.stringify(events) !== JSON.stringify(next))
            events = next
    }
    onVisibleChanged: if (visible) refresh()
    onFilteredChanged: {
        if (!filtered.some(row => row.id === selected))
            selected = filtered.length ? filtered[0].id : ""
    }
    onSelectedChanged: updateEvents()
    Timer { interval: 2500; repeat: true; running: page.visible; onTriggered: page.refresh() }
    FileDialog {
        id: exportDialog
        property string matchId
        title: qsTr("Export match")
        options: FileDialog.DontUseNativeDialog
        fileMode: FileDialog.SaveFile
        defaultSuffix: "csv"
        nameFilters: [qsTr("CSV file (*.csv)")]
        onAccepted: page.session.exportMatch(matchId, selectedFile)
    }

    Panel {
        Layout.fillWidth: true
        padding: 15
        RowLayout {
            anchors.fill: parent
            spacing: 17
            HudText { text: qsTr("Match history"); Layout.fillWidth: true; pixelSize: 23 }
            HudText { text: qsTr("%1 saved").arg(page.session.matches.length); color: Theme.muted }
            HudText { text: qsTr("%1 wins").arg(page.wins); color: Theme.green }
            HudText { text: qsTr("%1 losses").arg(page.losses); color: Theme.red }
        }
    }

    RowLayout {
        Layout.fillHeight: true
        Layout.fillWidth: true
        spacing: 14
        Panel {
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.preferredWidth: 2
            ColumnLayout {
                anchors.fill: parent
                spacing: 10
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        id: search
                        Layout.fillWidth: true
                        placeholderText: qsTr("Hero or match ID")
                        Accessible.name: qsTr("Search matches")
                        selectByMouse: true
                    }
                    ComboBox {
                        id: resultFilter
                        Layout.preferredWidth: 77
                        Accessible.name: qsTr("Match result")
                        model: [qsTr("All"), qsTr("Wins"), qsTr("Losses")]
                    }
                }
                HudText {
                    visible: !page.filtered.length
                    text: !page.session.status.database ? qsTr("Match history database is unavailable")
                        : page.session.matches.length ? qsTr("No matches found") : qsTr("Your recorded matches will appear here")
                    color: Theme.muted
                    Layout.fillWidth: true
                    overflow: PixelText.Wrap
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 5
                    model: page.filtered
                    ScrollBar.vertical: ScrollBar {}
                    delegate: ItemDelegate {
                        id: row
                        required property var modelData
                        width: ListView.view.width - 8
                        highlighted: page.selected === modelData.id
                        onClicked: page.selected = modelData.id
                        Accessible.name: modelData.hero + " " + modelData.result
                        padding: 9
                        background: Rectangle {
                            radius: 8
                            color: row.highlighted ? Theme.tile : row.hovered ? Theme.background : "transparent"
                            border.color: row.visualFocus ? Theme.blue : "transparent"
                        }
                        contentItem: RowLayout {
                            spacing: 9
                            Image {
                                Layout.preferredWidth: 47
                                Layout.preferredHeight: 40
                                source: row.modelData.heroKey ? "image://atlas/" + encodeURIComponent(row.modelData.heroKey) : ""
                                fillMode: Image.PreserveAspectFit
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 3
                                HudText {
                                    Layout.fillWidth: true
                                    overflow: PixelText.Elide
                                    text: row.modelData.hero || qsTr("Match %1").arg(row.modelData.id)
                                }
                                HudText {
                                    Layout.fillWidth: true
                                    overflow: PixelText.Elide
                                    text: row.modelData.result + " · " + row.modelData.duration + " · " + row.modelData.kda
                                    color: row.modelData.resultKey === "win" ? Theme.green
                                        : row.modelData.resultKey === "loss" ? Theme.red : Theme.muted
                                    pixelSize: 12
                                }
                                HudText {
                                    Layout.fillWidth: true
                                    overflow: PixelText.Elide
                                    text: row.modelData.updated
                                    color: Theme.muted
                                    pixelSize: 11
                                }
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
                spacing: 13
                RowLayout {
                    Layout.fillWidth: true
                    HudText {
                        text: page.selectedMatch?.hero || qsTr("Match events")
                        Layout.fillWidth: true
                        overflow: PixelText.Elide
                        pixelSize: 20
                    }
                    Button {
                        text: qsTr("Export CSV")
                        enabled: !!page.selected
                        onClicked: {
                            exportDialog.matchId = page.selected
                            exportDialog.open()
                        }
                    }
                }
                HudText {
                    visible: !!page.selectedMatch
                    Layout.fillWidth: true
                    overflow: PixelText.Elide
                     text: page.selectedMatch ? "GPM " + page.selectedMatch.gpm + "  ·  "
                         + (page.selectedMatch.netEstimated ? qsTr("%1 net worth (est.)") : qsTr("%1 net worth"))
                             .arg(page.selectedMatch.net) : ""
                    color: Theme.muted
                }
                EventFeed {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    events: page.events
                    emptyText: page.selected ? qsTr("No events were captured for this match") : qsTr("Select a match")
                }
            }
        }
    }
}
