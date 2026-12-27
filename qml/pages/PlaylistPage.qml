// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import harbour.sailcast 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// The playlist page, top to bottom (order since 24):
//   "Now playing"        - the current episode, always shown here; no
//                          context menu (tap: episode page with all actions)
//   "Playlist"           - the manual queue: episodes added with "Play
//                          next" / "Add to end of playlist"; started from
//                          here they are played one after the other (see
//                          PlayerController, playback context); a played
//                          episode leaves it. Sorted by dragging the handle
//                          on the left; dragged onto the area below the
//                          last episode ("Release here to remove") it
//                          leaves the list.
//   "Continue listening" - episodes in progress, most recently played
//                          first; collapsible (tap the header): collapsed
//                          only the header with the number, expanded the
//                          latest 5 and "Show all"; the state is stored.
// "Now playing" is in the list header, "Continue listening" in the footer:
// a growing header of a ListView grows upwards on Qt 5.6 and made open
// context menus jump away (23) - a footer grows downwards.
// The current episode appears only once, under "Now playing".
// Part of the ring navigation.
// (475) With own lists, chips below the page header choose what the list shows: the
// playlist or one of the lists ("Continue listening" and "Recently finished" belong to the
// playlist). The chips wrap: nothing to swipe that would get in the way of the pages.
Page {
    id: page
    // (390b) A data change while the page was not shown: refreshed when it
    // becomes active again
    property bool _dataStale: false
    Connections {
        target: page
        onStatusChanged: {
            if (page.status === PageStatus.Active && page._dataStale) {
                page._dataStale = false
                appWindow.timed("PlaylistPage (back)", function() { page.refreshContinueTotal(); page.queueStats = core.queueStats(page.playingId, page.listId) })
            }
        }
    }
    objectName: "playlistPage"
    property bool ringMember: false

    readonly property int currentId: appWindow.player.hasEpisode ? appWindow.player.episodeId : -1
    readonly property int collapsedRows: 5
    property bool continueExpanded: core.setting("ui.continueExpanded", "0") === "1"

    function toggleContinue() {
        list._keepTop = false
        continueExpanded = !continueExpanded
        core.setSetting("ui.continueExpanded", continueExpanded ? "1" : "0")
    }

    readonly property int listId: appWindow.shownList
    readonly property bool isPlaylist: listId === 0
    property var lists: core.lists()
    property string listTitle: core.listName(listId)
    // (476) A rule fills the list shown (not one that rests)
    readonly property bool listHasRule: {
        for (var i = 0; i < lists.length; i++) {
            if (lists[i].listId === listId) {
                return lists[i].ruleActive === true
            }
        }
        return false
    }
    // (477) What is set, for the empty list; also of a rule that rests
    readonly property bool listRuleStored: {
        for (var i = 0; i < lists.length; i++) {
            if (lists[i].listId === listId) {
                return lists[i].hasRule === true
            }
        }
        return false
    }
    function refreshLists() {
        lists = core.lists()
        listTitle = core.listName(listId)
        askWhyEmpty()
    }
    // (478) An empty list with a rule says why: what matches waits elsewhere, or nothing matches.
    // Counted in the background and only while the page is shown (the dialog counts too)
    property int emptyCount: 0
    property string emptyNote: ""
    function askWhyEmpty() {
        emptyNote = ""
        emptyCount = 0
        if (status === PageStatus.Active && listHasRule && queue.count === 0) {
            emptyCount = core.countListRules(core.listRules(listId), listId)
        }
    }
    Connections {
        target: core
        onListRulesCounted: {
            if (number !== page.emptyCount) {
                return
            }
            page.emptyCount = 0
            if (matching === 0) {
                page.emptyNote = qsTr("No unplayed episode matches at the moment.")
            } else if (matching > 0 && waiting === 0) {
                page.emptyNote = qsTr("What matches now is already in the playlist, in another list or playing, so it stays there.")
            }
        }
    }
    onListIdChanged: {
        endSelect()         // (490)
        refreshLists()
        list._keepTop = true
        queueStats = core.queueStats(playingId, listId)
        playingList = core.contextList(playingId)
        sortLine = sortLineText()
        list.positionViewAtBeginning()
    }
    Connections {
        target: core
        onListsChanged: page.refreshLists()
        onQueueChanged: page.refreshLists()
    }

    EpisodeListModel {
        id: nowPlaying
        filter: EpisodeListModel.Single
        episodeId: page.currentId
    }

    EpisodeListModel {
        id: continuing
        filter: EpisodeListModel.InProgress
        excludeEpisodeId: page.currentId
        // One more than shown, to know whether "Show all" is needed
        limit: page.collapsedRows + 1
        onCountChanged: page.refreshContinueTotal()
    }

    // Number for the collapsed header
    property int continueTotal: 0

    function refreshContinueTotal() {
        continueTotal = core.inProgressCount(currentId)
    }

    onCurrentIdChanged: refreshContinueTotal()
    Component.onCompleted: refreshContinueTotal()

    Connections {
        target: core
        onDataSettled: {
            // (390b) Only while the page is shown; else once when it comes back
            if (page.status !== PageStatus.Active) {
                page._dataStale = true
                return
            }
            appWindow.timed("PlaylistPage continueTotal", function() { page.refreshContinueTotal() })
        }
    }

    // (188) "Recently heard": heard to the end or skipped in the player,
    // newest first - to come back to a skipped one; collapsed by default
    property bool recentExpanded: core.setting("ui.recentExpanded", "0") === "1"
    function toggleRecent() {
        list._keepTop = false
        recentExpanded = !recentExpanded
        core.setSetting("ui.recentExpanded", recentExpanded ? "1" : "0")
    }
    EpisodeListModel {
        id: recent
        filter: EpisodeListModel.Recent
        excludeEpisodeId: page.currentId
        limit: 10
    }

    // (190) Tiles below the header: time left, episodes, downloaded
    // (246) The other playlist episodes from the core; the one playing
    // added here with its live position - counted in both tiles, the time
    // at the current speed, updated every 5 s while it plays
    readonly property int playingId: appWindow.player.hasEpisode ? appWindow.player.episodeId : -1
    property var queueStats: core.queueStats(playingId, listId)
    // (475) The list the episode playing belongs to (its own, else the one that ran last)
    property int playingList: core.contextList(playingId)
    onPlayingIdChanged: {
        queueStats = core.queueStats(playingId, listId)
        playingList = core.contextList(playingId)
    }
    Connections {
        target: core
        onQueueChanged: {
            page.queueStats = core.queueStats(page.playingId, page.listId)
            page.playingList = core.contextList(page.playingId)
        }
        onDataSettled: {
            if (page.status !== PageStatus.Active) {
                page._dataStale = true
                return
            }
            appWindow.timed("PlaylistPage queueStats", function() { page.queueStats = core.queueStats(page.playingId, page.listId) })
        }
    }
    // (477) "Download all": the start of many downloads gives many signals
    Connections {
        target: core
        onDownloadsChanged: statsTimer.restart()
    }
    Timer {
        id: statsTimer
        interval: 300
        onTriggered: {
            if (page.status !== PageStatus.Active) {
                page._dataStale = true
                return
            }
            page.queueStats = core.queueStats(page.playingId, page.listId)
        }
    }
    readonly property bool batchLoading: queueStats.batchTotal > 0
    // Nothing left to start, but something is loading (started one by one, or before the app was closed)
    readonly property bool restLoading: !batchLoading && queueStats.missing === 0 && queueStats.loading > 0
    readonly property string downloadLine: batchLoading
            ? qsTr("Downloading · %1 of %2").arg(queueStats.batchDone).arg(queueStats.batchTotal)
            : restLoading ? qsTr("Downloading · %1").arg(queueStats.loading)
            : queueStats.missing > 0 ? qsTr("Download all · %1").arg(queueStats.missing) : ""

    property int livePosition: appWindow.player.position
    Timer {
        interval: 5000
        repeat: true
        running: appWindow.player.playing && page.status === PageStatus.Active
        onTriggered: page.livePosition = appWindow.player.position
    }
    Connections {
        target: appWindow.player
        onEpisodeIdChanged: page.livePosition = appWindow.player.position
        onPlayingChanged: page.livePosition = appWindow.player.position
    }
    readonly property bool playingCounts: playingId > 0 && playingList === listId && appWindow.player.info.played !== true
    readonly property int tileCount: (queueStats.count || 0) + (playingCounts ? 1 : 0)
    readonly property int tileDownloaded: (queueStats.downloaded || 0)
                                          + (playingCounts && appWindow.player.info.downloaded === true ? 1 : 0)
    readonly property real tileSeconds: {
        var rest = playingCounts ? Math.max(0, appWindow.player.duration - livePosition) : 0
        var rate = appWindow.player.rate > 0 ? appWindow.player.rate : 1
        return ((queueStats.seconds || 0) + rest) / rate
    }

    // (275) The line above the playlist: "Sort" or what it is kept sorted by
    property string sortLine: sortLineText()
    function sortLineText() {
        // (475) listId, not isPlaylist: on a change of the list that binding is not updated yet
        var isPl = listId === 0
        var keep = isPl && core.setting("playlist.sortKeep", "0") === "1"
        var m = core.setting(isPl ? "playlist.sortMode" : "list." + listId + ".sortMode", "")
        var names = {
            oldest: qsTr("Oldest first"), newest: qsTr("Newest first"), shortest: qsTr("Shortest first"),
            lastDownloaded: qsTr("Last downloaded first"), byPodcast: qsTr("By podcast"),
            smartShuffle: qsTr("Smart Shuffle")
        }
        // (281) With pinned episodes their number: the list may look
        // unsorted otherwise (pins stay where they are)
        var pins = core.pinnedCount(listId)
        var pinText = pins > 0 ? " · " + qsTr("%1 pinned").arg(pins) : ""
        if (!names[m]) {
            return qsTr("Sort") + pinText
        }
        // (288) Not kept sorted and hand-placed episodes: the list no longer
        // follows the sorting chosen last, so the line does not name it
        if (pins > 0 && !keep) {
            return qsTr("Sort") + pinText
        }
        // (276) Always the sorting chosen last; kept sorted: says so
        return (keep ? qsTr("Kept sorted: %1").arg(names[m])
                : qsTr("Sort · %1").arg(names[m])) + pinText
    }
    Connections {
        target: core
        onSettingsChanged: page.sortLine = page.sortLineText()
        onQueueChanged: page.sortLine = page.sortLineText()
    }

    EpisodeListModel {
        id: queue
        filter: EpisodeListModel.Queue
        listId: page.listId
        excludeEpisodeId: page.currentId
    }

    // Two or more episodes in the playlist for the first time: sorting and
    // removing (52)
    // (254, usability audit #7) "sort" alone didn't say *what* it sorts -
    // forum feedback echoed this. Now says it directly: the play order.
    // New key ("playlist2"): existing users already dismissed the old,
    // vaguer wording, so they get the clearer one once too.
    // (477) After the first own list: what press and hold does
    function _playlistHint() {
        if (lists.length > 0) {
            appWindow.showHint("listHold", qsTr("Press and hold a list to change it"), page)
        }
        if (queue.count >= 2) {
            appWindow.showHint("playlist2", qsTr("Drag an episode by its handle to set the play order, below the list to remove it"), page)
        }
    }
    Connections {
        target: queue
        onCountChanged: {
            page._playlistHint()
            page.askWhyEmpty()
            page.pruneSelection()
        }
        // (490) The same number of rows, but others
        onRowsRemoved: page.pruneSelection()
        onModelReset: page.pruneSelection()
    }
    onStatusChanged: {
        _playlistHint()
        // (490) Leaving the page ends the selection (not for the list choice over it)
        if (status === PageStatus.Inactive && selectMode && !_inDialog) {
            endSelect()
        }
        if (status === PageStatus.Active) {
            _inDialog = false
            sortLine = sortLineText()
            askWhyEmpty()
        }
    }

    CountdownPopup {
        id: remorse
    }

    // (490) The selection in the playlist or the list shown ("Remove", "Move"); the other parts of the page are dimmed meanwhile
    readonly property bool selectMode: selection.active
    property bool _inDialog: false
    SelectionState {
        id: selection
        allKeys: function() { return queue.allEpisodeIds() }
        keysBetween: function(a, b) { return queue.episodeIdsBetween(a, b) }
        onMarked: appWindow.showHint("selectRange", qsTr("Press and hold another episode to mark all episodes in between"), page, true)
    }
    function startSelect(ids) {
        list._keepTop = false
        appWindow.collapsePlayerBar()
        selection.begin("queue", ids)
    }
    function endSelect() {
        selection.end()
    }
    // Rows gone or moved away meanwhile: their marks go, an empty list ends the mode
    function pruneSelection() {
        if (!selectMode) return
        if (queue.count === 0) endSelect()
        else selection.prune()
    }
    function removeSelected() {
        var ids = selection.visibleKeys()
        if (ids.length === 0) return
        var from = listId
        var text = from === 0 ? qsTr("Removing %n episodes from the playlist", "", ids.length)
                              : qsTr("Removing %n episodes from the list", "", ids.length)
        endSelect()
        remorse.run(text, function() { core.queueRemoveSeveral(ids, from) }, undefined, "remove " + ids.join(","))
    }
    function moveSelected() {
        var ids = selection.visibleKeys()
        if (ids.length === 0) return
        _inDialog = true
        var choice = pageStack.push(Qt.resolvedUrl("ListChoicePage.qml"), { episodeIds: ids, fromList: listId })
        choice.chosen.connect(function(target) {
            page.endSelect()
            core.moveSeveralToList(ids, target)
        })
    }

    // --- Dragging (as the favourites in Sailwave) ---
    property int dragIndex: -1
    property real dragViewY: 0   // finger position in view coordinates

    function startDrag(index, viewY) {
        list._keepTop = false
        list.interactive = false
        dragIndex = index
        dragViewY = viewY
    }

    // Finger over the area below the last episode: release removes
    property bool overRemoveZone: false

    function moveDraggedTo(viewY) {
        dragViewY = viewY
        if (dragIndex < 0) {
            return
        }
        var zone = list.footerItem ? list.footerItem.removeZone : null
        if (zone) {
            var y = zone.mapFromItem(list, 0, viewY).y
            overRemoveZone = y >= 0 && y <= zone.height
            if (overRemoveZone) {
                return
            }
        }
        var contentY = viewY + list.contentY
        var target = list.indexAt(Theme.horizontalPageMargin, contentY)
        if (target < 0) {
            // Above the first row (header) or below the last one
            target = contentY < list.originY + list.headerItem.height ? 0 : queue.count - 1
        }
        target = Math.max(0, Math.min(queue.count - 1, target))
        if (target !== dragIndex) {
            queue.move(dragIndex, target)
            dragIndex = target
        }
    }

    function finishDrag() {
        list.interactive = true
        if (dragIndex < 0) {
            return
        }
        var removeId = overRemoveZone ? queue.episodeIdAt(dragIndex) : -1
        // (275) The dragged episode is pinned at its new place (not when removed)
        var movedId = overRemoveZone ? -1 : queue.episodeIdAt(dragIndex)
        dragIndex = -1
        overRemoveZone = false
        if (removeId > 0) {
            // (288) Not written: the rows moved while the finger passed over
            // them went back (a cancelled removal used to keep the new order)
            queue.endDrag()     // (412, code review) reload() alone left the drag flag set: no more updates
        } else {
            queue.commitQueueOrder(movedId)
        }
        if (removeId > 0) {
            remorse.run(page.isPlaylist ? qsTr("Removing from playlist") : qsTr("Removing from list"),
                            function() { core.queueRemove(removeId) }, undefined, "remove " + removeId)
        }
    }

    // Scrolls while the finger is held near the top or bottom edge
    Timer {
        id: autoScroll
        interval: 30
        repeat: true
        running: page.dragIndex >= 0
                 && (page.dragViewY < Theme.itemSizeMedium
                     || page.dragViewY > list.height - Theme.itemSizeMedium)
        onTriggered: {
            var step = page.dragViewY < Theme.itemSizeMedium ? -Theme.paddingLarge : Theme.paddingLarge
            var maxY = list.originY + list.contentHeight - list.height
            list.contentY = Math.max(list.originY, Math.min(maxY, list.contentY + step))
            page.moveDraggedTo(page.dragViewY)
        }
    }

    // (264, Thomas 6 Nov: the menu under "Recently heard" darkened the row
    // but nothing showed) The rows of the footer are no delegates of the
    // list, so Silica does not scroll their menu into view - it opened below
    // the visible area (behind the player bar). Scrolled by hand once the
    // menu has opened.
    function revealRow(row) {
        revealTimer.row = row
        revealTimer.restart()
    }
    Timer {
        id: revealTimer
        interval: 300
        property Item row: null
        onTriggered: {
            if (!row || !row.menuOpen) {
                return
            }
            var bottom = row.mapToItem(list.contentItem, 0, 0).y + row.height + Theme.paddingLarge
            var viewBottom = list.contentY + list.height
            if (bottom > viewBottom) {
                var maxY = list.originY + list.contentHeight - list.height
                list.contentY = Math.min(list.contentY + (bottom - viewBottom), Math.max(list.contentY, maxY))
            }
        }
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        anchors.bottomMargin: appWindow.playerBarHeight + selectBar.height
        anchors.rightMargin: appWindow.playerPanelWidth
        clip: true
        model: queue
        // Opens at the top (65: it used to start at the first playlist
        // row, "Now playing" above it out of view): no current item to
        // follow, and while nobody has scrolled yet the top is kept when
        // the header grows (Now playing, covers loading)
        currentIndex: -1
        property bool _keepTop: true
        onMovementStarted: _keepTop = false
        // (478) Not at once: while the pages are built, positioning from inside
        // the layout creates rows again within their own creation (Qt warns and
        // Silica then writes some 130 TypeErrors)
        onContentHeightChanged: if (_keepTop) topTimer.restart()
        Component.onCompleted: topTimer.restart()
        Timer {
            id: topTimer
            interval: 1
            onTriggered: list.positionViewAtBeginning()
        }

        header: Column {
            width: list.width
            // (169) After scrolling, a growing header (chapters of "Now
            // playing" opened) grew upwards out of view, because the list
            // keeps its first row in place: while the header is in view,
            // its top stays where it is instead
            property real _lastHeight: 0
            onHeightChanged: {
                var delta = height - _lastHeight
                _lastHeight = height
                if (list._keepTop) {
                    topTimer.restart()
                } else if (delta !== 0 && list.contentY < y + height) {
                    list.contentY = Math.max(list.originY, list.contentY - delta)
                }
            }

            PageHeader {
                title: qsTr("Playlist")
                // (190) The number is in the tiles now
            }
            // (255) Neighbours of the ring, below the header
            RingNeighbours { kind: "playlist"; ringMember: page.ringMember }
            YearLine { kind: "playlist" }

            // (475) Which list is shown. (476) Always there: without an own list it says what "+" does.
            // (478) Press and hold on an own list opens its menu right below the chips
            Item {
                id: chipBox
                width: parent.width
                height: chipFlow.height + chipMenu.height

                Flow {
                    id: chipFlow
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    spacing: Theme.paddingSmall
                    Chip {
                        id: playlistChip
                        text: qsTr("Playlist")
                        on: page.isPlaylist
                        onClicked: appWindow.showList(0)
                    }
                    // (479) The one playlist, then the own lists
                    Item {
                        width: Theme.paddingSmall
                        height: playlistChip.height
                        Rectangle {
                            anchors.centerIn: parent
                            width: 1
                            height: Math.round(parent.height * 0.6)
                            color: Theme.rgba(Theme.primaryColor, 0.4)
                        }
                    }
                    Repeater {
                        model: page.lists
                        delegate: Chip {
                            text: modelData.name
                            on: page.listId === modelData.listId
                            onClicked: appWindow.showList(modelData.listId)
                            holdable: true
                            onHeld: chipMenu.openFor(index)
                        }
                    }
                    Chip {
                        text: page.lists.length > 0 ? "\uff0b" : "\uff0b " + qsTr("New list")
                        onClicked: appWindow.newList(function(id) { appWindow.showList(id) })
                    }
                }
                ContextMenu {
                    id: chipMenu
                    property int at: -1
                    property var entry: at >= 0 && at < page.lists.length ? page.lists[at] : null
                    function openFor(index) {
                        at = index
                        open(chipBox)
                    }
                    MenuItem {
                        text: qsTr("Fill automatically …")
                        onClicked: pageStack.push(Qt.resolvedUrl("ListRulesDialog.qml"),
                                                  { listId: chipMenu.entry.listId, listName: chipMenu.entry.name })
                    }
                    MenuItem {
                        visible: chipMenu.entry !== null && chipMenu.entry.hasRule === true     // (485)
                        text: qsTr("Stop filling automatically")
                        onClicked: appWindow.remorseStopFilling(chipMenu.entry.listId, chipMenu.entry.name)
                    }
                    MenuItem {
                        text: qsTr("Rename")
                        onClicked: appWindow.renameList(chipMenu.entry.listId, chipMenu.entry.name)
                    }
                    MenuItem {
                        visible: chipMenu.at > 0
                        text: qsTr("Move left")
                        onClicked: core.moveList(chipMenu.entry.listId, -1)
                    }
                    MenuItem {
                        visible: chipMenu.at >= 0 && chipMenu.at < page.lists.length - 1
                        text: qsTr("Move right")
                        onClicked: core.moveList(chipMenu.entry.listId, 1)
                    }
                    MenuItem {
                        text: qsTr("Delete")
                        onClicked: pageStack.push(Qt.resolvedUrl("ListDeleteDialog.qml"), {
                            listId: chipMenu.entry.listId, listName: chipMenu.entry.name,
                            count: chipMenu.entry.count
                        })
                    }
                    MenuItem {
                        text: qsTr("Manage lists …")
                        onClicked: pageStack.push(Qt.resolvedUrl("ListsPage.qml"))
                    }
                }
            }
            Item { width: 1; height: Theme.paddingMedium }

            // (190) Is it enough for the trip? Only with a playlist
            StatTiles {
                visible: page.tileCount > 0
                tiles: [
                    { value: TimeFormat.length(Math.round(page.tileSeconds), qsTr("%1 h %2 min"), qsTr("%1 min")),
                      label: qsTr("left to listen"), fit: true },
                    // (231) "1 episodes": singular (no English .ts, so no %n plural form)
                    { value: "" + page.tileCount, label: page.tileCount === 1 ? qsTr("episode") : qsTr("episodes") },
                    // (253, usability audit #10) Tap: the Downloads page
                    { value: "" + page.tileDownloaded, label: qsTr("downloaded"), tappable: true }
                ]
                onTileClicked: if (index === 2) appWindow.openDownloads()
            }
            Item { width: 1; height: Theme.paddingMedium; visible: page.tileCount > 0 }

            // --- Now playing ---
            SectionHeader {
                visible: nowPlaying.count > 0
                text: qsTr("Now playing")
            }

            Repeater {
                model: nowPlaying
                delegate: EpisodeDelegate {
                    id: nowRow
                    width: list.width
                    enabled: !page.selectMode                   // (490)
                    opacity: enabled ? 1.0 : Theme.opacityLow
                    inPlaylist: model.queued
                    playlistContext: model.queued
                    // (391, Thomas 20 Nov) The menu is back here. It grows the list
                    // header (Qt 5.6 grows it upwards: the row jumped away, that was
                    // why there was none): while the list is at the top it stays
                    // there (the same rule that keeps the top when the header
                    // grows, `_keepTop`); scrolled down, the menu opens as in
                    // the footer rows. Hidden switch playlist.nowPlayingMenu = 0
                    // takes it away again without a new build.
                    menuEnabled: core.setting("playlist.nowPlayingMenu", "1") !== "0"
                    onMenuOpenChanged: {
                        if (!menuOpen) {
                            return
                        }
                        if (list.contentY - list.originY < Theme.itemSizeLarge) {
                            list._keepTop = true
                            list.positionViewAtBeginning()
                        } else {
                            page.revealRow(nowRow)
                        }
                    }
                }
            }

            // --- Playlist ---
            SectionHeader {
                // (413, GUI review) not directly below the page header of the same name
                visible: (nowPlaying.count > 0 || page.tileCount > 0)
                         && (nowPlaying.count > 0 || continuing.count > 0 || queue.count > 0 || !page.isPlaylist)
                text: page.isPlaylist ? qsTr("Playlist") : page.listTitle
            }

            // (275) Sort once / keep sorted, from two episodes on. (477) On the left "Download all"
            // while something is missing; two lines when both do not fit
            Item {
                id: sortRow
                // Not the "visible" of the two below: it is false while this row or the page is hidden
                readonly property bool canDownload: page.downloadLine !== ""
                readonly property bool canSort: queue.count >= 2
                readonly property bool stacked: canDownload && canSort
                        && downloadLabel.implicitWidth + sortLabel.implicitWidth
                           + 2 * Theme.horizontalPageMargin + 2 * Theme.paddingLarge > width
                visible: canDownload || canSort
                width: parent.width
                height: Theme.itemSizeExtraSmall * (stacked ? 2 : 1)
                BackgroundItem {
                    id: downloadItem
                    visible: sortRow.canDownload
                    width: sortRow.stacked || !sortRow.canSort
                           ? parent.width : downloadLabel.implicitWidth + Theme.horizontalPageMargin + Theme.paddingLarge
                    height: Theme.itemSizeExtraSmall
                    onClicked: {
                        if (page.batchLoading || page.restLoading) {
                            appWindow.askCancelListDownloads(page.listId, page.batchLoading
                                    ? page.queueStats.batchTotal - page.queueStats.batchDone : page.queueStats.loading)
                        } else {
                            pageStack.push(Qt.resolvedUrl("DownloadAllDialog.qml"),
                                           { listId: page.listId,
                                             podcastTitle: page.isPlaylist ? qsTr("Playlist") : page.listTitle })
                        }
                    }
                    Label {
                        id: downloadLabel
                        anchors {
                            left: parent.left
                            leftMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        width: Math.min(implicitWidth, sortRow.width - 2 * Theme.horizontalPageMargin)
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeSmall
                        color: parent.highlighted ? Theme.primaryColor : Theme.highlightColor
                        text: page.downloadLine
                    }
                }
                BackgroundItem {
                    id: sortItem
                    visible: sortRow.canSort
                    y: sortRow.stacked ? Theme.itemSizeExtraSmall : 0
                    x: sortRow.stacked || !sortRow.canDownload ? 0 : downloadItem.width
                    width: parent.width - x
                    height: Theme.itemSizeExtraSmall
                    onClicked: pageStack.push(Qt.resolvedUrl("SortPlaylistPage.qml"), { listId: page.listId })
                    Label {
                        id: sortLabel
                        anchors {
                            left: parent.left
                            leftMargin: sortItem.x > 0 ? Theme.paddingLarge : Theme.horizontalPageMargin
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        horizontalAlignment: Text.AlignRight
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeSmall
                        color: parent.highlighted ? Theme.primaryColor : Theme.highlightColor
                        text: page.sortLine + " ›"
                    }
                }
            }

            Label {
                // An own list always here, above the way to fill it (no ViewPlaceholder)
                visible: queue.count === 0 && (nowPlaying.count > 0 || !page.isPlaylist || continuing.count > 0)
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: implicitHeight + (page.listRuleStored ? Theme.paddingSmall : Theme.paddingLarge)
                wrapMode: Text.Wrap
                text: page.isPlaylist
                      ? qsTr("Nothing in the playlist – add episodes with \"Play next\" or \"Add to end of playlist\" in their menu")
                      : page.listHasRule
                        ? qsTr("Nothing waits in this list. It fills itself at the next updates:")
                      : page.listRuleStored
                        ? qsTr("Nothing waits in this list, and at the moment it does not fill itself:")
                        : qsTr("Nothing waits in this list. Add episodes with \"Add to list …\" in their menu, or let the list fill itself with new episodes:")
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
            }
            // (477) What is set; page.lists is read anew when a rule changed
            Label {
                visible: queue.count === 0 && !page.isPlaylist && page.listRuleStored
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: implicitHeight + Theme.paddingLarge
                wrapMode: Text.Wrap
                color: page.listHasRule ? Theme.highlightColor : Theme.errorColor
                text: visible && page.lists ? core.listRuleSentence(core.listRules(page.listId)) : ""
            }
            // (478) Why it is empty
            Label {
                visible: queue.count === 0 && !page.isPlaylist && page.emptyNote !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: implicitHeight + Theme.paddingLarge
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: page.emptyNote
            }
            Chip {
                visible: queue.count === 0 && !page.isPlaylist
                x: Theme.horizontalPageMargin
                text: page.listRuleStored ? qsTr("Change …") : qsTr("Fill automatically …")
                onClicked: pageStack.push(Qt.resolvedUrl("ListRulesDialog.qml"),
                                          { listId: page.listId, listName: page.listTitle })
            }
            Item { width: 1; height: Theme.paddingLarge; visible: queue.count === 0 && !page.isPlaylist }
        }

        // Also downloads and bookmarks (73, before in the start page pulley):
        // everything waiting to be listened to. Countdown entry on top.
        PullDownMenu {
            // (259) Same order as the other pulleys: Bookmarks, Downloads
            // (shared item; the count is read when the menu opens, 218),
            // Search; "Clear playlist" far at the top. (314) "Play playlist"
            // removed (▶ in the rows, "Now playing" and the player bar)
            id: playlistMenu
            onActiveChanged: if (active) playlistDownloads.refresh()
            // (490) Selection mode: only the quick selections
            MenuItem {
                visible: page.selectMode
                text: qsTr("Invert selection")
                onClicked: selection.invert()
            }
            MenuItem {
                visible: page.selectMode
                text: qsTr("Select all")
                onClicked: selection.selectAll()
            }
            // (482) Also here: the playlist may be the start page
            MenuItem {
                visible: !page.selectMode
                text: qsTr("Settings")
                onClicked: pageStack.push(Qt.resolvedUrl("SettingsPage.qml"))
            }
            MenuItem {
                visible: queue.count > 0 && !page.selectMode
                text: page.isPlaylist ? qsTr("Clear playlist") : qsTr("Clear list")
                onClicked: {
                    var listId = page.listId
                    remorse.run(appWindow.player.playing && core.queueList(appWindow.player.episodeId) === listId
                                    ? (listId === 0 ? qsTr("Clearing playlist, the playing episode goes on")
                                                    : qsTr("Clearing list, the playing episode goes on"))
                                    : (listId === 0 ? qsTr("Clearing playlist") : qsTr("Clearing list")),
                                    function() { core.queueClear(listId) }, undefined, "clear " + listId)
                }
            }
            // (475) The page to order, rename and delete the lists and (476) for their rules
            MenuItem {
                visible: page.lists.length > 0 && !page.selectMode
                text: qsTr("Manage lists …")
                onClicked: pageStack.push(Qt.resolvedUrl("ListsPage.qml"))
            }
            // (445) One entry for favorites and bookmarks
            SavedMenuItem { visible: !page.selectMode && core.favoriteCount + core.bookmarkCount > 0 }
            DownloadsMenuItem {
                id: playlistDownloads
                visible: !page.selectMode && core.podcastCount > 0 && !appWindow.downloadsRingOn
            }
            // (490)
            MenuItem {
                visible: queue.count > 1 && !page.selectMode
                text: qsTr("Select …")
                onDelayedClick: page.startSelect([])
            }
            // Search on the device (86)
            MenuItem {
                visible: core.podcastCount > 0 && !page.selectMode
                text: qsTr("Search my podcasts")
                onClicked: pageStack.push(Qt.resolvedUrl("LocalSearchPage.qml"))
            }
        }

        delegate: EpisodeDelegate {
            inPlaylist: true
            playlistContext: true
            dragHandle: !page.selectMode
            // (490)
            listSelect: true
            selectMode: page.selectMode
            selected: page.selectMode && selection.selected[model.episodeId] === true
            onSelectStart: page.startSelect([model.episodeId])
            onSelectToggled: selection.toggle(model.episodeId)
            onSelectRange: selection.range(model.episodeId)
            // (259) An opening menu ends "keep the top" (else the list is
            // pulled back up and the menu runs behind the player bar)
            onMenuOpenChanged: if (menuOpen) list._keepTop = false
            dragged: page.dragIndex === index
            onDragStarted: page.startDrag(index, viewY)
            onDragMoved: page.moveDraggedTo(viewY)
            onDragEnded: page.finishDrag()
        }

        footer: Column {
            width: list.width
            // For the drag code: where the removal area is
            property alias removeZone: removeZone

            // Space below the last episode: its drag handle must not sit at
            // the bottom screen edge, where a swipe starts the system
            // gesture. While an episode is dragged, the area to drop it for
            // removal.
            Item {
                id: removeZone
                width: parent.width
                // (191) Half as high at rest (the gap to Continue listening
                // looked empty), full while an episode is dragged
                height: queue.count > 0 ? (page.dragIndex >= 0 ? Theme.itemSizeLarge : Theme.itemSizeLarge / 2) : 0

                Rectangle {
                    anchors.fill: parent
                    anchors.margins: Theme.paddingMedium
                    radius: Theme.paddingMedium
                    visible: page.dragIndex >= 0
                    color: page.overRemoveZone ? Theme.rgba(Theme.errorColor, 0.35)
                                               : Theme.rgba(Theme.highlightBackgroundColor, 0.15)
                    border.width: Math.max(1, Theme.paddingSmall / 3)
                    border.color: page.overRemoveZone ? Theme.errorColor : Theme.rgba(Theme.highlightColor, 0.5)

                    Row {
                        anchors.centerIn: parent
                        spacing: Theme.paddingMedium
                        Image {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Theme.iconSizeMedium
                            height: width
                            sourceSize.width: width
                            sourceSize.height: height
                            source: "image://theme/icon-m-delete?" + (page.overRemoveZone ? Theme.primaryColor : Theme.highlightColor)
                        }
                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Release here to remove")
                            font.pixelSize: Theme.fontSizeSmall
                            color: page.overRemoveZone ? Theme.primaryColor : Theme.highlightColor
                        }
                    }
                }
            }

            // --- Continue listening (collapsible, below the playlist since 24) ---
            BackgroundItem {
                id: continueHeader
                visible: page.isPlaylist && continuing.count > 0
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: page.toggleContinue()

                Image {
                    id: arrow
                    anchors {
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    width: Theme.iconSizeSmall
                    height: width
                    sourceSize.width: width
                    sourceSize.height: height
                    source: "image://theme/icon-m-down?" + Theme.highlightColor
                    rotation: page.continueExpanded ? 180 : 0
                    Behavior on rotation { NumberAnimation { duration: 150 } }
                }
                Label {
                    anchors {
                        right: arrow.left
                        rightMargin: Theme.paddingMedium
                        verticalCenter: parent.verticalCenter
                    }
                    text: qsTr("Continue listening (%1)").arg(page.continueTotal)
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                }
            }

            Repeater {
                model: continuing
                delegate: EpisodeDelegate {
                    // The extra row only tells that there are more
                    id: continueRow
                    enabled: !page.selectMode
                    opacity: enabled ? 1.0 : Theme.opacityLow
                    visible: page.isPlaylist && page.continueExpanded && index < page.collapsedRows
                    width: list.width
                    onMenuOpenChanged: if (menuOpen) { list._keepTop = false; page.revealRow(continueRow) }
                }
            }

            BackgroundItem {
                visible: page.isPlaylist && page.continueExpanded && continuing.count > page.collapsedRows
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: pageStack.push(Qt.resolvedUrl("ContinueListeningPage.qml"))
                Label {
                    anchors {
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    text: qsTr("Show all")
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: parent.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                }
            }

            // (431, forum) Nothing waits but "Recently finished" has rows: the
            // message is a short line above them, not the centered
            // placeholder lying over the opened rows
            Column {
                visible: page.isPlaylist && queue.count === 0 && nowPlaying.count === 0 && continuing.count === 0 && recent.count > 0
                width: parent.width
                spacing: Theme.paddingSmall
                Item { width: 1; height: Theme.paddingLarge }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.highlightColor
                    text: qsTr("The playlist is empty")
                }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                    text: qsTr("Add episodes with \"Play next\" or \"Add to end of playlist\" in their menu")
                }
                Item { width: 1; height: Theme.paddingLarge }
            }

            // --- Recently heard (188, collapsible, below Continue listening) ---
            BackgroundItem {
                visible: page.isPlaylist && recent.count > 0
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: page.toggleRecent()

                Image {
                    id: recentArrow
                    anchors {
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    width: Theme.iconSizeSmall
                    height: width
                    sourceSize.width: width
                    sourceSize.height: height
                    source: "image://theme/icon-m-down?" + Theme.highlightColor
                    rotation: page.recentExpanded ? 180 : 0
                    Behavior on rotation { NumberAnimation { duration: 150 } }
                }
                Label {
                    anchors {
                        right: recentArrow.left
                        rightMargin: Theme.paddingMedium
                        verticalCenter: parent.verticalCenter
                    }
                    text: qsTr("Recently finished (%1)").arg(recent.count)
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                }
            }

            Repeater {
                model: recent
                delegate: EpisodeDelegate {
                    id: recentRow
                    enabled: !page.selectMode
                    opacity: enabled ? 1.0 : Theme.opacityLow
                    visible: page.isPlaylist && page.recentExpanded
                    width: list.width
                    onMenuOpenChanged: if (menuOpen) { list._keepTop = false; page.revealRow(recentRow) }
                }
            }

            // Room below the last row
            Item { width: 1; height: Theme.paddingLarge }
        }

        ViewPlaceholder {
            enabled: page.isPlaylist && queue.count === 0 && nowPlaying.count === 0
                     && continuing.count === 0 && recent.count === 0
            text: qsTr("The playlist is empty")
            hintText: qsTr("Add episodes with \"Play next\" or \"Add to end of playlist\" in their menu")
        }

        VerticalScrollDecorator {}
    }

    // (490) Above the player bar, as on the Downloads page
    SelectionBar {
        id: selectBar
        visible: page.selectMode
        anchors {
            bottom: parent.bottom
            bottomMargin: appWindow.playerBarHeight
            left: parent.left
            right: parent.right
            rightMargin: appWindow.playerPanelWidth
        }
        count: selection.count
        actionText: qsTr("Remove %1").arg(selection.count)
        destructive: true
        // Moving needs somewhere to go: with own lists
        secondText: core.listCount > 0 ? qsTr("Move %1").arg(selection.count) : ""
        onTriggered: page.removeSelected()
        onSecondTriggered: page.moveSelected()
        onCancelled: page.endSelect()
    }
}
