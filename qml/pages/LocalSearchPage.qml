// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// Search on the device (85; its own page since 99 - "Suchen" in the pulleys
// of New episodes and Playlist): the own podcasts (title, author), episode
// titles over all podcasts and bookmarks (name, note, episode), as sections
// in one list (sections in a list header would grow upwards on Qt 5.6, 24).
// (474) Also in all transcripts on the phone (setting "search.transcripts", off by default): last
// section, filled in when the worker is through; per episode the passages, a tap opens the
// transcript there.
// Show notes are not searched - since 236 optionally ("Also in descriptions",
// setting "search.descriptions", off by default): a section "In
// descriptions" with an excerpt per episode. The last row leads to "Add podcast" with the
// same term (Podcast Index) - adding new podcasts is that page's job.
Page {
    id: page
    objectName: "localSearchPage"

    property string searchText: ""
    // Own data found: {podcasts, episodes, bookmarks}
    property var localResults: ({})
    property string localTerm: ""
    // (236) Also in the descriptions (remembered)
    property bool inDescriptions: core.setting("search.descriptions", "0") === "1"

    // --- (474) In the transcripts ---

    property bool inTranscripts: core.setting("search.transcripts", "0") === "1"
    property int transcriptCount: core.transcriptCount()
    property int missingTranscripts: 0
    readonly property int passagesShown: 3
    property int transcriptSearch: 0        // the number of the running search, 0 = none
    property string transcriptTerm: ""      // what transcriptHits belong to
    property var transcriptHits: ({})       // {searched, more, episodes}
    property var openEpisodes: ({})         // all passages shown: {episodeId: true}
    property bool transcriptBusy: false     // it takes longer: said in the list
    property int transcriptsDone: 0
    property int transcriptsTotal: 0
    property var heldHits: null             // arrived while a menu was open

    function searchTranscripts() {
        if (inTranscripts && localTerm.length > 0) {
            transcriptSearch = core.searchTranscripts(localTerm)
        } else {
            core.stopTranscriptSearch()
            transcriptSearch = 0
            transcriptTerm = ""
            keepPlace(function() { transcriptHits = ({}); transcriptBusy = false })
        }
    }
    // The rows are built anew: the first one in view stays where it is (the heights differ, so
    // contentY alone is only about right)
    function keepPlace(change) {
        var y = list.contentY
        var row = list.indexAt(1, y + 1)
        var item = list.itemAt(1, y + 1)
        var inside = item ? y - item.y : 0
        change()
        if (row < 0 || row >= rows.length) {
            list.contentY = y
            return
        }
        list.positionViewAtIndex(row, ListView.Beginning)
        list.contentY += inside
    }
    function takeHits(result) {
        heldHits = null
        transcriptSearch = 0
        keepPlace(function() {
            transcriptBusy = false
            transcriptTerm = localTerm
            transcriptHits = result
        })
    }
    property bool transcriptsStale: false
    onOpenMenusChanged: {
        // (489, review) Not at once: the menu says "closed" before its delayed click
        if (openMenus === 0) {
            heldTimer.restart()
        }
    }
    // (488) The rows are built from JS arrays: not anew while a menu is open or a countdown of a
    // row has not run (the row would take it along and run it at once)
    property var countdownRows: []
    function holdFor(countdown) {
        countdownRows = countdownRows.concat([countdown])
    }
    function rowsHeld() {
        countdownRows = countdownRows.filter(appWindow.rowCountdownBusy)
        return openMenus > 0 || countdownRows.length > 0
    }
    function applyHeld() {
        if (rowsHeld()) {
            heldTimer.restart()
            return
        }
        if (heldHits !== null) {
            takeHits(heldHits)
        }
        if (transcriptsStale) {
            transcriptsTimer.restart()
        }
    }
    Timer {
        id: heldTimer
        interval: 300
        onTriggered: page.applyHeld()
    }
    onStatusChanged: if (status === PageStatus.Active && transcriptsStale) transcriptsTimer.restart()
    function showAll(episodeId) {
        var open = {}
        for (var id in openEpisodes) {
            open[id] = true
        }
        open[episodeId] = true
        keepPlace(function() { openEpisodes = open })
    }
    Connections {
        target: core
        onTranscriptSearchProgress: {
            if (number !== page.transcriptSearch) {
                return
            }
            page.transcriptsDone = done
            page.transcriptsTotal = total
            if (!page.transcriptBusy && !page.rowsHeld()) {
                page.keepPlace(function() { page.transcriptBusy = true })
            }
        }
        onTranscriptsFound: {
            if (number !== page.transcriptSearch) {
                return
            }
            if (page.rowsHeld()) {
                page.heldHits = result
                heldTimer.restart()
            } else {
                page.takeHits(result)
            }
        }
        // Not while a task loads one after the other: its end says it once more
        onTranscriptsChanged: if (core.transcriptTask().running !== true) transcriptsTimer.restart()
    }
    Timer {
        id: transcriptsTimer
        interval: 600
        running: true
        onTriggered: {
            var held = page.rowsHeld()
            if (held || page.status !== PageStatus.Active) {
                page.transcriptsStale = true    // the rows are built anew: later
                if (held) {
                    heldTimer.restart()
                }
                return
            }
            page.transcriptsStale = false
            page.transcriptCount = core.transcriptCount()
            if (!page.inTranscripts) {
                return
            }
            var missing = core.missingTranscriptCount()
            if (missing !== page.missingTranscripts) {
                page.keepPlace(function() { page.missingTranscripts = missing })
            }
            // What was found is there already: searched anew only when something was added or deleted
            if (page.transcriptTerm !== "" && page.transcriptTerm === page.localTerm
                    && page.transcriptHits.searched !== page.transcriptCount && page.transcriptHits.more !== true) {
                page.searchTranscripts()
            }
        }
    }
    Component.onDestruction: core.stopTranscriptSearch()

    function addTranscriptRows(list, hits, open, busy, missing) {
        var episodes = hits.episodes || []
        if (episodes.length > 0 || busy) {
            list.push({ kind: "section", data: qsTr("In transcripts") })
        }
        if (busy) {
            list.push({ kind: "busy", data: "" })
        }
        for (var i = 0; i < episodes.length; i++) {
            var ep = episodes[i]
            list.push({ kind: "episode", data: ep })
            var all = open[ep.episodeId] === true
            var n = all ? ep.passages.length : Math.min(passagesShown, ep.passages.length)
            for (var j = 0; j < n; j++) {
                list.push({ kind: "passage", data: { episodeId: ep.episodeId, row: ep.passages[j].row,
                                                     seconds: ep.passages[j].seconds, text: ep.passages[j].text } })
            }
            if (ep.count > n) {
                list.push({ kind: "passages", data: { episodeId: ep.episodeId, rest: ep.count - n, inside: all,
                                                      row: ep.passages[n - 1].row } })
            }
        }
        if (hits.more === true) {
            list.push({ kind: "note", data: qsTr("More episodes contain this. A longer search finds fewer.") })
        }
        if (missing > 0) {
            list.push({ kind: "missing", data: missing })
        }
    }

    // [{kind, data}] - "section" (data = title), "podcast", "episode",
    // "bookmark", "more" (the row to the Podcast Index search); (474) "passage", "passages" (the
    // rest of an episode), "busy", "note", "missing" (the way to loading transcripts)
    readonly property var rows: buildRows(localResults, localTerm, transcriptHits, openEpisodes,
                                             transcriptBusy, inTranscripts ? missingTranscripts : 0)

    function buildRows(local, term, hits, open, busy, missing) {
        var list = []
        var parts = [["podcast", local.podcasts, qsTr("My podcasts")],
                     ["episode", local.episodes, qsTr("Episodes")],
                     ["episode", local.described, qsTr("In descriptions")],
                     ["bookmark", local.bookmarks, qsTr("Bookmarks")]]
        for (var i = 0; i < parts.length; i++) {
            var items = parts[i][1] || []
            if (items.length > 0) {
                list.push({ kind: "section", data: parts[i][2] })
                for (var j = 0; j < items.length; j++) {
                    list.push({ kind: parts[i][0], data: items[j] })
                }
            }
        }
        if (term.length > 0) {
            addTranscriptRows(list, hits, open, busy, missing)
            list.push({ kind: "more", data: term })
        }
        return list
    }

    function search() {
        var term = searchText.trim()
        var known = localTerm
        localResults = term.length >= 2 ? core.searchLocal(term, inDescriptions) : ({})
        localTerm = term.length >= 2 ? term : ""
        if (localTerm !== known) {
            // The old passages do not belong to the new word
            transcriptHits = ({})
            openEpisodes = ({})
            transcriptBusy = false
            heldHits = null
            searchTranscripts()
        }
        openMenus = 0     // (review 348) the rows (and any open menu) are new
    }

    // (348) Context menus on the results. The episode menu reads the status
    // live (statusRevision), so it is right after an action without
    // rebuilding the list; the results themselves are read again after
    // changes (unsubscribed, bookmark edited …) - not while a menu is open,
    // and at the same scroll position.
    property int statusRevision: 0
    property int openMenus: 0
    function statusOf(episodeId, revision) {
        return core.episodeStatus(episodeId)
    }
    function refreshResults() {
        if (localTerm.length === 0) {
            return
        }
        if (rowsHeld()) {
            refreshTimer.restart()
            return
        }
        keepPlace(search)
    }
    Timer {
        id: refreshTimer
        interval: 700
        onTriggered: page.refreshResults()
    }
    Connections {
        target: core
        onQueueChanged: page.statusRevision++
        onEpisodeChanged: page.statusRevision++
        onDownloadsChanged: page.statusRevision++
        onDataSettled: { page.statusRevision++; refreshTimer.restart() }
        onBookmarksChanged: refreshTimer.restart()
    }

    // Searches once typing has paused (the own data answer at once)
    Timer {
        id: searchTimer
        interval: 400
        onTriggered: page.search()
    }

    Column {
        id: topColumn
        width: parent.width - appWindow.playerPanelWidth

        PageHeader {
            title: qsTr("Search my podcasts")
            description: qsTr("Podcasts, episodes, bookmarks, transcripts")
            descriptionWrapMode: Text.Wrap    // (482)
        }

        SearchField {
            id: searchField
            width: parent.width
            placeholderText: qsTr("Podcast, episode or bookmark")
            focus: true
            inputMethodHints: Qt.ImhNoPredictiveText
            EnterKey.iconSource: "image://theme/icon-m-enter-close"
            EnterKey.onClicked: {
                searchTimer.stop()
                page.search()
                focus = false
            }
            onTextChanged: {
                page.searchText = text
                searchTimer.restart()
            }
        }

        // How this page works - while the field is empty (353/354, Thomas
        // 18 Nov: where it searches, neutral words)
        Label {
            visible: page.searchText.trim().length === 0
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * Theme.horizontalPageMargin
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontSizeSmall
            color: Theme.secondaryColor
            text: (page.inDescriptions
                   ? qsTr("Searches podcast names and authors, episode titles and descriptions, and the names and notes of bookmarks.")
                   : qsTr("Searches podcast names and authors, episode titles and the names and notes of bookmarks. With \"Also in descriptions\" the episode descriptions too."))
                  + "\n" + qsTr("The order of the words, spaces and umlaut spellings don't matter. New podcasts: \"Discover\".")
                  + "\n" + qsTr("In transcripts the words are searched as you type them, one after the other.")
        }
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        anchors.topMargin: topColumn.height
        anchors.bottomMargin: appWindow.playerBarHeight
        anchors.rightMargin: appWindow.playerPanelWidth
        clip: true
        model: page.rows
        currentIndex: -1

        // (474) The switches scroll with the results: with the keyboard open there was no room
        // for them any more. Their height does not change while something is found
        header: Column {
            width: list.width
            // (236) Also search the descriptions (show notes as plain text)
            TextSwitch {
                text: qsTr("Also in descriptions")
                checked: page.inDescriptions
                automaticCheck: false
                onClicked: {
                    page.inDescriptions = !page.inDescriptions
                    core.setSetting("search.descriptions", page.inDescriptions ? "1" : "0")
                    page.search()
                }
            }
            TextSwitch {
                text: qsTr("Also in transcripts")
                description: page.transcriptCount > 0 ? qsTr("%n transcripts on this phone", "", page.transcriptCount)
                                                      : qsTr("No transcripts on this phone yet")
                checked: page.inTranscripts
                automaticCheck: false
                onClicked: {
                    page.inTranscripts = !page.inTranscripts
                    core.setSetting("search.transcripts", page.inTranscripts ? "1" : "0")
                    page.searchTranscripts()
                    transcriptsTimer.restart()
                }
            }
        }

        // Components inside the delegate: they see its data (rowItem.entry)
        delegate: Item {
            id: rowItem
            width: list.width
            height: rowLoader.height
            property var entry: modelData.data

            Loader {
                id: rowLoader
                width: parent.width
                sourceComponent: modelData.kind === "section" ? sectionRow
                               : modelData.kind === "podcast" ? podcastRow
                               : modelData.kind === "episode" ? episodeRow
                               : modelData.kind === "bookmark" ? bookmarkRow
                               : modelData.kind === "passage" ? passageRow
                               : modelData.kind === "passages" ? passagesRow
                               : modelData.kind === "busy" ? busyRow
                               : modelData.kind === "note" ? noteRow
                               : modelData.kind === "missing" ? missingRow
                               : moreRow
            }

            Component {
                id: sectionRow
                // (357) The Loader forces its width on the item and Silica
                // indents a SectionHeader on top of that (cut off on the
                // right, 348/353): in an Item, with margin and width given
                Item {
                    height: sectionHeader.height
                    SectionHeader {
                        id: sectionHeader
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        text: rowItem.entry
                    }
                }
            }

            // Own podcast (85) -> podcast page
            Component {
                id: podcastRow
                ListItem {
                    id: podcastItem
                    width: list.width
                    contentHeight: Theme.itemSizeLarge
                    onClicked: pageStack.push(appWindow.podcastPage(rowItem.entry.podcastId), { podcastId: rowItem.entry.podcastId })
                    onMenuOpenChanged: page.openMenus += menuOpen ? 1 : -1
                    // (348) The same menu as on the Podcasts page
                    menu: Component {
                        PodcastMenu {
                            podcastId: rowItem.entry.podcastId
                            title: rowItem.entry.title
                            unplayed: rowItem.entry.unplayed || 0
                        }
                    }
                    CoverImage {
                        id: podcastCover
                        x: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.itemSizeMedium
                        height: width
                        source: rowItem.entry.coverUrl
                        fallbackText: rowItem.entry.title
                    }
                    Column {
                        anchors {
                            left: podcastCover.right
                            leftMargin: Theme.paddingMedium
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        Label {
                            width: parent.width
                            text: rowItem.entry.title
                            truncationMode: TruncationMode.Fade
                            font.pixelSize: Theme.fontSizeSmall
                            color: podcastItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                        }
                        Label {
                            visible: text.length > 0
                            width: parent.width
                            text: rowItem.entry.author
                            truncationMode: TruncationMode.Fade
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: podcastItem.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                        }
                    }
                }
            }

            // Own episode (85) -> episode page
            Component {
                id: episodeRow
                ListItem {
                    id: episodeItem
                    width: list.width
                    contentHeight: Math.max(Theme.itemSizeLarge, episodeColumn.height + 2 * Theme.paddingMedium)
                    onClicked: pageStack.push(Qt.resolvedUrl("EpisodePage.qml"), { episodeId: rowItem.entry.episodeId })
                    onMenuOpenChanged: page.openMenus += menuOpen ? 1 : -1
                    // (488) As in the episode lists (EpisodeDelegate)
                    function deleteWithCountdown(episodeId) {
                        if (appWindow.refuseKeptDelete(episodeId)) {
                            return
                        }
                        if (appWindow.player.hasEpisode && appWindow.player.episodeId === episodeId) {
                            appWindow.remorseDeleteDownload(episodeId)
                            return
                        }
                        page.holdFor(remorseAction(qsTr("Deleting download"), appWindow.deleteDownloadAction(episodeId)))
                    }
                    // (348) The same menu as in every episode list
                    menu: Component {
                        EpisodeMenu {
                            ep: page.statusOf(rowItem.entry.episodeId, page.statusRevision)
                            onDeleteRequested: episodeItem.deleteWithCountdown(episodeId)
                        }
                    }
                    CoverImage {
                        id: episodeCover
                        x: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.itemSizeMedium
                        height: width
                        source: rowItem.entry.imageUrl
                        fallbackText: rowItem.entry.podcastTitle
                    }
                    Column {
                        id: episodeColumn
                        anchors {
                            left: episodeCover.right
                            leftMargin: Theme.paddingMedium
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        Label {
                            width: parent.width
                            text: rowItem.entry.title
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontSizeSmall
                            color: episodeItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                        }
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: episodeItem.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                            text: {
                                var parts = [rowItem.entry.podcastTitle, TimeFormat.day(rowItem.entry.published, qsTr("today"), qsTr("yesterday"))]
                                if (rowItem.entry.played) {
                                    parts.push(qsTr("played"))
                                }
                                return parts.join(" · ")
                            }
                        }
                        // (236) Found in the description: the passage
                        Label {
                            visible: (rowItem.entry.excerpt || "").length > 0
                            width: parent.width
                            text: rowItem.entry.excerpt || ""
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontSizeExtraSmall
                            font.italic: true
                            color: episodeItem.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                        }
                    }
                }
            }

            // Bookmark (85) -> plays from there, as on the bookmarks page
            Component {
                id: bookmarkRow
                ListItem {
                    id: bookmarkItem
                    width: list.width
                    contentHeight: Math.max(Theme.itemSizeMedium, bookmarkColumn.height + 2 * Theme.paddingMedium)
                    onClicked: appWindow.player.playFrom(rowItem.entry.episodeId, rowItem.entry.position)
                    onMenuOpenChanged: page.openMenus += menuOpen ? 1 : -1
                    // (488) The countdown on the row
                    function deleteWithCountdown(bookmarkId) {
                        var countdown = remorseAction(qsTr("Deleting bookmark"), appWindow.deleteBookmarkAction(bookmarkId))
                        page.holdFor(countdown)
                        ranCountdown.target = countdown
                    }
                    // (488) Deleted, but the rows wait for another countdown: not shown again
                    Connections {
                        id: ranCountdown
                        target: null
                        onTriggered: bookmarkItem.hidden = true
                    }
                    // (348) As on the bookmarks page
                    menu: Component {
                        ContextMenu {
                            MenuItem {
                                text: qsTr("Open episode")
                                onClicked: pageStack.push(Qt.resolvedUrl("EpisodePage.qml"), { episodeId: rowItem.entry.episodeId })
                            }
                            MenuItem {
                                text: qsTr("Rename / note")
                                onClicked: appWindow.editBookmark(rowItem.entry)
                            }
                            MenuItem {
                                text: qsTr("Delete bookmark")
                                onClicked: bookmarkItem.deleteWithCountdown(rowItem.entry.bookmarkId)
                            }
                        }
                    }
                    Column {
                        id: bookmarkColumn
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        // (255) The bookmark ribbon instead of the star
                        Row {
                            width: parent.width
                            spacing: Theme.paddingSmall
                            BookmarkIcon {
                                id: bookmarkMarkIcon
                                anchors.verticalCenter: parent.verticalCenter
                                width: Theme.iconSizeExtraSmall * 0.8
                                filled: true
                                color: bookmarkItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                            }
                            Label {
                                width: parent.width - bookmarkMarkIcon.width - parent.spacing
                                truncationMode: TruncationMode.Fade
                                font.pixelSize: Theme.fontSizeSmall
                                color: bookmarkItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                                text: ((rowItem.entry.title || "").length > 0 ? rowItem.entry.title : qsTr("Bookmark"))
                                      + " · " + TimeFormat.clock(rowItem.entry.position)
                            }
                        }
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: bookmarkItem.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                            text: rowItem.entry.episodeTitle + " · " + rowItem.entry.podcastTitle
                        }
                        Label {
                            visible: (rowItem.entry.note || "").length > 0
                            width: parent.width
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryHighlightColor
                            text: rowItem.entry.note || ""
                        }
                    }
                }
            }

            // (474) A paragraph of a transcript -> the transcript there; nothing plays
            Component {
                id: passageRow
                BackgroundItem {
                    id: passageItem
                    width: list.width
                    height: passageText.height + 2 * Theme.paddingSmall
                    onClicked: pageStack.push(Qt.resolvedUrl("TranscriptPage.qml"),
                                              { episodeId: rowItem.entry.episodeId, startRow: rowItem.entry.row,
                                                startSearch: page.transcriptTerm })
                    Label {
                        id: passageTime
                        x: Theme.horizontalPageMargin
                        y: Theme.paddingSmall
                        width: Theme.itemSizeMedium
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: passageItem.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                        text: rowItem.entry.seconds >= 0 ? TimeFormat.clock(rowItem.entry.seconds) : ""
                    }
                    Label {
                        id: passageText
                        anchors {
                            left: passageTime.right
                            leftMargin: Theme.paddingMedium
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                        }
                        y: Theme.paddingSmall
                        wrapMode: Text.Wrap
                        maximumLineCount: 4
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontSizeExtraSmall
                        textFormat: Text.StyledText
                        color: passageItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: core.markedText(rowItem.entry.text, page.transcriptTerm, "" + Theme.highlightColor)
                    }
                }
            }

            // (474) The rest of an episode: opened here, and more than that in the transcript
            Component {
                id: passagesRow
                BackgroundItem {
                    id: passagesItem
                    width: list.width
                    height: Theme.itemSizeExtraSmall
                    onClicked: {
                        if (rowItem.entry.inside) {
                            pageStack.push(Qt.resolvedUrl("TranscriptPage.qml"),
                                           { episodeId: rowItem.entry.episodeId, startRow: rowItem.entry.row,
                                             startSearch: page.transcriptTerm })
                        } else {
                            page.showAll(rowItem.entry.episodeId)
                        }
                    }
                    Label {
                        x: Theme.horizontalPageMargin + Theme.itemSizeMedium + Theme.paddingMedium
                        width: parent.width - x - Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: passagesItem.highlighted ? Theme.primaryColor : Theme.highlightColor
                        text: rowItem.entry.inside ? qsTr("%n more in the transcript", "", rowItem.entry.rest) + " ›"
                                                   : qsTr("%n more", "", rowItem.entry.rest)
                    }
                }
            }

            Component {
                id: busyRow
                Item {
                    width: list.width
                    height: Theme.itemSizeSmall
                    BusyIndicator {
                        id: busySign
                        x: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        size: BusyIndicatorSize.Small
                        running: true
                    }
                    Label {
                        anchors {
                            left: busySign.right
                            leftMargin: Theme.paddingMedium
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.secondaryHighlightColor
                        text: qsTr("Searching transcripts: %1 of %2").arg(page.transcriptsDone).arg(page.transcriptsTotal)
                    }
                }
            }

            Component {
                id: noteRow
                Item {
                    width: list.width
                    height: noteLabel.height + 2 * Theme.paddingMedium
                    Label {
                        id: noteLabel
                        x: Theme.horizontalPageMargin
                        y: Theme.paddingMedium
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                        text: rowItem.entry
                    }
                }
            }

            // (474) Only what is on the phone is searched: the way to the rest
            Component {
                id: missingRow
                BackgroundItem {
                    id: missingItem
                    width: list.width
                    height: Math.max(Theme.itemSizeSmall, missingLabel.height + 2 * Theme.paddingMedium)
                    onClicked: pageStack.push(Qt.resolvedUrl("TranscriptLoadPage.qml"))
                    Label {
                        id: missingLabel
                        anchors {
                            left: parent.left
                            right: parent.right
                            leftMargin: Theme.horizontalPageMargin
                            rightMargin: Theme.horizontalPageMargin + Theme.iconSizeSmall
                            verticalCenter: parent.verticalCenter
                        }
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        color: missingItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: qsTr("%n more transcripts can be loaded", "", rowItem.entry)
                    }
                    PageArrow {}
                }
            }

            // To the Podcast Index search with the same term (99)
            Component {
                id: moreRow
                BackgroundItem {
                    id: moreItem
                    width: list.width
                    height: Theme.itemSizeMedium
                    onClicked: pageStack.push(Qt.resolvedUrl("SearchPage.qml"), { initialText: rowItem.entry })
                    Image {
                        id: moreIcon
                        x: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        source: "image://theme/icon-m-search?" + (moreItem.highlighted ? Theme.highlightColor : Theme.primaryColor)
                    }
                    Label {
                        anchors {
                            left: moreIcon.right
                            leftMargin: Theme.paddingMedium
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        truncationMode: TruncationMode.Fade
                        text: qsTr("Search for a new podcast: \"%1\"").arg(rowItem.entry)
                        color: moreItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                    }
                }
            }
        }

        // Only "search for a new podcast" left: nothing found here
        ViewPlaceholder {
            enabled: page.localTerm.length > 0 && page.transcriptSearch === 0
                     && page.rows.length <= (page.inTranscripts && page.missingTranscripts > 0 ? 2 : 1)
            text: qsTr("Nothing found on the device")
            hintText: qsTr("Search for a new podcast below")
            verticalOffset: -Theme.itemSizeLarge
        }

        VerticalScrollDecorator {}
    }
}
