// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (340, Thomas 17 Nov) Which podcasts New episodes shows ("Show in New
// episodes" of every podcast in one place, setting home.hiddenPodcasts).
// Opened from the line "n podcasts hidden ›" / "All podcasts shown ›" of
// New episodes. A value choice, so a page: every switch
// applies at once (as Hidden from statistics, 334). The list is read once;
// the switches follow a local copy. Shown
// again, a podcast keeps its new flags (review 340: 302 cleared them).
// (461, Thomas 21 Dec) A switch moves the podcast at once into the other part
// (Hidden first, each part by title, as the core sorts it when the page opens).
Page {
    // No player bar here (choice/settings-like page, PlayerBar.isHiddenPage)
    readonly property bool hidesPlayerBar: true
    id: page
    objectName: "newHiddenPage"

    // The count shown per podcast follows the view of New episodes
    property bool onlyNew: true
    // (340, review) Read once, with the view passed when pushed
    property var podcasts: []
    Component.onCompleted: {
        podcasts = core.newChoicePodcasts(onlyNew)
        fillRows()
    }
    // podcastId -> hidden, as switched here
    property var hidden: {
        var map = {}
        for (var i = 0; i < podcasts.length; i++) {
            map["" + podcasts[i].podcastId] = podcasts[i].hidden
        }
        return map
    }
    // (436) Two parts, hidden ones first, each by title ("order" from the core).
    // (465) A list model: a switch moves its one row, so the rows below move up by one
    // and the others stay where they are (a new list started at an estimated position)
    ListModel { id: rows }
    function fillRows() {
        rows.clear()
        for (var part = 0; part < 2; part++) {
            for (var i = 0; i < podcasts.length; i++) {
                var item = podcasts[i]
                if ((hidden["" + item.podcastId] === true) === (part === 0)) {
                    rows.append({ podcastId: item.podcastId, title: item.title || "", order: item.order,
                                  episodeCount: item.count || 0, newest: item.newest || 0 })
                }
            }
        }
        sortParts()
    }
    // The core sorts hidden ones first; by title inside each part
    function sortParts() {
        for (var i = 1; i < rows.count; i++) {
            var k = i
            while (k > 0 && _before(rows.get(i), rows.get(k - 1))) {
                k--
            }
            if (k !== i) {
                rows.move(i, k, 1)
            }
        }
    }
    function _before(a, b) {
        var ha = hidden["" + a.podcastId] === true
        var hb = hidden["" + b.podcastId] === true
        return ha !== hb ? ha : a.order < b.order
    }
    // After the switch of one podcast: its new place among the others
    function moveRow(podcastId) {
        var from = -1
        for (var i = 0; i < rows.count; i++) {
            if (rows.get(i).podcastId === podcastId) {
                from = i
                break
            }
        }
        if (from < 0) {
            return
        }
        var to = 0
        for (var k = 0; k < rows.count; k++) {
            if (k !== from && _before(rows.get(k), rows.get(from))) {
                to++
            }
        }
        if (to !== from) {
            rows.move(from, to, 1)
        }
    }
    function rowText(item) {
        var nowHidden = page.hidden["" + item.podcastId] === true
        var count = item.episodeCount || 0
        var parts = []
        if (page.onlyNew) {
            parts.push(count === 0 ? qsTr("no new ones")
                                   : nowHidden ? qsTr("%n new hidden", "", count) : qsTr("%n new", "", count))
        } else {
            parts.push(count === 0 ? qsTr("no unplayed ones")
                                   : nowHidden ? qsTr("%n unplayed hidden", "", count) : qsTr("%n unplayed", "", count))
        }
        if ((item.newest || 0) > 0) {
            parts.push(qsTr("latest episode %1").arg(TimeFormat.shortDate(item.newest)))
        }
        return parts.join(" · ")
    }
    // (437, Thomas 16 Dec) The switch is "hide": on = the podcast stays out of New episodes
    readonly property int hiddenNow: {
        var n = 0
        for (var k in hidden) {
            if (hidden[k]) {
                n++
            }
        }
        return n
    }

    // (459) One podcast at a time shows the episodes behind its count (folds out below its row)
    property int openPodcast: 0
    property var openEpisodes: []
    function toggleEpisodes(podcastId) {
        if (openPodcast === podcastId) {
            openPodcast = 0
            openEpisodes = []
        } else {
            openEpisodes = core.newChoiceEpisodes(podcastId, onlyNew)
            openPodcast = podcastId
        }
    }

    // (463, Thomas 21 Dec) "Hide all" / "None" replace the whole selection: the list before it
    // is kept while the page is open, "Undo" brings it back (null = nothing to undo)
    property var undoIds: null
    property bool undoShowHidden: false
    // (463, review) Leaving the page (an episode, its podcast settings) can change the list: no undo after that
    onStatusChanged: {
        if (status === PageStatus.Deactivating) {
            undoIds = null
        }
    }
    function undoAll() {
        if (undoIds === null) {
            return
        }
        var wanted = {}
        for (var i = 0; i < undoIds.length; i++) {
            wanted["" + undoIds[i]] = true
        }
        var copy = {}
        for (var k in hidden) {
            copy[k] = wanted[k] === true
        }
        hidden = copy
        openPodcast = 0
        openEpisodes = []
        fillRows()          // the chips are at the top of the list
        list.positionViewAtBeginning()
        core.restoreHiddenFromNew(undoIds)
        if (undoShowHidden && undoIds.length > 0) {
            core.showHiddenEpisodes = true      // "None" had ended it (nothing hidden any more)
        }
        undoIds = null
    }
    function setHidden(podcastId, value) {
        undoIds = null          // a single switch after it: the old list would undo that one too
        var copy = {}
        for (var k in hidden) {
            copy[k] = hidden[k]
        }
        copy["" + podcastId] = value
        hidden = copy
        if (openPodcast === podcastId) {
            openPodcast = 0
            openEpisodes = []
        }
        moveRow(podcastId)
        core.setHiddenFromNew(podcastId, value)
    }
    function setAll(value) {
        var before = core.hiddenFromNewIds()
        var showBefore = core.showHiddenEpisodes
        var changes = false         // on the page: does any switch change (the raw list may differ by gone podcasts only)
        var copy = {}
        for (var k in hidden) {
            if (hidden[k] !== value) {
                changes = true
            }
            copy[k] = value
        }
        hidden = copy
        openPodcast = 0
        openEpisodes = []
        fillRows()          // the chips are at the top of the list
        list.positionViewAtBeginning()
        core.setAllHiddenFromNew(value)
        // Only when it changed something (a second tap on the same chip keeps the first undo)
        if (changes) {
            undoIds = before
            undoShowHidden = showBefore
        }
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        anchors.bottomMargin: appWindow.playerBarHeight
        anchors.rightMargin: appWindow.playerPanelWidth
        clip: true

        header: Column {
            width: list.width
            PageHeader { title: qsTr("Hide from New episodes") }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("On: the podcast's episodes stay out of the page New episodes (both views). Playlist, downloads and the podcast page work as usual.")
            }
            Item { width: 1; height: Theme.paddingMedium }
            Flow {
                visible: page.podcasts.length > 1
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                Chip {
                    text: qsTr("Hide all")
                    on: page.hiddenNow === page.podcasts.length
                    onClicked: page.setAll(true)
                }
                Chip {
                    text: qsTr("None")
                    on: page.hiddenNow === 0
                    onClicked: page.setAll(false)
                }
                // (466) In the same line and always with its place: a line of its own made the
                // header higher and lower again, and the list below jumped
                Chip {
                    text: qsTr("Undo")
                    enabled: page.undoIds !== null
                    opacity: enabled ? 1.0 : 0.0
                    onClicked: page.undoAll()
                }
            }
            Item { width: 1; height: Theme.paddingMedium }
        }

        model: rows

        delegate: Column {
            width: list.width
            readonly property int rowPodcast: model.podcastId
            readonly property bool podcastHidden: page.hidden["" + rowPodcast] === true
            // A header above the first row of each part
            SectionHeader {
                visible: index === 0 || index === page.hiddenNow
                text: podcastHidden ? qsTr("Hidden (%1)").arg(page.hiddenNow)
                                    : qsTr("Shown (%1)").arg(page.podcasts.length - page.hiddenNow)
            }
            TextSwitch {
                width: parent.width
                text: model.title
                description: page.rowText(model)
                checked: podcastHidden
                automaticCheck: false
                onClicked: page.setHidden(rowPodcast, !checked)
            }
            // (459) The episodes behind the count, folded out under the podcast. Only for the
            // hidden ones (the shown ones are on New episodes anyway). A line at the left ties
            // the fold and its episodes to the podcast above.
            BackgroundItem {
                id: foldRow
                visible: podcastHidden && model.episodeCount > 0
                width: list.width
                height: visible ? Theme.itemSizeExtraSmall : 0
                onClicked: page.toggleEpisodes(rowPodcast)
                Rectangle {
                    x: Theme.horizontalPageMargin + Theme.paddingLarge
                    width: Math.max(2, Math.round(Theme.pixelRatio * 2))
                    height: parent.height
                    color: Theme.highlightColor
                    opacity: 0.5
                }
                Row {
                    x: Theme.horizontalPageMargin + Theme.paddingLarge + Theme.paddingLarge
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.paddingMedium
                    Label {
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: page.onlyNew ? qsTr("Show the %n new episodes", "", model.episodeCount)
                                           : qsTr("Show the %n unplayed episodes", "", model.episodeCount)
                    }
                    Label {
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: "›"
                        rotation: page.openPodcast === rowPodcast ? 90 : 0
                    }
                }
            }
            Repeater {
                model: page.openPodcast === rowPodcast ? page.openEpisodes : []
                BackgroundItem {
                    width: list.width
                    height: Math.max(Theme.itemSizeSmall, epCol.height + 2 * Theme.paddingSmall)
                    onClicked: pageStack.push(Qt.resolvedUrl("EpisodePage.qml"), { episodeId: modelData.episodeId })
                    Rectangle {
                        x: Theme.horizontalPageMargin + Theme.paddingLarge
                        width: Math.max(2, Math.round(Theme.pixelRatio * 2))
                        height: parent.height
                        color: Theme.highlightColor
                        opacity: 0.5
                    }
                    Column {
                        id: epCol
                        anchors {
                            left: parent.left
                            right: parent.right
                            leftMargin: Theme.horizontalPageMargin + 2 * Theme.paddingLarge
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        Label {
                            width: parent.width
                            text: modelData.title
                            maximumLineCount: 2
                            wrapMode: Text.Wrap
                            truncationMode: TruncationMode.Elide
                            font.pixelSize: Theme.fontSizeSmall
                            color: highlighted ? Theme.highlightColor : Theme.primaryColor
                        }
                        Label {
                            width: parent.width
                            text: TimeFormat.shortDate(modelData.published)
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                        }
                    }
                }
            }
        }

        ViewPlaceholder {
            enabled: page.podcasts.length === 0
            text: qsTr("No podcasts yet")
        }

        VerticalScrollDecorator {}
    }
}
