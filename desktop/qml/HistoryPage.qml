pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import AncientPulse

ColumnLayout {
    id: page
    required property var session
    readonly property bool narrow: width < 900
    property bool showDetail: false
    property string selected: ""
    property int section: 0
    property double revision: -1
    property bool ready: false
    property var query: ({rows: [], count: 0, wins: 0, losses: 0, decided: 0, index: 0, pages: 1})
    property var detail: ({points: [], events: []})
    property var comparison: []
    readonly property var match: query.rows.find(row => row.id === selected)
    readonly property var milestones: {
        const items = new Set()
        return detail.events.filter(event => {
            if (event.kind === "item") {
                if (!event.keyItem || items.has(event.keyItem))
                    return false
                items.add(event.keyItem)
                return true
            }
            return ["deaths", "finish", "roshan_killed", "aegis_picked_up",
                    "aegis_denied", "tormentor_killed"].includes(event.kind)
        })
    }
    spacing: 12

    function refresh(index, resetList) {
        const next = session.historyPage(search.text, outcomes.currentValue ?? "", period.currentValue ?? 0, index)
        const changedPage = resetList || next.index !== query.index
        if (JSON.stringify(next) !== JSON.stringify(query))
            query = next
        if (!match)
            selectMatch(query.rows.length ? query.rows[0].id : "")
        else
            refreshDetails()
        if (changedPage)
            matches.positionViewAtBeginning()
        revision = session.historyRevision()
    }

    function refreshDetails() {
        const next = selected ? session.historyDetails(selected) : {points: [], events: []}
        if (JSON.stringify(next) !== JSON.stringify(detail))
            detail = next
        if (section === 2)
            comparison = selected ? session.historyComparison(selected) : []
    }

    function selectMatch(id) {
        if (selected === id)
            return
        selected = id
        copyReset.stop()
        section = 0
        overview.contentY = 0
        timeline.filter = 0
        refreshDetails()
        if (!selected)
            showDetail = false
    }

    function updateFilters() {
        if (visible && ready)
            debounce.restart()
    }

    onVisibleChanged: if (visible && ready) refresh(query.index, false)
    Component.onCompleted: {
        ready = true
        if (visible) refresh(0, true)
    }
    Timer { id: debounce; interval: 170; onTriggered: page.refresh(0, true) }
    Timer {
        interval: 2500
        repeat: true
        running: page.visible
        onTriggered: {
            if (page.revision !== page.session.historyRevision())
                page.refresh(page.query.index, false)
        }
    }
    Shortcut {
        sequence: "Escape"
        enabled: page.visible && page.narrow && page.showDetail
        onActivated: back.clicked()
    }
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
        visible: !page.narrow || !page.showDetail
        Layout.fillWidth: true
        padding: 13
        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                HudText { text: qsTr("MATCH HISTORY"); pixelSize: 21; Layout.fillWidth: true }
                PixelComboBox {
                    id: period
                    Layout.preferredWidth: 138
                    Accessible.name: qsTr("Date range")
                    textRole: "label"
                    valueRole: "days"
                    model: [{ label: qsTr("All time"), days: 0 }, { label: qsTr("Last 7 days"), days: 7 },
                        { label: qsTr("Last 30 days"), days: 30 }]
                    onActivated: page.updateFilters()
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: [
                        { name: qsTr("Matches"), value: page.query.count, tint: Theme.text },
                        { name: qsTr("Wins"), value: page.query.wins, tint: Theme.green },
                        { name: qsTr("Losses"), value: page.query.losses, tint: Theme.red },
                        { name: qsTr("Win rate"), value: page.query.winRate ?? "—", tint: Theme.blue,
                            sample: qsTr("%1 decided").arg(page.query.decided) },
                        { name: qsTr("Avg. GPM"), value: page.query.gpm ?? "—", tint: Theme.gold }
                    ]
                    delegate: Panel {
                        id: summaryCard
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.fillHeight: true
                        padding: 7
                        background: PixelFrame { fill: Theme.background }
                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 3
                            HudText { text: summaryCard.modelData.value; pixelSize: 19; color: summaryCard.modelData.tint }
                            HudText {
                                Layout.fillWidth: true
                                text: summaryCard.modelData.name
                                pixelSize: 11
                                color: Theme.muted
                                overflow: PixelText.Elide
                            }
                            HudText {
                                visible: !!summaryCard.modelData.sample
                                Layout.fillWidth: true
                                text: summaryCard.modelData.sample ?? ""
                                pixelSize: 11
                                color: Theme.muted
                                overflow: PixelText.Elide
                            }
                            Item { Layout.fillHeight: true }
                        }
                    }
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 12
        Panel {
            visible: !page.narrow || !page.showDetail
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredWidth: 330
            Layout.maximumWidth: page.narrow ? Infinity : 390
            padding: 12
            ColumnLayout {
                anchors.fill: parent
                spacing: 10
                RowLayout {
                    Layout.fillWidth: true
                    PixelField {
                        id: search
                        Layout.fillWidth: true
                        placeholderText: qsTr("Hero or match ID")
                        Accessible.name: qsTr("Search matches")
                        selectByMouse: true
                        onTextChanged: page.updateFilters()
                    }
                    PixelComboBox {
                        id: outcomes
                        Layout.preferredWidth: 124
                        Accessible.name: qsTr("Match result")
                        textRole: "label"
                        valueRole: "key"
                        model: [{ label: qsTr("Any result"), key: "" }, { label: qsTr("Wins"), key: "win" },
                            { label: qsTr("Losses"), key: "loss" }, { label: qsTr("Unknown"), key: "unknown" }]
                        onActivated: page.updateFilters()
                    }
                }
                HudText {
                    visible: !matches.count
                    Layout.fillWidth: true
                    text: !page.session.status.database ? qsTr("Match history database is unavailable")
                        : search.text || outcomes.currentIndex || period.currentIndex ? qsTr("No matches found")
                        : qsTr("Your recorded matches will appear here")
                    color: Theme.muted
                    overflow: PixelText.Wrap
                }
                ListView {
                    id: matches
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 5
                    model: page.query.rows
                    ScrollBar.vertical: ScrollBar {}
                    delegate: ItemDelegate {
                        id: row
                        required property var modelData
                        width: ListView.view.width - 8
                        highlighted: page.selected === modelData.id
                        padding: 9
                        onClicked: {
                            page.selectMatch(modelData.id)
                            page.showDetail = true
                            if (page.narrow) back.forceActiveFocus()
                        }
                        Accessible.name: (modelData.hero || modelData.id) + " " + modelData.result
                        background: PixelFrame {
                            fill: row.highlighted ? Theme.tile : row.hovered ? Theme.background : Theme.surface
                            stroke: row.visualFocus || row.highlighted ? Theme.blue : Theme.border
                        }
                        contentItem: RowLayout {
                            spacing: 9
                            Image {
                                Layout.preferredWidth: 45
                                Layout.preferredHeight: 42
                                source: row.modelData.heroKey ? "image://atlas/" + encodeURIComponent(row.modelData.heroKey) : ""
                                fillMode: Image.PreserveAspectFit
                                smooth: false
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                HudText {
                                    Layout.fillWidth: true
                                    overflow: PixelText.Elide
                                    text: row.modelData.hero || qsTr("Match %1").arg(row.modelData.id)
                                }
                                HudText {
                                    Layout.fillWidth: true
                                    overflow: PixelText.Elide
                                    text: row.modelData.kda + "  ·  " + row.modelData.duration
                                    pixelSize: 12
                                }
                                HudText {
                                    Layout.fillWidth: true
                                    overflow: PixelText.Elide
                                    text: row.modelData.date
                                    color: Theme.muted
                                    pixelSize: 11
                                }
                            }
                            Outcome { match: row.modelData }
                        }
                    }
                }
                RowLayout {
                    visible: page.query.pages > 1
                    Layout.fillWidth: true
                    PixelButton {
                        text: qsTr("Previous")
                        enabled: page.query.index > 0
                        onClicked: page.refresh(page.query.index - 1, true)
                    }
                    HudText {
                        Layout.fillWidth: true
                        horizontalAlignment: Qt.AlignHCenter
                        text: qsTr("%1 / %2").arg(page.query.index + 1).arg(page.query.pages)
                        Accessible.name: qsTr("Page %1 of %2, %3 matches").arg(page.query.index + 1)
                            .arg(page.query.pages).arg(page.query.filteredCount)
                        color: Theme.muted
                    }
                    PixelButton {
                        text: qsTr("Next")
                        enabled: page.query.index + 1 < page.query.pages
                        onClicked: page.refresh(page.query.index + 1, true)
                    }
                }
            }
        }

        Panel {
            visible: !page.narrow || page.showDetail
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredWidth: 560
            padding: 14
            ColumnLayout {
                anchors.fill: parent
                spacing: 12
                RowLayout {
                    Layout.fillWidth: true
                    PixelButton {
                        id: back
                        visible: page.narrow && page.showDetail
                        text: qsTr("Back")
                        onClicked: {
                            page.showDetail = false
                            matches.forceActiveFocus()
                        }
                    }
                    Image {
                        visible: !!page.match?.heroKey
                        Layout.preferredWidth: 56
                        Layout.preferredHeight: 42
                        source: visible ? "image://atlas/" + encodeURIComponent(page.match.heroKey) : ""
                        fillMode: Image.PreserveAspectFit
                        smooth: false
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        HudText {
                            Layout.fillWidth: true
                            text: page.match?.hero || (page.match ? qsTr("Match %1").arg(page.match.id) : qsTr("Select a match"))
                            overflow: PixelText.Elide
                            pixelSize: 22
                        }
                        HudText {
                            Layout.fillWidth: true
                            visible: !!page.match
                            text: page.match ? page.match.date + "  ·  " + page.match.duration : ""
                            color: Theme.muted
                            overflow: PixelText.Elide
                            pixelSize: 12
                        }
                    }
                    Outcome { match: page.match; visible: !!match }
                }
                RowLayout {
                    visible: !!page.match
                    Layout.fillWidth: true
                    PixelButton {
                        text: copyReset.running ? qsTr("Copied") : qsTr("Copy ID · %1").arg(page.selected)
                        onClicked: {
                            page.session.copyMatchId(page.selected)
                            copyReset.restart()
                        }
                    }
                    Timer { id: copyReset; interval: 1500 }
                    PixelButton {
                        visible: !!page.match?.hero
                        text: qsTr("Filter by hero")
                        enabled: search.text !== (page.match?.hero ?? "")
                        onClicked: {
                            page.showDetail = false
                            search.text = page.match.hero
                            search.forceActiveFocus()
                        }
                    }
                    Item { Layout.fillWidth: true }
                    PixelButton {
                        text: qsTr("Export CSV")
                        onClicked: {
                            exportDialog.matchId = page.selected
                            exportDialog.open()
                        }
                    }
                }
                RowLayout {
                    visible: !!page.match
                    Layout.fillWidth: true
                    Repeater {
                        model: [qsTr("Overview"), qsTr("Timeline"), qsTr("Compare")]
                        delegate: PixelButton {
                            required property int index
                            required property string modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            active: page.section === index
                            text: modelData
                            onClicked: {
                                page.section = index
                                if (index === 2) page.comparison = page.session.historyComparison(page.selected)
                            }
                        }
                    }
                }

                StackLayout {
                    visible: !!page.match
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: page.section
                    Flickable {
                        id: overview
                        clip: true
                        contentWidth: width
                        contentHeight: overviewContent.implicitHeight
                        ScrollBar.vertical: ScrollBar {}
                        ColumnLayout {
                            id: overviewContent
                            width: Math.max(0, overview.width - 9)
                            spacing: 12
                            RowLayout {
                                Layout.fillWidth: true
                                Repeater {
                                    model: [
                                        { label: "K / D / A", value: page.match?.kda ?? "—" },
                                        { label: "GPM", value: page.match?.gpm ?? "—" },
                                        { label: page.match?.netEstimated ? qsTr("Net worth · est.") : qsTr("Net worth"),
                                            value: page.match?.net ?? "—" }
                                    ]
                                    delegate: Panel {
                                        id: metric
                                        required property var modelData
                                        Layout.fillWidth: true
                                        Layout.preferredWidth: 1
                                        padding: 8
                                        background: PixelFrame { fill: Theme.background }
                                        ColumnLayout {
                                            anchors.fill: parent
                                            HudText { text: metric.modelData.value; pixelSize: 20; color: Theme.gold }
                                            HudText { text: metric.modelData.label; pixelSize: 12; color: Theme.muted }
                                        }
                                    }
                                }
                            }
                            HudText { text: qsTr("Farm over time"); pixelSize: 17 }
                            HistoryChart {
                                visible: page.detail.points.length > 0
                                Layout.fillWidth: true
                                points: page.detail.points
                                markers: page.milestones.filter(event => event.kind !== "finish")
                                duration: Math.max(0, page.match?.seconds ?? 0)
                            }
                            HudText {
                                visible: !page.detail.points.length
                                Layout.fillWidth: true
                                text: qsTr("No minute samples were recorded for this match.")
                                color: Theme.muted
                                overflow: PixelText.Wrap
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                HudText { text: qsTr("Key moments"); pixelSize: 17; Layout.fillWidth: true }
                                PixelButton {
                                    text: qsTr("Full timeline")
                                    enabled: page.detail.events.length > 0
                                    onClicked: page.section = 1
                                }
                            }
                            HudText {
                                visible: !page.milestones.length
                                text: qsTr("No key moments were recorded.")
                                color: Theme.muted
                            }
                            Repeater {
                                model: page.milestones.slice(-6)
                                delegate: Moment { Layout.fillWidth: true }
                            }
                        }
                    }
                    EventFeed {
                        id: timeline
                        events: page.detail.events
                        showObjectives: true
                        emptyText: qsTr("No events were captured for this match")
                    }
                    ColumnLayout {
                        spacing: 9
                        HudText {
                            Layout.fillWidth: true
                            text: qsTr("Compared with your other matches on %1").arg(page.match?.hero || qsTr("this hero"))
                            color: Theme.muted
                            overflow: PixelText.Wrap
                        }
                        HudText {
                            Layout.fillWidth: true
                            visible: !page.comparison.length
                            text: qsTr("More matches with comparable recordings are needed.")
                            color: Theme.muted
                            overflow: PixelText.Wrap
                        }
                        RowLayout {
                            visible: page.comparison.length > 0
                            Layout.fillWidth: true
                            HudText { Layout.fillWidth: true; text: qsTr("Metric"); color: Theme.muted }
                            HudText { Layout.preferredWidth: 85; text: qsTr("This match"); color: Theme.muted; pixelSize: 12 }
                            HudText { Layout.preferredWidth: 78; text: qsTr("Median"); color: Theme.muted; pixelSize: 12 }
                            HudText { Layout.preferredWidth: 55; text: qsTr("Sample"); color: Theme.muted; pixelSize: 12 }
                        }
                        ListView {
                            id: compareList
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            model: page.comparison
                            clip: true
                            spacing: 4
                            ScrollBar.vertical: ScrollBar {}
                            delegate: Panel {
                                id: benchmark
                                required property var modelData
                                width: ListView.view.width - 8
                                padding: 8
                                background: PixelFrame { fill: Theme.background }
                                RowLayout {
                                    anchors.fill: parent
                                    HudText {
                                        Layout.fillWidth: true
                                        text: benchmark.modelData.label
                                        overflow: PixelText.Elide
                                    }
                                    HudText { Layout.preferredWidth: 77; text: benchmark.modelData.current; color: Theme.blue }
                                    HudText { Layout.preferredWidth: 70; text: benchmark.modelData.median; color: Theme.gold }
                                    HudText { Layout.preferredWidth: 50; text: benchmark.modelData.count; color: Theme.muted }
                                }
                            }
                        }
                    }
                }
                Item { visible: !page.match; Layout.fillHeight: true }
            }
        }
    }

    component Outcome: Label {
        id: badge
        required property var match
        readonly property color tint: match?.resultKey === "win" ? Theme.green
            : match?.resultKey === "loss" ? Theme.red : Theme.muted
        text: match?.resultKey === "win" || match?.resultKey === "loss" ? match.result : qsTr("Unknown")
        color: tint
        Accessible.name: match?.result ?? ""
        font.pixelSize: 12
        padding: 5
        background: PixelFrame { fill: Theme.background; stroke: badge.tint; step: 2 }
    }

    component Moment: Panel {
        id: moment
        required property var modelData
        padding: 8
        background: PixelFrame { fill: Theme.background }
        RowLayout {
            anchors.fill: parent
            HudText {
                Layout.preferredWidth: 55
                pixelSize: 13
                text: moment.modelData.time
                color: moment.modelData.kind === "deaths" ? Theme.red : Theme.gold
            }
            HudText {
                Layout.fillWidth: true
                text: moment.modelData.detail ? moment.modelData.label + " · " + moment.modelData.detail : moment.modelData.label
                overflow: PixelText.Elide
            }
        }
    }
}
