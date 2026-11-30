pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AncientPulse

ScrollView {
    id: page
    required property var session
    signal openDevice()
    signal openSetup()
    readonly property var match: session.match
    readonly property bool active: match.hero !== undefined
    contentWidth: availableWidth
    clip: true

    component Stat: ColumnLayout {
        id: stat
        required property string title
        required property string number
        property string detail: ""
        property color tint: Theme.text
        spacing: 5
        HudText { text: stat.title; color: Theme.muted; pixelSize: 12; Layout.fillWidth: true; overflow: PixelText.Elide }
        HudText { text: stat.number; color: stat.tint; pixelSize: 19; Layout.fillWidth: true }
        HudText {
            visible: text.length > 0
            text: stat.detail
            color: Theme.muted
            pixelSize: 10
            Layout.fillWidth: true
            overflow: PixelText.Elide
        }
    }

    component LoadoutGroup: ColumnLayout {
        id: group
        required property string title
        required property var rows
        spacing: 9
        HudText { text: group.title; pixelSize: 16 }
        HudText { visible: !group.rows.count; text: qsTr("No data yet"); color: Theme.muted }
        GridLayout {
            Layout.fillWidth: true
            columns: width >= 390 ? 2 : 1
            rowSpacing: 5
            columnSpacing: 7
            Repeater {
                model: group.rows
                LoadoutSlot {
                    required property var entry
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    slot: entry
                }
            }
        }
    }

    ColumnLayout {
        width: page.availableWidth
        spacing: 15

        Panel {
            Layout.fillWidth: true
            visible: !page.active
            padding: 28
            ColumnLayout {
                anchors.fill: parent
                spacing: 13
                RowLayout {
                    Layout.fillWidth: true
                    Rectangle { implicitWidth: 8; implicitHeight: 8; color: Theme.gold }
                    HudText {
                        text: page.session.status.gsiAge < 0 ? qsTr("Waiting for Dota 2")
                            : page.session.status.gsiAge >= 8 ? qsTr("Dota 2 feed interrupted") : qsTr("Ready for a match")
                        pixelSize: 26
                        Layout.fillWidth: true
                        overflow: PixelText.Wrap
                    }
                }
                HudText {
                    Layout.fillWidth: true
                    overflow: PixelText.Wrap
                    color: Theme.muted
                    pixelSize: 13
                    text: !page.session.status.listening ? qsTr("Free local port 8080, then check again in Dota 2 setup.")
                        : page.session.status.gsiAge < 0 ? page.session.status.config
                        : page.session.status.gsiAge >= 8 ? qsTr("The dashboard will resume when Dota 2 sends fresh data.")
                        : qsTr("Start a match or open a hero demo.")
                }
                PixelButton {
                    id: diagnostics
                    text: page.session.status.gsiAge < 0 ? qsTr("Set up Dota 2") : qsTr("Open connection diagnostics")
                    contentItem: HudText {
                        text: diagnostics.text
                        pixelSize: 13
                        horizontalAlignment: Qt.AlignHCenter
                        Accessible.ignored: true
                    }
                    onClicked: {
                        if (page.session.status.gsiAge < 0) page.openSetup()
                        else page.openDevice()
                    }
                }
            }
        }

        Panel {
            id: heroPanel
            Layout.fillWidth: true
            visible: page.active
            padding: 0
            implicitHeight: 169
            background: PixelFrame {
                fill: Theme.surface
            }
            Item {
                anchors.fill: parent
                clip: true
                Image {
                    width: heroPanel.width < 730 ? 210 : 380
                    height: parent.height
                    source: page.match.heroKey ? "image://atlas/portrait/" + encodeURIComponent(page.match.heroKey) : ""
                    fillMode: Image.PreserveAspectCrop
                    opacity: 0.84
                }
                Rectangle {
                    width: heroPanel.width < 730 ? 218 : 410
                    height: parent.height
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0; color: "#20131d2c" }
                        GradientStop { position: 0.34; color: "#4c131d2c" }
                        GradientStop { position: 1; color: Theme.surface }
                    }
                }
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 20
                    spacing: 14
                    Item { Layout.preferredWidth: heroPanel.width < 730 ? 105 : 218 }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        HudText {
                            text: page.match.hero ?? ""
                            Layout.fillWidth: true
                            pixelSize: heroPanel.width < 730 ? 30 : 42
                        }
                        HudText {
                            text: page.active ? qsTr("Level %1 · %2").arg(page.match.level).arg(page.match.phase) : ""
                            color: Theme.blue
                            pixelSize: 14
                            Layout.fillWidth: true
                            overflow: PixelText.Elide
                        }
                        HudText {
                            visible: page.match.dead === true
                            text: qsTr("Respawn in %1").arg(page.match.respawn ?? "")
                            color: Theme.red
                            pixelSize: 14
                        }
                    }
                    ColumnLayout {
                        Layout.alignment: Qt.AlignVCenter | Qt.AlignRight
                        spacing: 6
                        HudText {
                            Layout.alignment: Qt.AlignRight
                            text: page.match.time ?? ""
                            color: page.match.paused ? Theme.gold : Theme.text
                            pixelSize: 40
                        }
                        HudText {
                            Layout.alignment: Qt.AlignRight
                            text: page.match.score ?? ""
                            color: Theme.muted
                            pixelSize: 16
                            Accessible.name: qsTr("Radiant and Dire score") + " " + text
                        }
                    }
                }
            }
        }

        Panel {
            visible: page.active
            Layout.fillWidth: true
            padding: 16
            GridLayout {
                anchors.fill: parent
                columns: width >= 850 ? 8 : 4
                columnSpacing: 15
                rowSpacing: 15
                VitalBar {
                    Layout.fillWidth: true
                    title: qsTr("Health")
                    value: page.match.hp ?? ""
                    ratio: page.match.hpRatio ?? 0
                    tint: ratio <= 0.25 ? Theme.red : Theme.green
                }
                VitalBar {
                    Layout.fillWidth: true
                    title: qsTr("Mana")
                    value: page.match.mp ?? ""
                    ratio: page.match.mpRatio ?? 0
                    tint: Theme.blue
                }
                Repeater {
                    model: [
                        ["K / D / A", "kda", Theme.text],
                        [qsTr("LH / DN"), "hits", Theme.blue],
                        [qsTr("Gold"), "gold", Theme.gold],
                        [qsTr("Net worth"), "net", Theme.text],
                        ["GPM", "gpm", Theme.text],
                        ["XPM", "xpm", Theme.text]
                    ]
                    Stat {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        title: modelData[1] === "net" && page.match.netEstimated ? qsTr("Net est.") : modelData[0]
                        number: page.match[modelData[1]] ?? ""
                        detail: modelData[1] === "net" ? (page.match.netCoverage ?? "") : ""
                        tint: modelData[2]
                    }
                }
            }
        }

        GridLayout {
            visible: page.active
            Layout.fillWidth: true
            columns: width >= 890 ? 2 : 1
            rowSpacing: 12
            columnSpacing: 12
            Panel {
                Layout.fillWidth: true
                Layout.preferredWidth: 2
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 11
                    HudText { text: qsTr("Key cooldowns"); pixelSize: 19 }
                    HudText {
                        visible: !(page.match.cooldowns?.length ?? 0)
                        text: qsTr("Ultimate, Blink, BKB and Town Portal appear when available.")
                        color: Theme.muted
                        pixelSize: 13
                        Layout.fillWidth: true
                        overflow: PixelText.Wrap
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: width >= 500 ? 4 : 2
                        columnSpacing: 8
                        rowSpacing: 8
                        Repeater {
                            model: page.match.cooldowns ?? []
                            PixelFrame {
                                id: timing
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                implicitHeight: 64
                                fill: Theme.tile
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.margins: 7
                                    spacing: 7
                                    Image {
                                        Layout.preferredWidth: 30
                                        Layout.preferredHeight: 30
                                        source: "image://atlas/" + encodeURIComponent(timing.modelData.key)
                                        fillMode: Image.PreserveAspectFit
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 4
                                        HudText {
                                            text: timing.modelData.title
                                            Layout.fillWidth: true
                                            overflow: PixelText.Wrap
                                            pixelSize: 13
                                        }
                                        HudText {
                                            text: timing.modelData.state
                                            color: timing.modelData.running ? Theme.gold
                                                : timing.modelData.ready ? Theme.green : Theme.muted
                                            pixelSize: 13
                                            Layout.fillWidth: true
                                            overflow: PixelText.Elide
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            Panel {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 7
                    RowLayout {
                        Layout.fillWidth: true
                        HudText { text: qsTr("Buyback"); pixelSize: 19; Layout.fillWidth: true }
                        HudText { text: page.match.buyback ?? ""; color: Theme.gold; pixelSize: 22 }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        HudText {
                            text: page.match.buybackBalance || qsTr("Buyback cost unavailable")
                            color: Theme.muted
                            pixelSize: 13
                            Layout.fillWidth: true
                            overflow: PixelText.Wrap
                        }
                        HudText {
                            visible: page.match.buybackCd !== undefined && page.match.buybackCd !== "—"
                            text: page.match.buybackCd === "0:00" ? qsTr("No cooldown") : qsTr("CD %1").arg(page.match.buybackCd ?? "")
                            color: Theme.blue
                            pixelSize: 12
                        }
                    }
                }
            }
        }

        GridLayout {
            visible: page.active
            Layout.fillWidth: true
            columns: width >= 860 ? 2 : 1
            rowSpacing: 13
            columnSpacing: 13
            Panel {
                Layout.fillWidth: true
                Layout.preferredWidth: 1.7
                Layout.alignment: Qt.AlignTop
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 14
                    LoadoutGroup { title: qsTr("Abilities"); rows: page.session.abilities; Layout.fillWidth: true }
                    Rectangle { implicitHeight: 1; color: Theme.border; Layout.fillWidth: true }
                    LoadoutGroup { title: qsTr("Items"); rows: page.session.items; Layout.fillWidth: true }
                }
            }
            Panel {
                Layout.fillWidth: true
                Layout.preferredWidth: 1.2
                Layout.alignment: Qt.AlignTop
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 12
                    HudText { text: qsTr("Live events"); pixelSize: 19 }
                    EventFeed {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(290, 86 + 50 * filtered.length)
                        events: page.session.liveEvents
                    }
                    Rectangle { implicitHeight: 1; color: Theme.border; Layout.fillWidth: true }
                    RowLayout {
                        Layout.fillWidth: true
                        HudText { text: qsTr("Farm trend"); pixelSize: 17; Layout.fillWidth: true }
                        HudText { text: qsTr("Last 5 minutes"); color: Theme.muted; pixelSize: 11 }
                    }
                    HudText { visible: !page.session.trend.length; text: qsTr("Waiting for the game clock"); color: Theme.muted }
                    EconomyChart { Layout.fillWidth: true; visible: points.length > 0; points: page.session.trend }
                    RowLayout {
                        visible: page.session.trend.length > 0
                        spacing: 10
                        Rectangle { implicitWidth: 6; implicitHeight: 6; color: Theme.blue }
                        HudText { text: qsTr("Last hits"); color: Theme.blue; pixelSize: 11 }
                        Rectangle { implicitWidth: 8; implicitHeight: 2; color: Theme.gold }
                        HudText { text: "GPM"; color: Theme.gold; pixelSize: 11 }
                    }
                }
            }
        }
    }
}
