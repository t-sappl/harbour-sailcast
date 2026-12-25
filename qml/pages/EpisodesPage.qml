// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../TimeFormat.js" as TimeFormat
import harbour.sailcast 1.0
import "../"

// The episodes of one podcast, newest first, with the podcast's cover and
// description at the top. "Only unplayed" is remembered.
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
                page.unavailableCount = core.missingCardEpisodes(page.podcastId)
                appWindow.timed("EpisodesPage (back)", function() { page.podcast = core.podcast(page.podcastId) })
            }
        }
    }
    objectName: "episodesPage"
    property int podcastId: -1
    property var podcast: core.podcast(podcastId)

    function openSimilar() {
        pageStack.push(Qt.resolvedUrl("SimilarPage.qml"), {
                           feedUrl: page.podcast.url || "",
                           podcastTitle: page.podcast.feedTitle || page.podcast.title || "",
                           podcastAuthor: page.podcast.author || "",
                           website: page.podcast.link || "",
                           categories: page.podcast.categories || [] })
    }
    property bool unplayedOnly: core.setting("ui.unplayedOnly", "0") === "1"
    // (254, #37) "Keep only the newest one unplayed?" answered for this
    // podcast - a property, since core.setting() in a binding would not
    // re-read the stored value after the tap
    property bool newestOfferAnswered: core.setting("podcast." + podcastId + ".newestOffer", "0") === "1"
    function answerNewestOffer() {
        newestOfferAnswered = true
        core.setSetting("podcast." + podcastId + ".newestOffer", "1")
    }
    readonly property string showingText: (unplayedOnly ? qsTr("Showing: only unplayed") : qsTr("Showing: all episodes")) + " \u203a"
    function toggleUnplayedOnly() {
        unplayedOnly = !unplayedOnly
        core.setSetting("ui.unplayedOnly", unplayedOnly ? "1" : "0")
    }
    // Oldest first for serials (53, podcast settings) and the search in the
    // episode titles (53; the field sits in the list header, so its text
    // goes through this property - see 39)
    property bool oldestFirst: core.setting("podcast." + podcastId + ".oldestFirst", "0") === "1"
    property bool searching: false
    property string searchText: ""
    // Opening the page clears the "new episodes" marker on the podcast (50)
    Component.onCompleted: core.markPodcastSeen(podcastId)

    // (478) A folder of the user whose files are episodes: nothing to download, no feed
    readonly property bool local: podcast.local === true
    // Made a book in its settings: the page of a book takes its place
    Timer {
        id: kindTimer
        interval: 50
        repeat: true
        onTriggered: {
            if (pageStack.busy) return
            stop()
            if (page.status === PageStatus.Active && core.isLocalBook(page.podcastId)) {
                pageStack.replace(appWindow.podcastPage(page.podcastId), { podcastId: page.podcastId }, PageStackAction.Immediate)
            }
        }
    }

    readonly property bool archiving: core.archivingPodcastId === podcastId

    // (393) Downloads of this podcast on a memory card that is not there
    property int unavailableCount: core.missingCardEpisodes(podcastId)
    Connections {
        target: core
        onLocalBookScanned: if (podcastId === page.podcastId) page.podcast = core.podcast(page.podcastId)
        onRemovableCardsChanged: page.unavailableCount = core.missingCardEpisodes(page.podcastId)
        onDataSettled: {
            // (390b) Only while the page is shown; else once when it comes back
            if (page.status !== PageStatus.Active) {
                page._dataStale = true
                return
            }
            page.unavailableCount = core.missingCardEpisodes(page.podcastId)
            appWindow.timed("EpisodesPage podcast", function() { page.podcast = core.podcast(page.podcastId) })
        }
    }
    // (262) Starting an episode of this podcast = "Keep all unplayed"
    Connections {
        target: appWindow.player
        onEpisodeIdChanged: {
            if (!page.newestOfferAnswered && appWindow.player.episodeId > 0
                    && appWindow.player.podcastId === page.podcastId) {
                page.answerNewestOffer()
            }
        }
    }

    // Expanding the description must not move the page: a growing list
    // header grows upwards on Qt 5.6 (the rows below stay in place), so the
    // top of the page jumped away (23). The header's top is kept where it
    // was on screen while the header changes its height.
    property bool descriptionExpanded: false
    // (158) A long list (more than 50 episodes, not while searching):
    // sections (seasons or months/years), quick scroll, the first 50 and
    // "Ältere Folgen anzeigen"
    readonly property bool longList: (podcast.episodeCount || 0) > 50 && !searching
    property bool showAll: false
    property real _keepTopAt: -1

    function toggleDescription() {
        _keepTopAt = list.headerItem ? list.headerItem.mapToItem(list, 0, 0).y : -1
        keepTopTimer.restart()
        descriptionExpanded = !descriptionExpanded
    }

    function _restoreTop() {
        if (_keepTopAt < 0 || !list.headerItem) {
            return
        }
        var delta = list.headerItem.mapToItem(list, 0, 0).y - _keepTopAt
        if (delta !== 0) {
            list.contentY = Math.max(list.originY, list.contentY + delta)
        }
    }

    // After the list has laid out the changed header
    Timer {
        id: restoreTopTimer
        interval: 30
        onTriggered: page._restoreTop()
    }

    Timer {
        id: keepTopTimer
        interval: 500
        onTriggered: page._keepTopAt = -1
    }

    EpisodeListModel {
        id: episodes
        podcastId: page.podcastId
        filter: page.unplayedOnly ? EpisodeListModel.Unplayed : EpisodeListModel.All
        oldestFirst: page.oldestFirst
        search: page.searching ? page.searchText : ""
        sections: page.longList
        limit: page.longList && !page.showAll ? 50 : -1
    }

    // The sort order may have changed on the podcast settings page
    onStatusChanged: {
        if (status === PageStatus.Active) {
            oldestFirst = core.setting("podcast." + podcastId + ".oldestFirst", "0") === "1"
            // (368) Back from an episode page: "(n started)" in the header
            // follows what was played meanwhile (core.dataChanged does not
            // come with a saved position)
            page.podcast = core.podcast(page.podcastId)
            if (page.podcast.book === true) kindTimer.restart()
        }
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        anchors.bottomMargin: appWindow.playerBarHeight
        anchors.rightMargin: appWindow.playerPanelWidth
        clip: true
        model: episodes
        // (158) Long lists: grab on the right edge to jump
        quickScroll: page.longList
        footer: Column {
            width: list.width
            BackgroundItem {
                width: list.width
                height: episodes.hasMore ? Theme.itemSizeMedium : 0
                visible: episodes.hasMore
                onClicked: page.showAll = true
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignHCenter
                    text: (page.oldestFirst ? qsTr("Show newer episodes (%1)") : qsTr("Show older episodes (%1)")).arg(Math.max(0,
                              (page.unplayedOnly ? (page.podcast.unplayed || 0) : (page.podcast.episodeCount || 0)) - episodes.count))
                    color: parent.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                }
            }
            // (233) No episodes: a line below the header instead of a
            // placeholder in the middle (it overlapped the expanded
            // header); says why when the feed could not be loaded
            // No "padding" on Text in Qt 5.6: a spacer instead
            Item {
                visible: episodes.count === 0
                width: 1
                height: Theme.paddingLarge * 2
            }
            Label {
                visible: episodes.count === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: Theme.secondaryHighlightColor
                text: page.unplayedOnly ? qsTr("No unplayed episodes – tap “Showing: only unplayed” above to show all episodes")
                    : ((page.podcast.lastError || "").length > 0
                       ? qsTr("The feed could not be loaded (see above) – pull down → Update to try again")
                       : (core.updating ? qsTr("Loading the episodes …")
                                        : page.local ? qsTr("No audio files") : qsTr("No episodes – pull down → Update")))
            }
        }
        onOriginYChanged: page._restoreTop()
        onContentHeightChanged: page._restoreTop()
        // No current item (83): ListView keeps item 0 in view while the
        // header grows, which pushed the page header out of view
        currentIndex: -1

        // Entries with a countdown at the top (60): the farthest
        // pull, so a long pulley is not stopped on them by mistake
        PullDownMenu {
            busy: core.updating || page.archiving
            MenuItem {
                // (155) Its settings (unsubscribe, downloads, archive …) only
                // for a subscription - "Abonnieren" instead
                visible: page.podcast.provisional !== true
                text: qsTr("Podcast settings")
                onClicked: pageStack.push(appWindow.podcastSettingsPage(page.podcastId),
                                          { podcastId: page.podcastId, podcastTitle: page.podcast.title || "" })
            }
            // (143) Only what is used often; unsubscribe, login, support,
            // save in Music and "download all" are on the podcast settings
            // page, "similar podcasts" is the line next to the cover
            // (165) The whole podcast into the playlist, oldest first
            MenuItem {
                visible: (page.podcast.unplayed || 0) > 0
                // (248) With the number, and a countdown (a podcast can have
                // hundreds of unplayed episodes)
                text: qsTr("Add unplayed to the playlist (%1)").arg(page.podcast ? core.queuePodcastCount(page.podcastId) : 0)
                onClicked: remorse.execute(qsTr("Adding %n episodes to the playlist", "", core.queuePodcastCount(page.podcastId)),
                                           function() { core.queuePodcast(page.podcastId) })
            }
            MenuItem {
                // (155) Not for a podcast listened to without subscribing
                // (170) Also for marking played ones as unplayed; opens with
                // the played ones when nothing is unplayed
                visible: (page.podcast.episodeCount || 0) > 0 && page.podcast.provisional !== true
                // (167) A choice of episodes (all, all but the newest, single
                // ones, older ones) instead of all at once with a countdown
                text: qsTr("Mark as played / unplayed …")
                onClicked: pageStack.push(Qt.resolvedUrl("MarkPlayedDialog.qml"),
                                          { podcastId: page.podcastId, podcastTitle: page.podcast.title || "",
                                            unplayMode: (page.podcast.unplayed || 0) === 0 })
            }
            // (434) A web page, an OPML file or the feed address of this podcast
            MenuItem {
                visible: page.podcast.provisional !== true && !page.local
                text: qsTr("Share …")
                onClicked: pageStack.push(Qt.resolvedUrl("SharePodcastPage.qml"),
                                          { podcastId: page.podcastId, podcastTitle: page.podcast.title || "" })
            }
            // (314) Search and Update at the bottom, as on the Podcasts page;
            // the two mass changes above
            MenuItem {
                text: page.searching ? qsTr("End search") : qsTr("Search episodes")
                onClicked: {
                    page.searching = !page.searching
                    if (!page.searching) {
                        page.searchText = ""
                    }
                }
            }
            MenuItem {
                text: page.local ? qsTr("Rescan folder") : qsTr("Update")
                enabled: !core.updating
                onClicked: core.updatePodcast(page.podcastId)
            }
            // Listened to without subscribing (147)
            MenuItem {
                visible: page.podcast.provisional === true
                text: qsTr("Subscribe")
                onClicked: appWindow.subscribeWithFolder(page.podcast.url || "", page.podcast.title || "")
            }
        }

        header: Column {
            width: list.width
            spacing: Theme.paddingMedium
            onHeightChanged: restoreTopTimer.restart()

            PageHeader {
                title: page.podcast.title || ""
                description: page.archiving ? qsTr("Copying to the archive folder …") : (page.podcast.author || "")
            }

            // (245) Video podcast: under the header, right-aligned as its
            // description
            Row {
                visible: page.podcast.video === true
                anchors.right: parent.right
                anchors.rightMargin: Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                VideoIcon {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.iconSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                }
                Label {
                    text: qsTr("Video podcast")
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.secondaryHighlightColor
                }
            }

            Label {
                visible: page.local
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                horizontalAlignment: Text.AlignRight
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: page.podcast.away === true ? Theme.errorColor : Theme.secondaryHighlightColor
                text: page.local ? appWindow.localFolderText(page.podcast) : ""
            }

            // Search in the episode titles (53)
            SearchField {
                visible: page.searching
                width: parent.width
                placeholderText: qsTr("Search episodes")
                inputMethodHints: Qt.ImhNoPredictiveText
                focus: page.searching
                onTextChanged: page.searchText = text
                onVisibleChanged: if (!visible) text = ""
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
            }

            Row {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingLarge

                CoverImage {
                    id: cover
                    width: Theme.itemSizeExtraLarge
                    height: width
                    source: page.podcast.coverUrl || ""
                    fallbackText: page.podcast.title || ""
                    opacity: page.podcast.away === true ? 0.4 : 1.0
                    // (481) A tap shows the picture large, as on the episode page
                    MouseArea {
                        anchors.fill: parent
                        enabled: (page.podcast.coverUrl || "") !== ""
                        onClicked: if (!pageStack.busy) pageStack.push(Qt.resolvedUrl("CoverViewerPage.qml"), {
                            source: page.podcast.coverUrl || "",
                            fallbackText: page.podcast.title || ""
                        })
                    }
                }

                Column {
                    width: parent.width - cover.width - parent.spacing
                    spacing: Theme.paddingSmall
                    Label {
                        width: parent.width
                        // (362) Started ones named as in the podcast list
                        // (398d, Thomas 26 Nov) The whole first, then the part
                        text: qsTr("%n episodes", "", page.podcast.episodeCount || 0)
                              + " · "
                              + qsTr("%n unplayed", "", page.podcast.unplayed || 0)
                              + ((page.podcast.started || 0) > 0 ? " " + qsTr("(%n started)", "", page.podcast.started) : "")
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                    }
                    Label {
                        visible: (page.podcast.lastError || "").length > 0
                        width: parent.width
                        text: page.podcast.lastError || ""
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.errorColor
                    }
                    Label {
                        visible: page.podcast.archived === true
                        width: parent.width
                        wrapMode: Text.Wrap
                        text: qsTr("Ended – not updated any more")
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryHighlightColor
                    }
                    Label {
                        visible: (page.podcast.archiveFolder || "").length > 0
                        width: parent.width
                        text: qsTr("Archive folder: %1").arg(page.podcast.archiveFolder || "")
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryHighlightColor
                    }
                    Label {
                        visible: (page.podcast.authUser || "").length > 0
                        width: parent.width
                        text: qsTr("Login: %1").arg(page.podcast.authUser || "")
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryHighlightColor
                    }
                    // "Ähnliche Podcasts ›" (141, in the free space beside the
                    // cover - the header does not grow, nothing jumps); since
                    // 144 at the bottom of the cover (Thomas: looks better
                    // further down) - the spacer fills what is left, the
                    // line moves below an error message if there is no room
                    Item {
                        width: 1
                        height: Math.max(0, cover.height - y - parent.spacing - similarItem.height)
                    }
                    BackgroundItem {
                        id: similarItem
                        visible: !page.local
                        width: parent.width
                        height: similarLabel.height + 2 * Theme.paddingSmall
                        onClicked: page.openSimilar()
                        Label {
                            id: similarLabel
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Similar podcasts") + " \u203a"
                            font.pixelSize: Theme.fontSizeSmall
                            color: parent.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                        }
                    }
                }
            }

            // (254, usability audit #37) Right after subscribing (or an
            // import), every episode is still unplayed - for a podcast
            // with a long backlog that's hundreds to wade through. Offered
            // once per podcast while all episodes are still unplayed, from
            // 2 on (Thomas 5 Nov: an arbitrary higher threshold would just
            // cause "why did I get this for one podcast but not the other"
            // questions - 2 is the only non-arbitrary cutoff, since with a
            // single episode "only the newest" and "keep all" are the same
            // thing anyway). The answer, either way, is remembered so it
            // never asks again for this podcast.
            // (262, Thomas 6 Nov, mockup m9) Accent line, a grey explanation
            // and two pills, all left-aligned. Starting an episode of this
            // podcast counts as "Keep all unplayed"; merely opening one does not.
            Column {
                visible: page.podcast.unplayed > 0
                         && page.podcast.unplayed === page.podcast.episodeCount
                         && page.podcast.episodeCount >= 2
                         && !page.newestOfferAnswered
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                Item { width: 1; height: Theme.paddingMedium }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("All %n episodes are unplayed", "", page.podcast.episodeCount || 0)
                }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignLeft
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("Keep only the newest one unplayed? The older ones are then marked as played.")
                }
                Item { width: 1; height: Theme.paddingSmall }
                Flow {
                    width: parent.width
                    spacing: Theme.paddingMedium
                    ActionPill {
                        kind: "primary"
                        text: qsTr("Only the newest")
                        // (431) countdown; (433, review) the answer is stored when it
                        // runs out: "Cancel" leaves the offer here
                        onClicked: appWindow.remorseKeepOnlyNewest(page.podcastId)
                    }
                    ActionPill {
                        kind: "secondary"
                        text: qsTr("Keep all unplayed")
                        onClicked: page.answerNewestOffer()
                    }
                }
                Item { width: 1; height: Theme.paddingLarge }
            }

            // Not subscribed (147, "Anhören ohne Abo"): say so, offer it
            Column {
                visible: page.podcast.provisional === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                    text: qsTr("Not subscribed – you can listen to the episodes. Without a subscription the podcast disappears after 30 days without listening.")
                }
                ActionPill {
                    kind: "primary"
                    text: qsTr("Subscribe")
                    onClicked: appWindow.subscribeWithFolder(page.podcast.url || "", page.podcast.title || "")
                }
                Item { width: 1; height: Theme.paddingSmall }
            }

            // Description, expandable
            Label {
                id: description
                property bool expanded: page.descriptionExpanded
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                visible: text.length > 0
                text: page.podcast.description || ""
                textFormat: Text.StyledText
                wrapMode: Text.Wrap
                maximumLineCount: expanded ? 1000 : 3
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                linkColor: Theme.highlightColor
                onLinkActivated: Qt.openUrlExternally(link)
                MouseArea {
                    anchors.fill: parent
                    onClicked: page.toggleDescription()
                }
            }

            // (237) Visible that there is more: statistics and "About this
            // podcast" open with the description (tapping it was not obvious)
            // (257, Thomas) "Showing: … ›" on the left of the same row (two
            // orange lines one above the other looked odd) - while the
            // description is closed; opened, the line sits above the episodes
            Item {
                id: showRow
                visible: (page.podcast.description || "").length > 0
                width: parent.width
                // (323, blind test) Large font: both texts no longer fit side
                // by side (they lay on top of each other) - "More" goes below
                readonly property bool stacked: !page.descriptionExpanded
                    && rowUnplayedLabel.implicitWidth + moreLabel.implicitWidth + 4 * Theme.horizontalPageMargin > width
                // (246) Opened: less room up to "Statistics" (too much space)
                height: page.descriptionExpanded ? Math.round(Theme.itemSizeExtraSmall * 0.6)
                                                 : (stacked ? 2 * Theme.itemSizeExtraSmall : Theme.itemSizeExtraSmall)

                BackgroundItem {
                    id: rowUnplayedSwitch
                    visible: !page.descriptionExpanded
                    anchors.left: parent.left
                    width: rowUnplayedLabel.width + 2 * Theme.horizontalPageMargin
                    height: showRow.stacked ? parent.height / 2 : parent.height
                    onClicked: page.toggleUnplayedOnly()
                    Label {
                        id: rowUnplayedLabel
                        x: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: rowUnplayedSwitch.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                        text: page.showingText
                    }
                }
                BackgroundItem {
                    anchors.right: parent.right
                    y: showRow.stacked ? parent.height / 2 : 0
                    width: moreLabel.width + 2 * Theme.horizontalPageMargin
                    height: showRow.stacked ? parent.height / 2 : parent.height
                    onClicked: page.toggleDescription()
                    Label {
                        id: moreLabel
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: parent.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                        text: page.descriptionExpanded ? qsTr("Less ⌃") : qsTr("More: statistics and info ⌄")
                    }
                }
            }

            // "Über diesen Podcast" (158): what "Add podcast" shows, when the
            // description is opened (or there is none); since 162 with
            // statistics on top and a calmer feed address and buttons
            Column {
                id: aboutColumn
                visible: page.descriptionExpanded || (page.podcast.description || "").length === 0
                width: parent.width
                readonly property var stats: visible ? core.podcastStats(page.podcastId) : ({})

                SectionHeader {
                    text: qsTr("Statistics")
                    // (246) closer to "Less ⌃" above
                    height: Math.round(Theme.itemSizeExtraSmall * 0.7)
                }
                StatTiles {
                    // (297) The "listened" tile opens the statistics page
                    onTileClicked: if (index === 0) pageStack.push(Qt.resolvedUrl("StatisticsPage.qml"))
                    tiles: {
                        var s = aboutColumn.stats
                        var tiles = []
                        var hours = (s.listened || 0) / 3600
                        tiles.push({ value: hours >= 10 ? qsTr("%1 h").arg(Math.round(hours))
                                                       : qsTr("%1 h").arg(Number(hours).toLocaleString(Qt.locale(), "f", 1)),
                                     label: qsTr("listened"), tappable: true })
                        tiles.push({ value: "" + (s.started || 0), label: qsTr("episodes started") })
                        // (246) "0 MB" without downloads (was "0")
                        if (page.local) {
                            return tiles
                        }
                        tiles.push({ value: (s.bytes || 0) > 0 ? TimeFormat.size(s.bytes, qsTr("%1 MB"), qsTr("%1 GB")) : qsTr("%1 MB").arg(0),
                                     label: qsTr("%n downloads", "", s.downloads || 0) })
                        if ((s.rhythm || "").length > 0) {
                            tiles.push({ value: s.rhythm, label: qsTr("publishing rhythm") })
                        }
                        if ((s.next || 0) > 0) {
                            tiles.push({ value: Qt.formatDate(new Date(s.next), qsTr("d MMM")),
                                         label: qsTr("expected next episode") })
                        }
                        return tiles
                    }
                }

                SectionHeader { text: qsTr("About this podcast") }
                DetailItem {
                    readonly property var labels: core.categoryLabels(page.podcast.categories || [])
                    visible: labels.length > 0
                    label: qsTr("Categories")
                    value: labels.join(", ")
                }
                DetailItem {
                    visible: (page.podcast.language || "").length > 0
                    label: qsTr("Language")
                    value: visible ? core.languageName(page.podcast.language) : ""
                }
                DetailItem {
                    label: qsTr("Episodes")
                    value: "" + (page.podcast.episodeCount || 0)
                }
                DetailItem {
                    visible: (page.podcast.newest || 0) > 0
                    label: qsTr("Newest episode")
                    value: visible ? TimeFormat.shortDate(page.podcast.newest) : ""
                }
                // (401e, Thomas 27 Nov) Where the files lie (the real places, all
                // of them); without downloads where new ones go - nothing for the
                // phone then (the app's own folder, nothing to look for)
                DetailItem {
                    // (review) page.podcast: it is set again when the page is shown again
                    // and after data changes - the row follows
                    readonly property var storage: (aboutColumn.visible && page.podcast) ? core.podcastStorage(page.podcastId) : ({})
                    readonly property string where: {
                        var parts = []
                        if ((storage.cardCount || 0) > 0) parts.push(qsTr("Memory card"))
                        if ((storage.musicCount || 0) > 0) parts.push(qsTr("Music folder"))
                        if ((storage.phoneCount || 0) > 0) parts.push(qsTr("Phone"))
                        if (parts.length > 0) {
                            return parts.join(", ")
                        }
                        var place = (aboutColumn.visible && page.podcast) ? core.locationOf(page.podcastId) : "phone"
                        if (place === "card") return qsTr("Memory card (for new downloads)")
                        if (place === "music") return qsTr("Music folder (for new downloads)")
                        return ""
                    }
                    visible: where.length > 0 && !page.local
                    label: qsTr("Download location")
                    value: where
                }

                // The feed address on its own lines (162: in a DetailItem it
                // was squeezed into the right half)
                Item { width: 1; height: Theme.paddingMedium }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                    text: page.local ? qsTr("Folder (tap to copy)") : qsTr("Feed address (tap to copy)")
                }
                // (434) A tap copies the address as it is shown (login data masked)
                BackgroundItem {
                    id: feedAddressItem
                    width: parent.width
                    height: feedAddressLabel.height + 2 * Theme.paddingSmall
                    onClicked: {
                        Clipboard.text = feedAddressLabel.text
                        appWindow.showMessage(page.local ? qsTr("Path copied") : qsTr("Feed address copied"))
                    }
                    Label {
                        id: feedAddressLabel
                        x: Theme.horizontalPageMargin
                        y: Theme.paddingSmall
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.WrapAnywhere
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.highlightColor
                        text: page.local ? page.podcast.localPath : core.maskUrl(page.podcast.url || "")
                    }
                }

                Item { width: 1; height: Theme.paddingLarge }
                Flow {
                    id: linkButtons
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    spacing: Theme.paddingMedium
                    ActionPill {
                        kind: "secondary"
                        visible: (page.podcast.link || "").length > 0
                        text: qsTr("Website")
                        onClicked: Qt.openUrlExternally(page.podcast.link)
                    }
                    ActionPill {
                        kind: "secondary"
                        visible: (page.podcast.funding || []).length > 0
                        text: qsTr("Support")
                        onClicked: Qt.openUrlExternally(page.podcast.funding[0].url)
                    }
                }
                Item { width: 1; height: Theme.paddingLarge * 2 }
            }

            // (254, usability audit pattern 1) "Show only unplayed" was in
            // the pulley only; (256, Thomas: the pill looked odd between the
            // text lines beside the cover - mockup m6, variant B) a state
            // line above the episodes, right-aligned like "Sorted: … ›" on
            // the Podcasts page: it says what is shown, a tap switches. Same
            // setting as the pulley entry (which stays); always shown.
            BackgroundItem {
                id: unplayedSwitch
                // (257) Here only when it is not in the row of "More"
                visible: page.descriptionExpanded || (page.podcast.description || "").length === 0
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: page.toggleUnplayedOnly()
                Label {
                    anchors {
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: unplayedSwitch.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                    text: page.showingText
                }
            }

            // (393) Downloads on a memory card that is not there: a line of its
            // own (words and symbol, not only a colour); the rows say it again
            Row {
                visible: page.unavailableCount > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: visible ? implicitHeight + Theme.paddingSmall : 0
                spacing: Theme.paddingSmall
                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    source: "image://theme/icon-s-sd-card?" + Theme.errorColor
                    width: Theme.iconSizeExtraSmall
                    height: width
                    sourceSize.width: width
                    sourceSize.height: height
                }
                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    source: "image://theme/icon-s-blocked?" + Theme.errorColor
                    width: Theme.iconSizeExtraSmall
                    height: width
                    sourceSize.width: width
                    sourceSize.height: height
                }
                Label {
                    width: parent.width - 2 * (Theme.iconSizeExtraSmall + Theme.paddingSmall)
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.errorColor
                    text: qsTr("%n episodes unavailable", "", page.unavailableCount)
                }
            }

            Item { width: 1; height: Theme.paddingSmall }
        }

        // (161) The group header is part of the first row of its group, not
        // a ListView section: a context menu on a section header did not
        // move the rows below it (they lay under the open menu, 159)
        delegate: Column {
            id: rowColumn
            width: list.width
            ListItem {
                id: groupItem
                visible: page.longList && model.sectionStart === true
                width: parent.width
                contentHeight: Theme.itemSizeExtraSmall
                menu: page.podcast.provisional === true ? null : groupMenu
                onClicked: if (menu) openMenu()
                // (194) A plain section header, as in Sailfish's own lists: the
                // arrow of 192 promised folding, but a tap opens the menu
                // (" …" before it read as cut-off text)
                SectionHeader {
                    id: groupHeader
                    anchors.verticalCenter: parent.verticalCenter
                    text: model.section || ""
                }
                Component {
                    id: groupMenu
                    ContextMenu {
                        MenuItem {
                            text: qsTr("Add unplayed to the playlist")
                            onClicked: core.queueSection(page.podcastId, model.section)
                        }
                        MenuItem {
                            visible: !page.local
                            text: qsTr("Download this group")
                            onClicked: appWindow.requestSectionDownload(page.podcastId, model.section)
                        }
                        MenuItem {
                            text: qsTr("Mark this group as played")
                            onClicked: appWindow.remorseMarkSectionPlayed(page.podcastId, model.section)
                        }
                    }
                }
            }
            EpisodeDelegate {
                width: parent.width
                showPodcastTitle: false
                showMarkOlder: true
            }
        }


        VerticalScrollDecorator {}
    }

    // (248) Countdown of "Add unplayed to the playlist"
    RemorsePopup {
        id: remorse
    }
}
