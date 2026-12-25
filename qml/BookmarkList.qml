// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "TimeFormat.js" as TimeFormat

// (445) The bookmarks (47) as a list for the page "Saved" (SavedPage.qml; the
// page BookmarksPage.qml of 1.7.3 and before is gone).
// (456) Grouped by episode: a header per episode (cover, title, podcast; the
// episode with the newest bookmark first), below it its bookmarks by position
// (time, name, note). (478) Those without name and note stand together as small time buttons; folders
// and, with many bookmarks, episodes can be folded; sorted by the newest one or by podcast. Above the list a filter by podcast, and a search
// (pulley) in names, whole notes, episode and podcast titles. A tap plays from
// that place and the page stays; the place that plays now is marked. Menu of a
// row: open the episode, edit the note, share, delete (countdown in the app window).
SilicaListView {
    id: list

    // The page's title and tabs (a Component of SavedPage), shown above the filter
    property Component topHeader
    property bool searching: false
    property string typed: ""          // what the field says; searchText follows after a short pause
    property string searchText: ""
    property int podcastFilter: 0
    property var podcasts: core.bookmarkPodcasts()
    // (458) The folder filter: "" = all, "none" = no folder, else "p:<id>" / "f:<id>"
    property string folderFilter: ""
    property var folderChoices: core.savedFolders(false, 1)
    property bool byPodcast: core.setting("saved.bookmarkSort", "") === "podcast"
    property var bookmarkList: core.bookmarkEpisodes("", 0, "", byPodcast)

    // (478) Folded folders ("none" = no folder); remembered. A search unfolds all of them
    property var closedFolders: JSON.parse(core.setting("saved.closed.1", "[]"))
    function toggleFolder(key) {
        var wanted = key === "" ? "none" : key
        var kept = closedFolders.filter(function(k) { return k !== wanted })
        closedFolders = kept.length === closedFolders.length ? kept.concat([wanted]) : kept
        core.setSetting("saved.closed.1", JSON.stringify(closedFolders))
    }
    readonly property bool grouped: bookmarkList.length > 0 && bookmarkList[0].firstOfFolder === true
    readonly property real indent: Theme.horizontalPageMargin + Theme.itemSizeSmall + Theme.paddingMedium
    // (478) From 21 bookmarks on, the episodes with 3 or more come folded; open are the one used last,
    // the one in the player, what a search found, and what was unfolded by hand
    readonly property bool foldEpisodes: {
        var n = 0
        for (var i = 0; i < bookmarkList.length; i++) {
            n += bookmarkList[i].count
        }
        return n > 20
    }
    property int lastEpisode: parseInt(core.setting("saved.lastEpisode", "0")) || 0
    property var openByHand: ({})           // episode id -> open or not, while the page is there
    function isOpen(entry) {
        if (entry.count < 3 || !foldEpisodes || (searching && searchText !== "")) {
            return true
        }
        var chosen = openByHand[entry.episodeId]
        return chosen !== undefined ? chosen
             : entry.episodeId === lastEpisode || (appWindow.player.hasEpisode && appWindow.player.episodeId === entry.episodeId)
    }
    function setOpen(id, open) {
        var all = {}
        for (var key in openByHand) {
            all[key] = openByHand[key]
        }
        all[id] = open
        openByHand = all
    }
    // lastEpisode stays as it is while the page is open: nothing folds under the finger
    function play(mark) {
        setOpen(mark.episodeId, true)
        core.setSetting("saved.lastEpisode", "" + mark.episodeId)
        appWindow.player.playFrom(mark.episodeId, mark.position, false)
    }
    // The place that plays now: the episode is loaded and the position lies between this
    // bookmark and the next one
    function playsAt(mark) {
        return appWindow.player.hasEpisode && appWindow.player.episodeId === mark.episodeId
                && appWindow.player.position >= mark.position
                && (mark.nextPosition < 0 || appWindow.player.position < mark.nextPosition)
    }

    // Row of the chosen folder in the box (0 = all folders)
    function folderIndex() {
        if (folderFilter === "") {
            return 0
        }
        var want = folderFilter === "none" ? "" : folderFilter
        for (var i = 0; i < folderChoices.length; i++) {
            if (folderChoices[i].key === want) {
                return i + 1
            }
        }
        return 0
    }

    function filterIndex() {
        for (var i = 0; i < podcasts.length; i++) {
            if (podcasts[i].podcastId === podcastFilter) {
                return i + 1
            }
        }
        return 0
    }
    // Only the rows (search, filter)
    function reloadRows() {
        // A new model starts at the top: back to where the list was
        var y = contentY - originY
        bookmarkList = core.bookmarkEpisodes(searching ? searchText : "", podcastFilter, folderFilter, byPodcast)
        if (!_keepTop) {
            contentY = originY + Math.max(0, Math.min(y, contentHeight - height))
        }
    }
    // Also the podcasts of the filter (bookmarks changed)
    function reload() {
        podcasts = core.bookmarkPodcasts()
        // Only a real change is assigned (the box's menu is rebuilt by it)
        var fresh = core.savedFolders(false, 1)
        if (JSON.stringify(fresh) !== JSON.stringify(folderChoices)) {
            folderChoices = fresh
        }
        // The chosen folder has no bookmarks any more (and is not an own one): all again
        if (folderFilter !== "" && folderIndex() === 0) {
            folderFilter = ""           // reloads the rows
            reload()                    // the podcast filter may be stale too
            return
        }
        // A podcast without bookmarks any more, or no choice left: back to all
        var reset = false
        if (podcastFilter > 0 && (podcasts.length < 2 || filterIndex() === 0)) {
            podcastFilter = 0           // reloads the rows
            reset = true
        }
        if (!reset) {
            reloadRows()
        }
    }
    onByPodcastChanged: { _keepTop = true; reloadRows() }
    onSearchTextChanged: reloadRows()
    onSearchingChanged: reloadRows()
    onPodcastFilterChanged: reloadRows()
    onFolderFilterChanged: reloadRows()
    Timer {
        id: searchTimer
        interval: 250
        onTriggered: list.searchText = list.typed
    }
    Connections {
        target: core
        onBookmarksChanged: list.reload()
        onSavedFoldersChanged: list.reload()      // (458) folders made, renamed, deleted, an episode moved
    }

    // Opens at the top with the page header (66, 83): no current item
    // (ListView keeps item 0 in view while the header grows), and the
    // top is kept until the user moves the list
    currentIndex: -1
    property bool _keepTop: true
    onMovementStarted: _keepTop = false
    onContentHeightChanged: if (_keepTop) positionViewAtBeginning()
    onOriginYChanged: if (_keepTop) positionViewAtBeginning()
    Component.onCompleted: positionViewAtBeginning()
    anchors.fill: parent
    anchors.bottomMargin: appWindow.playerBarHeight
    anchors.rightMargin: appWindow.playerPanelWidth
    clip: true
    model: list.bookmarkList

    header: Column {
        width: list.width
        Loader {
            width: parent.width
            sourceComponent: list.topHeader
        }
        SearchField {
            visible: list.searching
            width: parent.width
            placeholderText: qsTr("Search bookmarks")
            inputMethodHints: Qt.ImhNoPredictiveText
            focus: list.searching
            onTextChanged: {
                list.typed = text
                searchTimer.restart()
            }
            onVisibleChanged: if (!visible) text = ""
            EnterKey.iconSource: "image://theme/icon-m-enter-close"
            EnterKey.onClicked: focus = false
        }
        // (458) The folders that hold bookmarks (from two on, or when an own folder exists)
        ComboBox {
            id: folderBox
            visible: list.folderChoices.length > 1
            width: parent.width
            label: qsTr("Folder")
            Component.onCompleted: currentIndex = list.folderIndex()
            Connections {
                target: list
                onFolderFilterChanged: folderBox.currentIndex = list.folderIndex()
                onFolderChoicesChanged: folderBox.currentIndex = list.folderIndex()
            }
            menu: ContextMenu {
                MenuItem {
                    text: qsTr("All folders")
                    onClicked: list.folderFilter = ""
                }
                Repeater {
                    model: list.folderChoices
                    MenuItem {
                        text: (modelData.key === "" ? qsTr("No folder") : modelData.name) + " (" + modelData.count + ")"
                        onClicked: list.folderFilter = modelData.key === "" ? "none" : modelData.key
                    }
                }
            }
        }
        // The podcasts that have bookmarks (only when there is a choice)
        ComboBox {
            id: filterBox
            visible: list.podcasts.length > 1
            width: parent.width
            label: qsTr("Podcast")
            // The filter was reset by the list (no bookmarks of that podcast any more)
            Connections {
                target: list
                onPodcastFilterChanged: filterBox.currentIndex = list.filterIndex()
                onPodcastsChanged: filterBox.currentIndex = list.filterIndex()
            }
            menu: ContextMenu {
                MenuItem {
                    text: qsTr("All podcasts")
                    onClicked: list.podcastFilter = 0
                }
                Repeater {
                    model: list.podcasts
                    MenuItem {
                        text: modelData.title + " (" + modelData.count + ")"
                        onClicked: list.podcastFilter = modelData.podcastId
                    }
                }
            }
        }
        // (478)
        ComboBox {
            visible: list.podcasts.length > 1
            width: parent.width
            label: qsTr("Sort")
            Component.onCompleted: currentIndex = list.byPodcast ? 1 : 0
            menu: ContextMenu {
                MenuItem { text: qsTr("Newest first") }
                MenuItem { text: qsTr("By podcast") }
            }
            onCurrentIndexChanged: {
                if ((currentIndex === 1) !== list.byPodcast) {
                    core.setSetting("saved.bookmarkSort", currentIndex === 1 ? "podcast" : "newest")
                    list.byPodcast = currentIndex === 1
                }
            }
        }
    }

    PullDownMenu {
        // (458) The folders for saved items (favorites and bookmarks)
        MenuItem {
            text: qsTr("Manage folders")
            onClicked: pageStack.push(Qt.resolvedUrl("pages/FavoriteFoldersPage.qml"))
        }
        MenuItem {
            text: qsTr("New folder …")
            onClicked: appWindow.newSavedFolder()
        }
        // (461) Export as a text file, read such a file back in
        MenuItem {
            text: qsTr("Export and import …")
            onClicked: pageStack.push(Qt.resolvedUrl("pages/SavedExportPage.qml"),
                                      { folderKey: list.folderFilter })
        }
        MenuItem {
            visible: core.bookmarkCount > 0
            text: list.searching ? qsTr("End search") : qsTr("Search bookmarks")
            onClicked: list.searching = !list.searching
        }
    }

    // The menu of one bookmark, of a time button and of a row
    Component {
        id: markMenu
        ContextMenu {
            // Kept while it closes: the next one held must not change it
            property var mark: list.menuMark
            MenuItem {
                text: qsTr("Open episode")
                onClicked: pageStack.push(Qt.resolvedUrl("pages/EpisodePage.qml"), { episodeId: mark.episodeId })
            }
            // (469) What was said there
            MenuItem {
                visible: core.transcriptInfo(mark.episodeId).state !== "none"
                text: qsTr("Show in transcript")
                onClicked: pageStack.push(Qt.resolvedUrl("pages/TranscriptPage.qml"),
                                          { episodeId: mark.episodeId, startAt: mark.position })
            }
            MenuItem {
                text: qsTr("Rename / note")
                onClicked: appWindow.editBookmark(mark)
            }
            // (436) As text: the place, its note and the link
            // from there (only the text for a private feed)
            MenuItem {
                text: qsTr("Share …")
                onClicked: appWindow.shareBookmark(mark.bookmarkId)
            }
            MenuItem {
                text: qsTr("Delete bookmark")
                onClicked: appWindow.remorseDeleteBookmark(mark.bookmarkId)
            }
        }
    }
    // Set before the menu of a bookmark is opened (only one can be open)
    property var menuMark: ({ episodeId: -1, bookmarkId: -1, position: 0 })

    // (478) One entry per episode
    delegate: Column {
        id: cell
        width: list.width
        readonly property var entry: modelData
        readonly property bool hidden: entry.folderKey !== undefined && list.grouped && !(list.searching && list.searchText !== "")
                                       && list.closedFolders.indexOf(entry.folderKey === "" ? "none" : entry.folderKey) >= 0
        readonly property bool open: list.isOpen(entry)

        // (458) The folder header before the first episode of a folder (from two folders on)
        FolderHeader {
            visible: cell.entry.firstOfFolder
            width: parent.width
            contentHeight: visible ? Theme.itemSizeExtraSmall : 0
            folderKey: cell.entry.folderKey
            folderName: cell.entry.folderName
            scope: 1
            closed: cell.hidden
            count: cell.entry.folderCount
            onToggled: {
                list._keepTop = false
                list.toggleFolder(folderKey)
            }
            onMenuOpenChanged: if (menuOpen) list._keepTop = false
        }

        Column {
            width: parent.width
            visible: !cell.hidden

            // (478) A thin line between two episodes
            Rectangle {
                visible: index > 0 && !cell.entry.firstOfFolder
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: 1
                color: Theme.rgba(Theme.secondaryHighlightColor, 0.3)
            }

            // (456) The episode header above its bookmarks
            ListItem {
                id: episodeHeader
                width: parent.width
                contentHeight: Math.max(Theme.itemSizeMedium, headerText.height + 2 * Theme.paddingMedium)
                onMenuOpenChanged: if (menuOpen) list._keepTop = false
                onClicked: pageStack.push(Qt.resolvedUrl("pages/EpisodePage.qml"), { episodeId: cell.entry.episodeId })
                // (458) The folder is one for the favorite and all bookmarks of the episode
                menu: Component {
                    ContextMenu {
                        MenuItem {
                            text: qsTr("Open episode")
                            onClicked: pageStack.push(Qt.resolvedUrl("pages/EpisodePage.qml"), { episodeId: cell.entry.episodeId })
                        }
                        MenuItem {
                            text: qsTr("Move to folder …")
                            onClicked: pageStack.push(Qt.resolvedUrl("pages/FavoriteFolderChoicePage.qml"),
                                                      { episodeId: cell.entry.episodeId, episodeTitle: cell.entry.episodeTitle })
                        }
                        // (460) All bookmarks of the episode belong to the episode, not to one row
                        MenuItem {
                            text: qsTr("Share all bookmarks of the episode …")
                            onClicked: appWindow.shareEpisodeBookmarks(cell.entry.episodeId)
                        }
                    }
                }
                CoverImage {
                    id: headerCover
                    x: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.itemSizeSmall
                    height: width
                    source: cell.entry.imageUrl
                    fallbackText: cell.entry.podcastTitle
                }
                Column {
                    id: headerText
                    anchors {
                        left: headerCover.right
                        leftMargin: Theme.paddingMedium
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    Label {
                        width: parent.width
                        text: cell.entry.episodeTitle
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontSizeSmall
                        color: episodeHeader.highlighted ? Theme.highlightColor : Theme.primaryColor
                    }
                    Label {
                        width: parent.width
                        text: cell.entry.podcastTitle
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                    }
                }
            }

            // (478) Folded with many bookmarks; the row stays to fold it again
            BackgroundItem {
                id: foldRow
                visible: list.foldEpisodes && cell.entry.count >= 3 && !(list.searching && list.searchText !== "")
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: {
                    list._keepTop = false
                    list.setOpen(cell.entry.episodeId, !cell.open)
                }
                Label {
                    anchors {
                        left: parent.left
                        leftMargin: list.indent
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeSmall
                    color: foldRow.highlighted ? Theme.primaryColor : Theme.highlightColor
                    text: qsTr("%n bookmarks", "", cell.entry.count) + (cell.open ? " ▴" : " ›")
                }
            }

            // (478) Without name and note: only times, next to each other
            ListItem {
                id: timesRow
                visible: cell.open && cell.entry.times.length > 0
                width: parent.width
                contentHeight: visible ? times.height + 2 * Theme.paddingSmall : 0
                enabled: visible
                openMenuOnPressAndHold: false
                onMenuOpenChanged: if (menuOpen) list._keepTop = false
                menu: markMenu
                Flow {
                    id: times
                    x: list.indent
                    y: Theme.paddingSmall
                    width: parent.width - list.indent - Theme.horizontalPageMargin
                    spacing: Theme.paddingMedium
                    Repeater {
                        model: cell.open ? cell.entry.times : []
                        Chip {
                            readonly property bool playingHere: list.playsAt(modelData)
                            text: (playingHere ? "▶ " : "") + TimeFormat.clock(modelData.position)
                            on: playingHere
                            holdable: true
                            onClicked: list.play(modelData)
                            onHeld: {
                                list.menuMark = modelData
                                timesRow.openMenu()
                            }
                        }
                    }
                }
            }

            Repeater {
                model: cell.open ? cell.entry.named : []
                ListItem {
                    id: row
                    onMenuOpenChanged: if (menuOpen) list._keepTop = false
                    width: list.width
                    contentHeight: Math.max(Theme.itemSizeSmall, textColumn.height + 2 * Theme.paddingSmall)     // (457) compact
                    readonly property bool playingHere: list.playsAt(modelData)
                    openMenuOnPressAndHold: false
                    onPressAndHold: {
                        list.menuMark = modelData
                        openMenu()
                    }
                    onClicked: list.play(modelData)
                    menu: markMenu

                    Column {
                        id: textColumn
                        anchors {
                            left: parent.left
                            // Indented under the episode header (its cover)
                            leftMargin: list.indent
                            right: parent.right
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        // (255) The bookmark ribbon
                        Row {
                            width: parent.width
                            spacing: Theme.paddingSmall
                            BookmarkIcon {
                                id: bookmarkMarkIcon
                                anchors.verticalCenter: parent.verticalCenter
                                width: Theme.iconSizeExtraSmall * 0.8
                                filled: true
                                color: Theme.highlightColor
                            }
                            Label {
                                width: parent.width - bookmarkMarkIcon.width - parent.spacing
                                text: (row.playingHere ? "▶ " : "")
                                      + (modelData.title.length > 0 ? modelData.title + " · " : "")
                                      + TimeFormat.clock(modelData.position)
                                truncationMode: TruncationMode.Fade
                                font.pixelSize: Theme.fontSizeSmall
                                font.bold: row.playingHere
                                color: Theme.highlightColor
                            }
                        }
                        Label {
                            visible: modelData.note.length > 0
                            width: parent.width
                            text: modelData.note
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: row.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                        }
                    }
                }
            }
        }
    }

    ViewPlaceholder {
        enabled: list.bookmarkList.length === 0
        text: (list.searching && list.searchText.length > 0) || list.podcastFilter > 0 || list.folderFilter !== "" ? qsTr("No matching bookmarks") : qsTr("No bookmarks")
        hintText: (list.searching && list.searchText.length > 0) || list.podcastFilter > 0 || list.folderFilter !== ""
                  ? qsTr("Change the search, the podcast or the folder")
                  : qsTr("Set one with the bookmark button on the episode page")
    }

    VerticalScrollDecorator {}
}
