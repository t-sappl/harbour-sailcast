// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import harbour.sailcast 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// Downloads: running and waiting ones on top (progress, cancel), below all
// downloaded episodes (delete in the context menu). The
// header shows the number of files and the space they take; (274) the
// order is chosen on a line above the list (default: last downloaded) and a
// filter in the pulley shows a search field. Files in the
// archive folder are listed too but are only deleted with the archive.
Page {
    id: page
    objectName: "downloadsPage"

    // (301) True as the last page of the ring (setting "ui.downloadsRing"):
    // the page then exists once for the whole session
    property bool ringMember: false

    property var active: core.activeDownloads()
    // (431) Only the first rows of the running and waiting downloads are rows
    // of their own (the archive of a podcast queues all its episodes: ~100
    // delegates made again at every change froze the app); the rest is one line
    readonly property int activeShownMax: 6
    readonly property var activeShown: active.length > activeShownMax ? active.slice(0, activeShownMax) : active
    readonly property int activeMore: active.length - activeShown.length
    // (324, code review) Calculated in refresh() only - and only while the
    // page is shown (in the ring it lives the whole session; every
    // dataChanged read all downloads with their file sizes)
    property var stats: ({})
    property bool _activatedOnce: false
    // (397) Size of the kept and archived part: with a filter of the shown rows
    readonly property real archivedBytes: {
        downloaded.count     // renewed when the list changes
        return searching && searchText.length > 0 ? downloaded.bytesOf(downloaded.archivedEpisodeIds())
                                                  : (stats.archivedBytes || 0)
    }
    property bool _statsStale: false
    // (397) The kept and archived downloads are real rows at the end of the
    // list (section "archived"), no longer a footer: the list did not
    // reliably reach a footer that grew afterwards (jump and scrolling
    // stopped short, footer patched in 279-324). Neither part folds (285);
    // a line above the list jumps to "Kept and archived".

    // (274) Order of the downloaded episodes ("downloads.sort": 0 last
    // downloaded - the default, 1 newest episode, 2 oldest episode, 3 by
    // podcast) and a filter (pulley "Filter" shows the search field)
    property int sortMode: parseInt(core.setting("downloads.sort", "0"))
    property bool searching: false
    property string searchText: ""
    // (280) Two forms: whole in the menu, small after "Sorted:" on the line
    function sortName(mode) {
        return mode === 1 ? qsTr("newest episode first")
             : mode === 2 ? qsTr("oldest episode first")
             : mode === 3 ? qsTr("by podcast")
             : mode === 5 ? qsTr("largest first")
             : mode === 6 ? qsTr("by storage location")
             : qsTr("last downloaded first")
    }

    // (313) Selection mode: marked episode ids (object id -> true, replaced
    // as a whole so the rows see the change), the anchor of the range long
    // press is an id too and is dropped when the order changes (Gemini)
    property bool selectMode: false
    property var selected: ({})
    property int selectedCount: 0
    property real selectedBytes: 0
    property int anchorId: -1
    onSortModeChanged: anchorId = -1

    // (314) The episode in the player cannot be deleted: never marked, so
    // the number and the size in the bar are what goes (Gemini)
    function applySelection(map) {
        var ids = []
        var playing = appWindow.player.episodeId
        if (map[playing] === true) delete map[playing]
        for (var k in map) {
            if (map[k] === true) ids.push(parseInt(k, 10))
        }
        selected = map
        selectedCount = ids.length
        selectedBytes = downloaded.bytesOf(ids)
    }
    // (345, review UI 13) A marked episode that becomes the one playing (the
    // playlist moved on) leaves the selection - it cannot be deleted
    Connections {
        target: appWindow.player
        onEpisodeIdChanged: {
            if (page.anchorId === appWindow.player.episodeId) page.anchorId = -1
            if (page.selectMode && page.selected[appWindow.player.episodeId] === true) page.applySelection(page.copySelection())
        }
    }
    function selectedIds() {
        var ids = []
        for (var k in selected) {
            if (selected[k] === true) ids.push(parseInt(k, 10))
        }
        return ids
    }
    function copySelection() {
        var map = {}
        for (var k in selected) {
            if (selected[k] === true) map[k] = true
        }
        return map
    }
    function startSelect(ids) {
        var map = {}
        for (var i = 0; i < ids.length; i++) map[ids[i]] = true
        anchorId = ids.length === 1 ? ids[0] : -1
        selectMode = true
        list._keepTop = false
        appWindow.collapsePlayerBar()
        applySelection(map)
        hintRange()
    }
    function toggleSelect(id) {
        if (id === appWindow.player.episodeId) return
        var map = copySelection()
        if (map[id] === true) {
            delete map[id]
            // (345, review UI 13) The anchor of a range only on a marked row
            if (anchorId === id) anchorId = -1
        } else {
            map[id] = true
            anchorId = id
        }
        applySelection(map)
        hintRange()
    }
    // (314) Once: how the range works (after the first mark)
    function hintRange() {
        if (selectedCount > 0) {
            appWindow.showHint("selectRange", qsTr("Press and hold another episode to mark all episodes in between"), page, true)
        }
    }
    // From the last tapped row to this one (all marked); without an anchor
    // only this row
    function rangeSelect(id) {
        var map = copySelection()
        var ids = anchorId >= 0 ? downloaded.episodeIdsBetween(anchorId, id) : []
        if (ids.length === 0) ids = [id]
        for (var i = 0; i < ids.length; i++) map[ids[i]] = true
        anchorId = id
        applySelection(map)
    }
    function selectList(ids) {
        var map = {}
        for (var i = 0; i < ids.length; i++) map[ids[i]] = true
        anchorId = -1
        applySelection(map)
    }
    function invertSelection() {
        var all = downloaded.allEpisodeIds()
        var map = {}
        for (var i = 0; i < all.length; i++) {
            if (selected[all[i]] !== true) map[all[i]] = true
        }
        anchorId = -1
        applySelection(map)
    }
    function endSelect() {
        selectMode = false
        anchorId = -1
        applySelection({})
    }
    function deleteSelected() {
        // (321, code review) Only what is in the list now (a mark left over
        // from an earlier search or filter stays out)
        var visible = {}
        var all = downloaded.allEpisodeIds()
        for (var v = 0; v < all.length; v++) visible[all[v]] = true
        var ids = []
        var marked = selectedIds()
        for (var m = 0; m < marked.length; m++) {
            if (visible[marked[m]] === true) ids.push(marked[m])
        }
        if (ids.length === 0) return
        var queued = 0
        for (var i = 0; i < ids.length; i++) {
            if (core.isQueued(ids[i])) queued++
        }
        var text = qsTr("Deleting %n downloads", "", ids.length) + " · "
                + TimeFormat.size(selectedBytes, qsTr("%1 MB"), qsTr("%1 GB"))
        if (queued > 0) text += " · " + qsTr("%n in the playlist", "", queued)
        endSelect()
        page.remorseBusy = true
        remorse.execute(text, function() { core.deleteDownloads(ids) })
    }

    // (314) Short names for the line above the list
    function sortShort(mode) {
        return mode === 1 ? qsTr("Newest")
             : mode === 2 ? qsTr("Oldest")
             : mode === 3 ? qsTr("By podcast")
             : mode === 5 ? qsTr("Largest")
             : mode === 6 ? qsTr("By location")
             : qsTr("Last downloaded")
    }

    // (431) Top = the top edge of the header item (as on the start page)
    function scrollToTop() {
        if (list.headerItem) {
            list.contentY = list.headerItem.y
        } else {
            list.positionViewAtBeginning()
        }
    }

    function refresh() {
        // (374) Files moved or deleted outside the app are no downloads any more
        core.reconcileDownloads()
        active = core.activeDownloads()
        stats = core.downloadStats()
        cardNotices = core.cardNotices()
        vanished = core.vanishedNotices()
        missingCardCount = core.episodesOnMissingCard()
        newCardPending = core.cardDecisionPending()
        _statsStale = false
    }
    // (392) Entries removed because their files are gone (phone, Music folder)
    property var vanished: []
    // (392) A different memory card is inserted: card downloads are paused
    property bool newCardPending: false
    // (388) Podcasts whose files are no longer on the memory card
    property var cardNotices: []
    // (391) Downloads on a memory card that is not there
    property int missingCardCount: 0
    Component.onCompleted: refresh()

    // (282) The order is chosen on its own page
    // (314) Leaving the page ends the selection (no half selection left in
    // the ring, the player bar is back on the other pages)
    onStatusChanged: if (status === PageStatus.Inactive && selectMode) {
        endSelect()
    } else if (status === PageStatus.Active) {
        sortMode = parseInt(core.setting("downloads.sort", "0"))
        // (301) A page that stays alive in the ring: current numbers on arrival
        // (324) not on the first arrival (onCompleted has just calculated),
        // unless something changed since
        if (_activatedOnce || _statsStale) refresh()
        _activatedOnce = true
    } else if (status === PageStatus.Activating) {
        // (433, review) The running rows of now while the page slides in (the
        // rest in refresh() when it is shown)
        if (_statsStale) active = core.activeDownloads()
        // (431) The page in the ring is not kept at the top while it is hidden
        if (list._keepTop) page.scrollToTop()
    }

    Connections {
        target: core
        onCardNoticesChanged: page.cardNotices = core.cardNotices()
        onRemovableCardsChanged: {
            page.missingCardCount = core.episodesOnMissingCard()
            page.newCardPending = core.cardDecisionPending()
        }
        onSettingsChanged: page.newCardPending = core.cardDecisionPending()
        onVanishedChanged: page.vanished = core.vanishedNotices()
        onDownloadsChanged: {
            // (431) Only while the page is shown: the ring page lives the whole
            // session and made its rows again at every change (refresh() on arrival)
            if (page.status === PageStatus.Active) {
                page.active = core.activeDownloads()
                page.stats = core.downloadStats()
            } else {
                page._statsStale = true
            }
        }
        onDataSettled: {
            if (page.status === PageStatus.Active) {
                page.stats = core.downloadStats()
                page.missingCardCount = core.episodesOnMissingCard()    // (391, review)
            }
            else page._statsStale = true
        }
    }

    // (398i) The delegate sees the model's roles first: the role "downloaded"
    // (true) hides this id there ("Property 'placeCount' of object true is
    // not a function"). The rows reach the model through the page.
    readonly property var downloadsModel: downloaded
    EpisodeListModel {
        id: downloaded
        // (397) Active downloads, then the kept and archived ones (role
        // "archivedRow", section "archived"); activeCount/archivedCount apart.
        // The selection helpers (allEpisodeIds …) leave the archived ones out.
        filter: EpisodeListModel.DownloadsPage
        sortMode: page.sortMode
        search: page.searching ? page.searchText : ""
        // (313) Rows gone (deleted elsewhere, filter): marks of rows no longer
        // in the list are dropped, an empty list ends the mode
        onCountChanged: {
            if (!page.selectMode) return
            if (activeCount === 0) { page.endSelect(); return }
            var all = allEpisodeIds()
            var map = {}
            for (var i = 0; i < all.length; i++) {
                if (page.selected[all[i]] === true) map[all[i]] = true
            }
            page.applySelection(map)
        }
    }

    // (319) True while a countdown runs: a second tap on the tile would
    // trigger the waiting action at once (no more "Tap to undo")
    property bool remorseBusy: false
    // (426) With a memory card set up (chosen, or downloads on one) the texts say "on the phone"
    readonly property bool withCard: (stats.cardState || "none") !== "none" || (stats.onCard || 0) > 0
    RemorsePopup {
        id: remorse
        onTriggered: page.remorseBusy = false
        onCanceled: page.remorseBusy = false
    }

    // (313) Selection mode: number and size of the marked files, cancel and
    // delete - fixed below the list so "Delete" stays in reach while scrolling
    Rectangle {
        id: selectBar
        visible: page.selectMode
        // (314) At the bottom, above the player bar: in reach of the thumb
        // (at the top it sat under the status glow, out of reach)
        anchors {
            bottom: parent.bottom
            bottomMargin: appWindow.playerBarHeight
            left: parent.left
            right: parent.right
            rightMargin: appWindow.playerPanelWidth
        }
        // (425) The bar grows when its buttons wrap (French, largest font)
        height: visible ? Math.max(Theme.itemSizeLarge, selectButtons.height + 2 * Theme.paddingSmall) : 0
        color: Theme.rgba(Theme.highlightBackgroundColor, 0.2)
        z: 2

        Label {
            anchors {
                left: parent.left
                leftMargin: Theme.horizontalPageMargin
                right: selectButtons.left
                rightMargin: Theme.paddingMedium
                verticalCenter: parent.verticalCenter
            }
            truncationMode: TruncationMode.Fade
            font.pixelSize: Theme.fontSizeSmall
            color: Theme.highlightColor
            text: qsTr("%n selected", "", page.selectedCount)
                  + (page.selectedCount > 0 ? " · " + TimeFormat.size(page.selectedBytes, qsTr("%1 MB"), qsTr("%1 GB")) : "")
        }
        // A Flow (ActionPill measures itself against it), filled from the right
        Flow {
            id: selectButtons
            anchors {
                right: parent.right
                rightMargin: Theme.horizontalPageMargin
                verticalCenter: parent.verticalCenter
            }
            width: Math.round(parent.width * 0.5)
            layoutDirection: Qt.RightToLeft
            spacing: Theme.paddingMedium
            ActionPill {
                kind: "destructive"
                enabled: page.selectedCount > 0
                text: qsTr("Delete")
                onClicked: page.deleteSelected()
            }
            ActionPill {
                text: qsTr("Cancel")
                onClicked: page.endSelect()
            }
        }
    }

    SilicaListView {
        id: list
        // Opens at the top with the page header (66, 83): no current item
        // (ListView keeps item 0 in view while the header grows), and the
        // top is kept until the user moves the list
        currentIndex: -1
        property bool _keepTop: true
        onMovementStarted: _keepTop = false
        // (431) Not positionViewAtBeginning(): with a header taller than the
        // screen it threw away all delegates and filled the list again, and the
        // changed estimated height called it again (freeze while archiving a
        // podcast); contentY moves the view only. Hidden pages are left alone.
        onContentHeightChanged: if (_keepTop && page.status !== PageStatus.Inactive) page.scrollToTop()
        onOriginYChanged: if (_keepTop && page.status !== PageStatus.Inactive) page.scrollToTop()
        Component.onCompleted: positionViewAtBeginning()
        anchors.fill: parent
        anchors.bottomMargin: appWindow.playerBarHeight + selectBar.height
        anchors.rightMargin: appWindow.playerPanelWidth
        clip: true
        model: downloaded
        cacheBuffer: height

        // (393) Sorted by location: one section per place (card, phone,
        // Music folder) with number and size; not in the other orders.
        // (397) The kept and archived rows: section "archived" (the active
        // rows have none outside "by location")
        // (398i, Thomas 26 Nov, two screenshots) The headers are no longer a
        // section.delegate: Qt 5.6 reuses those items for the next section and
        // does not take over their new height (gap under "Music folder",
        // "Kept and archived" text lying over the first rows). The first row
        // of a section carries its header itself (ListView.previousSection).
        section.property: "section"
        section.criteria: ViewSection.FullString

        PullDownMenu {
            // (313) Selection mode: only the quick selections
            MenuItem {
                visible: page.selectMode
                text: qsTr("Invert selection")
                onClicked: page.invertSelection()
            }
            MenuItem {
                visible: page.selectMode
                text: qsTr("Select all not in the playlist")
                onClicked: page.selectList(downloaded.episodeIdsNotQueued())
            }
            MenuItem {
                visible: page.selectMode
                text: qsTr("Select all")
                onClicked: page.selectList(downloaded.allEpisodeIds())
            }
            // (264, Thomas 6 Nov: no way from here to the download settings)
            // Navigation first, as "Settings" on the other pages
            MenuItem {
                visible: !page.selectMode
                text: qsTr("Download settings")
                onClicked: pageStack.push(Qt.resolvedUrl("SettingsDownloadsPage.qml"))
            }
            // (398h, Thomas 26 Nov) The page was only reachable by the free-space
            // tile and in the settings; the title is the page's own
            MenuItem {
                visible: !page.selectMode
                text: qsTr("Where are my podcasts?")
                onClicked: pageStack.push(Qt.resolvedUrl("StoragePage.qml"))
            }
            // (274) Not a text field in the pulley (the menu closes when the
            // keyboard comes up): the search field in the list header
            MenuItem {
                visible: (page.stats.count || 0) > 1 && !page.selectMode
                text: page.searching ? qsTr("Hide search") : qsTr("Search downloads")
                onClicked: page.searching = !page.searching
            }
            // (274) The unplayed episodes of several podcasts at once
            MenuItem {
                visible: !page.selectMode
                text: qsTr("Download unplayed …")
                onClicked: pageStack.push(Qt.resolvedUrl("DownloadUnplayedDialog.qml"))
            }
            // (313) Selection mode; (314) named after what it is for, at the
            // bottom (the usual reason to come here: make room). "Delete
            // played downloads" is the tile now.
            MenuItem {
                visible: downloaded.activeCount > 1 && !page.selectMode
                text: qsTr("Delete several …")
                onClicked: page.startSelect([])
            }
            // (314) Only while downloads run - then it is the emergency
            // brake, so the last entry (Gemini 14 Nov)
            MenuItem {
                visible: page.active.length > 0 && !page.selectMode
                text: qsTr("Cancel all downloads")
                onClicked: {
                    page.remorseBusy = true
                    remorse.execute(qsTr("Cancelling downloads"), function() { core.cancelAllDownloads() })
                }
            }
            // (303) "Add unplayed to the playlist" removed (decision 11 Nov)
        }

        header: Column {
            width: list.width

            PageHeader {
                title: qsTr("Downloads")
            }

            RingNeighbours { kind: "downloads"; ringMember: page.ringMember }

            // (190) Tiles instead of the header line: files, space used,
            // played (what "Delete played downloads" frees), free space
            StatTiles {
                visible: (page.stats.count || 0) > 0 || (page.stats.free !== undefined && page.stats.free >= 0)
                // Three tiles, one row: number and size together
                tiles: {
                    // (415, Thomas 4 Dec) With a memory card set up (chosen, or
                    // downloads on one) the tile says it counts the phone only:
                    // the tap deletes the played ones on the phone, the ones on
                    // the card have their own button below. Without a card the
                    // old words stay.
                    var withCard = page.withCard
                    var list = [
                        { value: (page.stats.count || 0) + " · " + TimeFormat.size(page.stats.bytes || 0, qsTr("%1 MB"), qsTr("%1 GB")),
                          label: qsTr("total incl. kept") },
                        // (314) Tap deletes them (the red button and the pulley
                        // entry are gone); not in the selection mode
                        { value: (page.stats.played || 0) > 0
                                 ? (page.stats.played + " · " + TimeFormat.size(page.stats.playedBytes || 0, qsTr("%1 MB"), qsTr("%1 GB")))
                                 : "–",
                          // (426) Info only: both delete actions are pills of the
                          // same kind below (the one on the card was a pill, the one
                          // on the phone a tile)
                          label: withCard ? qsTr("already played on the phone") : qsTr("already played") }
                    ]
                    if ((page.stats.free !== undefined && page.stats.free >= 0)) {
                        // (398, decided 25 Nov) Labelled lines "Phone 185 GB" /
                        // "Card 6.9 GB" (from 10 GB whole numbers); without a
                        // known card one line. Special card states as text in
                        // line 2 in the warning colour. A tap opens "Where are
                        // my podcasts?"
                        var phoneFree = qsTr("Phone %1").arg(TimeFormat.sizeShort(page.stats.free, qsTr("%1 MB"), qsTr("%1 GB")))
                        var cardState = page.stats.cardState || "none"
                        var cardLine = ""
                        if (cardState === "ok") {
                            cardLine = qsTr("Card %1").arg(TimeFormat.sizeShort(page.stats.cardFree || 0, qsTr("%1 MB"), qsTr("%1 GB")))
                        } else if (cardState === "readOnly") {
                            cardLine = qsTr("Card read-only")
                        } else if (cardState === "notReady") {
                            cardLine = qsTr("Card not ready")
                        } else if (cardState === "other") {
                            cardLine = qsTr("Other card")
                        } else if (cardState !== "none") {
                            cardLine = qsTr("Card not inserted")
                        }
                        list.push({ value: phoneFree,
                                    second: cardLine,
                                    secondWarning: cardLine !== "" && cardState !== "ok",
                                    label: qsTr("free"),
                                    tappable: true,
                                    link: true,     // (398h) the link colour: this tile opens a page
                                    // (289) Below the reserve no download starts
                                    warning: (page.stats.reserve || 0) > 0 && page.stats.free < page.stats.reserve })
                    }
                    return list
                }
                // (319) Text with the number and size, like in the selection
                // mode; no second tap while the countdown runs
                onTileClicked: {
                    // (393) The free-space tile with the card: where the podcasts are
                    if (index === 2) {
                        pageStack.push(Qt.resolvedUrl("StoragePage.qml"))
                        return
                    }
                }
            }
            // (398) The two "Of the 75: …" lines are gone (the storage page says it)
            Item { width: 1; height: Theme.paddingSmall }

            // (426) The played ones on the phone: a pill like the one for the card
            ActionPill {
                visible: (page.stats.played || 0) > 0 && !page.selectMode
                kind: "destructive"
                x: Theme.horizontalPageMargin
                text: (page.withCard ? qsTr("Delete played on the phone") : qsTr("Delete played")) + " · " + page.stats.played + " · "
                      + TimeFormat.size(page.stats.playedBytes || 0, qsTr("%1 MB"), qsTr("%1 GB"))
                onClicked: {
                    if (page.remorseBusy) return
                    page.remorseBusy = true
                    remorse.execute(qsTr("Deleting %n played downloads", "", page.stats.played || 0) + " · "
                                    + TimeFormat.size(page.stats.playedBytes || 0, qsTr("%1 MB"), qsTr("%1 GB")),
                                    function() { core.cleanupDownloads(0) })
                }
            }

            // (388, SD step 4) The played ones on the memory card are deleted
            // only on request (never by themselves there), apart from the tile
            ActionPill {
                visible: (page.stats.cardPlayed || 0) > 0 && !page.selectMode
                kind: "destructive"
                x: Theme.horizontalPageMargin
                text: qsTr("Delete played on the memory card") + " · " + page.stats.cardPlayed + " · "
                      + TimeFormat.size(page.stats.cardPlayedBytes || 0, qsTr("%1 MB"), qsTr("%1 GB"))
                onClicked: {
                    if (page.remorseBusy) return
                    page.remorseBusy = true
                    remorse.execute(qsTr("Deleting %n played downloads on the memory card", "", page.stats.cardPlayed || 0) + " · "
                                    + TimeFormat.size(page.stats.cardPlayedBytes || 0, qsTr("%1 MB"), qsTr("%1 GB")),
                                    function() { core.deleteCardPlayed() })
                }
            }

            // (391, Thomas 24 Nov) The card with downloads on it is not there: symbol
            // and words, so played downloads that stay do not look like a fault
            Row {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                visible: page.missingCardCount > 0
                height: visible ? implicitHeight + Theme.paddingMedium : 0
                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    source: "image://theme/icon-m-sd-card?" + Theme.highlightColor
                    width: Theme.iconSizeSmall
                    height: width
                    sourceSize.width: width
                    sourceSize.height: height
                }
                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    source: "image://theme/icon-s-blocked?" + Theme.highlightColor
                    width: Theme.iconSizeExtraSmall
                    height: width
                    sourceSize.width: width
                    sourceSize.height: height
                }
                Label {
                    width: parent.width - Theme.iconSizeSmall - Theme.iconSizeExtraSmall - 2 * Theme.paddingSmall
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("Memory card not available · %n episodes on it", "", page.missingCardCount)
                }
            }

            // (392) A different memory card: card downloads wait for a decision
            Column {
                visible: page.newCardPending
                width: parent.width
                spacing: Theme.paddingSmall
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("Different memory card inserted – card downloads paused")
                }
                ActionPill {
                    x: Theme.horizontalPageMargin
                    text: qsTr("Decide")
                    onClicked: appWindow.openNewCardDialog()
                }
                Item { width: 1; height: Theme.paddingSmall }
            }

            // (392) Files gone on the phone or in the Music folder
            Repeater {
                model: page.vanished
                delegate: VanishedNotice {
                    podcastId: modelData.podcastId
                    title: modelData.title
                    removed: modelData.removed
                    onRescanClicked: core.rescanFolder(podcastId)
                    onDismissClicked: core.dismissVanished(podcastId)
                }
            }

            // (388, SD step 4) Files are no longer on the card although it is there
            Repeater {
                model: page.cardNotices
                delegate: CardMissingNotice {
                    podcastId: modelData.podcastId
                    title: modelData.title
                    missing: modelData.missing
                    total: modelData.total
                    folderMissing: modelData.folderMissing
                    onRescanClicked: core.rescanCardEntries(podcastId)
                    onRemoveClicked: {
                        if (page.remorseBusy) return
                        page.remorseBusy = true
                        // (review) The list is made again while the countdown runs
                        // (this delegate is gone then): the id is taken now
                        var id = podcastId
                        remorse.execute(qsTr("Removing %n entries", "", missing),
                                        function() { core.removeMissingCardEntries(id) })
                    }
                }
            }

            Item { width: 1; height: Theme.paddingMedium }

            SectionHeader {
                visible: page.active.length > 0
                text: qsTr("Running")
            }

            Repeater {
                id: activeRepeater
                model: page.activeShown

                delegate: ListItem {
                    id: activeRow
                    onMenuOpenChanged: if (menuOpen) list._keepTop = false
                    property int episodeId: modelData.episodeId
                    property real progress: modelData.progress
                    property bool running: modelData.running
                    // Only the bar of this row - no reload of the whole
                    // section. Here in the row: the Repeater is in the list
                    // header, its id is not visible to the page (39)
                    Connections {
                        target: core
                        onDownloadProgressChanged: {
                            if (episodeId === activeRow.episodeId) {
                                activeRow.progress = progress
                                activeRow.running = true
                            }
                        }
                    }
                    width: list.width
                    contentHeight: Theme.itemSizeLarge
                    onClicked: pageStack.push(Qt.resolvedUrl("EpisodePage.qml"), { episodeId: activeRow.episodeId })

                    menu: Component {
                        ContextMenu {
                            MenuItem {
                                text: qsTr("Cancel download")
                                onClicked: core.cancelDownload(activeRow.episodeId)
                            }
                            // (478) The same as in the pulley, also from here
                            MenuItem {
                                visible: page.active.length > 1
                                text: qsTr("Cancel all downloads")
                                onClicked: {
                                    page.remorseBusy = true
                                    remorse.execute(qsTr("Cancelling downloads"),
                                                    function() { core.cancelAllDownloads() })
                                }
                            }
                        }
                    }

                    CoverImage {
                        id: activeArt
                        x: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.itemSizeMedium
                        height: width
                        source: modelData.imageUrl
                        fallbackText: modelData.podcastTitle
                    }

                    Column {
                        anchors {
                            left: activeArt.right
                            leftMargin: Theme.paddingMedium
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        Label {
                            width: parent.width
                            text: modelData.title
                            truncationMode: TruncationMode.Fade
                            color: activeRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                        }
                        Label {
                            width: parent.width
                            text: activeRow.running
                                  ? modelData.podcastTitle + " · " + Math.round(activeRow.progress * 100) + " %"
                                  : modelData.podcastTitle + " · " + (modelData.noWifi ? qsTr("waiting for Wi-Fi")
                                                                                        : qsTr("waiting"))
                            truncationMode: TruncationMode.Fade
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: activeRow.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                        }
                        Item { width: 1; height: Theme.paddingSmall }
                        // Progress line as in the episode rows
                        Rectangle {
                            width: parent.width
                            height: Math.max(2, Math.round(Theme.paddingSmall / 2))
                            radius: height / 2
                            color: Theme.rgba(Theme.secondaryColor, 0.3)
                            Rectangle {
                                width: parent.width * Math.max(0, Math.min(1, activeRow.progress))
                                height: parent.height
                                radius: parent.radius
                                color: Theme.highlightColor
                            }
                        }
                    }
                }
            }

            // (431) The rest of a long queue (an archive run) as one line
            Label {
                visible: page.activeMore > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: visible ? implicitHeight + Theme.paddingMedium : 0
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("… and %n more waiting", "", page.activeMore)
            }

            // (274) Filter by episode or podcast title (as on the episode page)
            SearchField {
                visible: page.searching
                width: parent.width
                placeholderText: qsTr("Search downloads")
                inputMethodHints: Qt.ImhNoPredictiveText
                focus: page.searching
                onTextChanged: page.searchText = text
                onVisibleChanged: if (!visible) text = ""
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
            }

            // (285) Shortcut to "Kept and archived" at the end of the list
            // (397) not needed without active rows (the section follows directly)
            BackgroundItem {
                id: archivedLine
                visible: downloaded.archivedCount > 0 && downloaded.activeCount > 0
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: {
                    list._keepTop = false
                    // (397) Real rows: the list positions the first one (with
                    // its section header) itself
                    var first = downloaded.firstArchivedIndex()
                    if (first >= 0) {
                        list.positionViewAtIndex(first, ListView.Beginning)
                        // (399b, Thomas 26 Nov, screenshot) The row carries the
                        // section header (398i): some room above it, else its
                        // first line is cut at the top edge; (401b, screenshot
                        // 27 Nov 06:23: head at ~75 px, a bit too high) twice that
                        if (first > 0) {
                            list.contentY = list.contentY - 2 * Theme.paddingLarge
                        }
                    }
                }
                Label {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.horizontalPageMargin
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    // (425) Right aligned, but bounded on the left: a long French text is faded out, not pushed off the screen
                    horizontalAlignment: Text.AlignRight
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: archivedLine.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                    text: qsTr("Kept and archived: %1 · %2")
                          .arg(qsTr("%n episodes", "", downloaded.archivedCount))
                          .arg(TimeFormat.size(page.archivedBytes, qsTr("%1 MB"), qsTr("%1 GB"))) + " ›"
                }
            }

            // (314) One line: "Downloaded · 27 · 2.2 GB" on the left, the order
            // on the right ("⇅ Last downloaded ›", opens the sort page) - it
            // was a section header and a "Sorted: …" line of its own
            BackgroundItem {
                id: sortLine
                visible: downloaded.activeCount > 0 || (page.stats.count || 0) > 1
                width: parent.width
                // (323, blind test) Large font: the sorting no longer fits next
                // to "Downloaded · 26 · 2.0 GB" (it was cut off) - it goes below
                readonly property bool stacked: sortRow.visible
                    && downloadedLabel.implicitWidth + sortRow.width + 2 * Theme.horizontalPageMargin + Theme.paddingMedium > width
                height: stacked ? Theme.itemSizeSmall + Theme.itemSizeExtraSmall / 2 : Theme.itemSizeSmall
                enabled: (page.stats.count || 0) > 1
                onClicked: pageStack.push(Qt.resolvedUrl("SortDownloadsPage.qml"))
                Label {
                    id: downloadedLabel
                    anchors {
                        left: parent.left
                        leftMargin: Theme.horizontalPageMargin
                        right: sortLine.stacked ? parent.right : sortRow.left
                        rightMargin: sortLine.stacked ? Theme.horizontalPageMargin : Theme.paddingMedium
                    }
                    y: sortLine.stacked ? Theme.paddingSmall : (parent.height - height) / 2
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    // (333, code review) With a filter the size of the shown rows,
                    // not of all downloads
                    text: qsTr("Downloaded") + " · " + downloaded.activeCount + " · "
                          + TimeFormat.size(page.searching && page.searchText.length > 0
                                            ? downloaded.bytesOf(downloaded.allEpisodeIds())
                                            : Math.max(0, (page.stats.bytes || 0) - (page.stats.archivedBytes || 0)),
                                            qsTr("%1 MB"), qsTr("%1 GB"))
                }
                Row {
                    id: sortRow
                    visible: sortLine.enabled
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.horizontalPageMargin
                    y: sortLine.stacked ? parent.height - height - Theme.paddingSmall : (parent.height - height) / 2
                    spacing: Theme.paddingSmall / 2
                    SortArrows {
                        anchors.verticalCenter: parent.verticalCenter
                        tint: sortLine.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                    }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: sortLine.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                        text: page.sortShort(page.sortMode) + " ›"
                    }
                }
            }
        }

        // (259) An opening menu ends "keep the top" (see HomePage)
        delegate: Column {
            id: rowBlock
            width: list.width
            // (398i) The section of this row and whether it opens a new one
            readonly property string sec: ListView.section
            readonly property bool startsSection: sec !== "" && ListView.previousSection !== sec
            readonly property bool archivedSection: sec === "archived"

            SectionHeader {
                visible: rowBlock.startsSection && !rowBlock.archivedSection
                text: {
                    page.downloadsModel.count     // renewed when the list changes
                    page.downloadsModel.placeRevision
                    var name = rowBlock.sec === "card" ? qsTr("Memory card")
                             : rowBlock.sec === "music" ? qsTr("Music folder") : qsTr("Phone")
                    return name + " · " + page.downloadsModel.placeCount(rowBlock.sec) + " · "
                           + TimeFormat.size(page.downloadsModel.placeBytes(rowBlock.sec), qsTr("%1 MB"), qsTr("%1 GB"))
                }
            }
            // (275) Downloads of ended-and-archived podcasts and files kept
            // with "Save in Music": not touched by "Delete played downloads"
            // and not in its tile
            FoldHeader {
                visible: rowBlock.startsSection && rowBlock.archivedSection
                title: qsTr("Kept and archived")
                subtitle: qsTr("%1 · %2")
                        .arg(qsTr("%n episodes", "", page.downloadsModel.archivedCount))
                        .arg(TimeFormat.size(page.archivedBytes, qsTr("%1 MB"), qsTr("%1 GB")))
                foldable: false
            }
            Label {
                visible: rowBlock.startsSection && rowBlock.archivedSection
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: implicitHeight + Theme.paddingMedium
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Ended podcasts, kept episodes and copied archives – also their files that are still on the phone. \"Delete played\" leaves them alone.")
            }
            // (287) Way to the settings of the archive
            BackgroundItem {
                id: archiveSettingsLine
                visible: rowBlock.startsSection && rowBlock.archivedSection
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: pageStack.push(Qt.resolvedUrl("SettingsDownloadsPage.qml"), { toArchive: true })
                Label {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: archiveSettingsLine.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                    text: qsTr("Archive settings") + " ›"
                }
            }

            EpisodeDelegate {
                width: parent.width
                showFileSize: true
                showDownloadIcon: false
                alwaysStorageIcon: true     // (393)
                // (398b, Thomas 25 Nov) "By location": the section names the place
                showStorageMark: page.sortMode !== 6
                onMenuOpenChanged: if (menuOpen) list._keepTop = false
                // (397) Kept and archived rows: the normal menu without "Delete
                // several …" (the selection would not delete them); in the
                // selection mode dimmed, not markable, no tap, no menu
                readonly property bool archivedPart: model.archivedRow === true
                enabled: !(page.selectMode && archivedPart)
                opacity: enabled ? 1.0 : Theme.opacityLow
                // (313) Selection mode
                selectable: !archivedPart
                selectMode: page.selectMode && !archivedPart
                selected: page.selectMode && page.selected[model.episodeId] === true
                onSelectStart: page.startSelect([model.episodeId])
                onSelectPodcast: page.startSelect(page.downloadsModel.episodeIdsOfPodcast(model.podcastId))
                onSelectToggled: page.toggleSelect(model.episodeId)
                onSelectRange: page.rangeSelect(model.episodeId)
            }
        }

        // (397, review) Some air below the last row - a fixed height, nothing
        // that grows later (the old footer's problem)
        footer: Item { width: 1; height: Theme.paddingLarge }

        ViewPlaceholder {
            enabled: downloaded.count === 0 && page.active.length === 0
            text: page.searching && page.searchText.length > 0 ? qsTr("No matches") : qsTr("No downloads")
            hintText: page.searching && page.searchText.length > 0 ? ""
                      : qsTr("Download episodes from their menu or page")
        }

        VerticalScrollDecorator {}
    }
}
