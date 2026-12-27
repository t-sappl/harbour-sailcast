// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import harbour.sailcast 1.0
import "../"

// (445) "Saved": what the user marked, in two tabs - Favorites (whole
// episodes, the heart) and Bookmarks (places in an episode, the ribbon).
// One entry in the pulleys (SavedMenuItem) instead of "Bookmarks (n)" plus
// another for the favorites. Opens on the tab used last, or on the one that
// has entries (both: Favorites). Decisions: DESIGN.md, Gemini review 18 Dec.
Page {
    id: page
    objectName: "savedPage"

    // 0 Favorites, 1 Bookmarks; -1 = decide when the page is made
    property int startTab: -1
    property int tab: 0

    Component.onCompleted: {
        var t = startTab
        if (t < 0) {
            var last = core.setting("saved.tab", "")
            t = last === "1" ? 1 : (last === "0" ? 0 : -1)
            // The tab used last may be empty now: the other one then
            if (t === 0 && core.favoriteCount === 0 && core.bookmarkCount > 0) {
                t = 1
            } else if (t === 1 && core.bookmarkCount === 0 && core.favoriteCount > 0) {
                t = 0
            } else if (t < 0) {
                t = (core.favoriteCount === 0 && core.bookmarkCount > 0) ? 1 : 0
            }
        }
        tab = t
    }

    // (478) A new list with or without the key (an array in a property is never changed in place)
    function toggled(keys, key) {
        var wanted = key === "" ? "none" : key
        var kept = keys.filter(function(k) { return k !== wanted })
        return kept.length === keys.length ? kept.concat([wanted]) : kept
    }

    function chooseTab(index) {
        endSelect()         // (490)
        tab = index
        core.setSetting("saved.tab", "" + index)
    }

    CountdownPopup {
        id: remorse
    }

    // (490) The selections of both tabs: kind "fav" (episode ids; "Remove", "Move") or "marks"
    // (bookmark ids; "Delete" takes the marked bookmarks, "Move" their whole episodes)
    readonly property bool selectMode: marks.active
    readonly property bool favSelecting: selectMode && tab === 0
    property bool _inDialog: false
    SelectionState {
        id: marks
        allKeys: function() {
            if (marks.kind === "marks") return bookmarkList.markKeys()
            return favorites.unfoldedEpisodeIds(favoriteList.closedFolders)
        }
        onMarked: {
            if (marks.kind === "marks") {
                appWindow.showHint("selectRangeMarks", qsTr("Press and hold another bookmark to mark all bookmarks in between"), page, true)
            } else {
                appWindow.showHint("selectRange", qsTr("Press and hold another episode to mark all episodes in between"), page, true)
            }
        }
    }
    // The episodes "Move" takes
    readonly property var moveIds: {
        marks.selected
        bookmarkList.bookmarkList
        bookmarkList.closedFolders
        if (!marks.active || marks.count === 0) return []
        return marks.kind === "marks" ? bookmarkList.episodesOf(marks.selected) : marks.visibleKeys()
    }
    function startSelect(kind, ids) {
        favoriteList._keepTop = false
        bookmarkList._keepTop = false
        appWindow.collapsePlayerBar()
        marks.begin(kind, ids)
    }
    function endSelect() {
        marks.end()
    }
    // Rows gone (deleted elsewhere, filter, search, folder folded): their marks go
    function pruneSelection() {
        if (!selectMode) return
        if (tab === 0 ? favorites.count === 0 : bookmarkList.bookmarkList.length === 0) endSelect()
        else marks.prune()
    }
    function removeSelected() {
        var ids = marks.visibleKeys()
        if (ids.length === 0) return
        var favorite = marks.kind === "fav"
        var text = favorite ? qsTr("Removing %n favorites", "", ids.length)
                            : qsTr("Deleting %n bookmarks", "", ids.length)
        endSelect()
        remorse.run(text, function() {
            if (favorite) core.removeFavorites(ids)
            else core.removeBookmarks(ids)
        }, undefined, (favorite ? "favorites " : "bookmarks ") + ids.join(","))
    }
    function moveSelected() {
        var ids = page.moveIds
        if (ids.length === 0) return
        _inDialog = true
        var choice = pageStack.push(Qt.resolvedUrl("FavoriteFolderChoicePage.qml"), { episodeIds: ids })
        choice.chosen.connect(function(key) {
            page.endSelect()
            core.moveSavedSeveral(ids, key)
        })
    }
    // Leaving the page ends the selection (not for the folder choice over it)
    onStatusChanged: {
        if (status === PageStatus.Inactive && selectMode && !_inDialog) {
            endSelect()
        } else if (status === PageStatus.Active) {
            _inDialog = false
        }
    }

    EpisodeListModel {
        id: favorites
        filter: EpisodeListModel.Favorites
        // (490)
        onCountChanged: page.pruneSelection()
        onRowsRemoved: page.pruneSelection()
        onModelReset: page.pruneSelection()
        onDataChanged: page.pruneSelection()    // a favorite moved into a folded folder
        onFolderKeyChanged: if (page.selectMode) marks.anchorId = -1
    }

    // Title and the two tabs; at the top of both lists, so the lists keep
    // their own place when the tab changes
    Component {
        id: tabHeader
        Column {
            width: page.width
            PageHeader {
                title: qsTr("Saved")
                description: {
                    var parts = []
                    if (core.favoriteCount > 0) {
                        parts.push(qsTr("%n favorites", "", core.favoriteCount))
                    }
                    if (core.bookmarkCount > 0) {
                        parts.push(qsTr("%n bookmarks", "", core.bookmarkCount))
                    }
                    return parts.join(" · ")
                }
            }
            Row {
                width: parent.width
                Repeater {
                    model: [qsTr("Favorites"), qsTr("Bookmarks")]
                    delegate: BackgroundItem {
                        width: parent.width / 2
                        height: Theme.itemSizeSmall
                        onClicked: page.chooseTab(index)
                        Label {
                            anchors {
                                left: parent.left
                                right: parent.right
                                margins: Theme.paddingSmall
                                verticalCenter: parent.verticalCenter
                            }
                            horizontalAlignment: Text.AlignHCenter
                            truncationMode: TruncationMode.Fade
                            text: modelData
                            font.pixelSize: Theme.fontSizeSmall
                            font.bold: page.tab === index
                            color: page.tab === index || highlighted ? Theme.highlightColor : Theme.primaryColor
                        }
                        // The tab shown: a line under it (not only a color)
                        Rectangle {
                            anchors {
                                left: parent.left
                                right: parent.right
                                bottom: parent.bottom
                            }
                            height: Math.max(2, Theme.paddingSmall / 2)
                            visible: page.tab === index
                            color: Theme.highlightColor
                        }
                    }
                }
            }
        }
    }

    // (457) The favorites' header: title and tabs, under them the folder filter (from two
    // folders on)
    Component {
        id: favoriteHeader
        Column {
            width: favoriteList.width
            Loader {
                width: parent.width
                sourceComponent: tabHeader
            }
            ComboBox {
                id: folderBox
                enabled: !page.favSelecting     // (490) a long menu opens a page: the selection would end
                visible: favoriteList.folderChoices.length > 1
                width: parent.width
                label: qsTr("Folder")
                Component.onCompleted: currentIndex = favoriteList.choiceIndex()
                Connections {
                    target: favoriteList
                    onFolderChoicesChanged: folderBox.currentIndex = favoriteList.choiceIndex()
                }
                Connections {
                    target: favorites
                    onFolderKeyChanged: folderBox.currentIndex = favoriteList.choiceIndex()
                }
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("All folders")
                        onClicked: favorites.folderKey = ""
                    }
                    Repeater {
                        model: favoriteList.folderChoices
                        MenuItem {
                            text: (modelData.key === "" ? qsTr("No folder") : modelData.name) + " (" + modelData.count + ")"
                            onClicked: favorites.folderKey = modelData.key === "" ? "none" : modelData.key
                        }
                    }
                }
            }
        }
    }

    // --- Favorites ---
    SilicaListView {
        id: favoriteList
        visible: page.tab === 0
        // Opens at the top with the page header (as the other lists)
        currentIndex: -1
        property bool _keepTop: true
        onMovementStarted: _keepTop = false
        onContentHeightChanged: if (_keepTop) positionViewAtBeginning()
        onOriginYChanged: if (_keepTop) positionViewAtBeginning()
        Component.onCompleted: { positionViewAtBeginning(); refreshNotQueued() }
        anchors.fill: parent
        anchors.bottomMargin: appWindow.playerBarHeight + selectBar.height
        anchors.rightMargin: appWindow.playerPanelWidth
        clip: true
        model: favorites
        cacheBuffer: height
        header: favoriteHeader
        // (457) Sections by folder (the model gives them from two folders on); the first row
        // of a section carries its header itself (as the Downloads page, Qt 5.6)
        section.property: "section"
        section.criteria: ViewSection.FullString

        // (478) Folded folders ("none" = no folder); remembered
        property var closedFolders: JSON.parse(core.setting("saved.closed.0", "[]"))
        function toggleFolder(key) {
            closedFolders = page.toggled(closedFolders, key)
            page.pruneSelection()       // (490) nothing marked in a folded folder
            core.setSetting("saved.closed.0", JSON.stringify(closedFolders))
        }
        function countOf(key) {
            for (var i = 0; i < folderChoices.length; i++) {
                if (folderChoices[i].key === key) {
                    return folderChoices[i].count
                }
            }
            return 0
        }

        // The folders to choose from: those holding favorites and the own ones
        property var folderChoices: core.savedFolders(false, 0)
        // Row of the chosen folder in the box (0 = all folders)
        function choiceIndex() {
            if (favorites.folderKey === "") {
                return 0
            }
            var want = favorites.folderKey === "none" ? "" : favorites.folderKey
            for (var i = 0; i < folderChoices.length; i++) {
                if (folderChoices[i].key === want) {
                    return i + 1
                }
            }
            return 0
        }
        function refreshFolders() {
            // Only a real change is assigned (the box's menu is rebuilt by it)
            var fresh = core.savedFolders(false, 0)
            if (JSON.stringify(fresh) !== JSON.stringify(folderChoices)) {
                folderChoices = fresh
            }
            // The chosen folder has no favorites any more (and is not an own one): all again
            if (favorites.folderKey !== "" && choiceIndex() === 0) {
                favorites.folderKey = ""
            }
        }

        // Favorites not in the playlist yet (the pulley entry only when there are)
        property int notQueued: 0
        function refreshNotQueued() {
            notQueued = core.favoritesNotQueued()
        }
        Connections {
            target: core
            onQueueChanged: favoriteList.refreshNotQueued()
            onFavoritesChanged: { favoriteList.refreshNotQueued(); favoriteList.refreshFolders() }
            onSavedFoldersChanged: favoriteList.refreshFolders()      // (458) the folders of both pages
        }
        Connections {
            target: favorites
            onCountChanged: favoriteList.refreshNotQueued()
        }

        PullDownMenu {
            // (490) Selection mode: only the quick selections
            MenuItem {
                visible: page.favSelecting
                text: qsTr("Invert selection")
                onClicked: marks.invert()
            }
            MenuItem {
                visible: page.favSelecting
                text: qsTr("Select all")
                onClicked: marks.selectAll()
            }
            // (457, 458) The folders for saved items alone
            MenuItem {
                visible: !page.favSelecting
                text: qsTr("Manage folders")
                onClicked: pageStack.push(Qt.resolvedUrl("FavoriteFoldersPage.qml"))
            }
            MenuItem {
                visible: !page.favSelecting
                text: qsTr("New folder …")
                onClicked: appWindow.newSavedFolder()
            }
            // (461) Export as a text file, read such a file back in
            MenuItem {
                visible: !page.favSelecting
                text: qsTr("Export and import …")
                onClicked: pageStack.push(Qt.resolvedUrl("SavedExportPage.qml"), { folderKey: favorites.folderKey })
            }
            // (490)
            MenuItem {
                visible: favorites.count > 1 && !page.favSelecting
                text: qsTr("Select …")
                onDelayedClick: page.startSelect("fav", [])
            }
            MenuItem {
                visible: favoriteList.notQueued > 0 && !page.favSelecting
                text: qsTr("Add all to playlist")
                onClicked: {
                    // A long list does not flood the playlist by a slip: a countdown from 10 on
                    // (458, review) With a folder chosen: the episodes of that folder
                    var fk = favorites.folderKey
                    if (fk !== "") {
                        var m = core.folderNotQueued(fk, 0)
                        if (m > 0) {
                            appWindow.addFolderToPlaylist(fk, 0, m)
                        }
                        return
                    }
                    var n = favoriteList.notQueued
                    if (n >= 10) {
                        remorse.run(qsTr("Adding %n favorites to the playlist", "", n),
                                        function() { core.queueAddFavorites() })
                    } else {
                        core.queueAddFavorites()
                    }
                }
            }
        }

        delegate: Column {
            id: favBlock
            width: favoriteList.width
            readonly property string sec: ListView.section
            readonly property bool startsSection: sec !== "" && ListView.previousSection !== sec
            // One folder alone has no header, so nothing to unfold it again
            readonly property bool closed: sec !== "" && favoriteList.closedFolders.indexOf(
                                               model.favoriteFolder === "" ? "none" : model.favoriteFolder) >= 0
            // (458) The header of a folder, with its menu
            FolderHeader {
                visible: favBlock.startsSection
                width: parent.width
                contentHeight: visible ? Theme.itemSizeExtraSmall : 0
                folderKey: model.favoriteFolder
                folderName: model.favoriteFolderName
                scope: 0
                closed: favBlock.closed
                menuEnabled: !page.favSelecting
                count: visible ? favoriteList.countOf(folderKey) : 0
                onToggled: {
                    favoriteList._keepTop = false
                    favoriteList.toggleFolder(folderKey)
                }
                onMenuOpenChanged: if (menuOpen) favoriteList._keepTop = false
            }
            EpisodeDelegate {
                visible: !favBlock.closed
                width: parent.width
                showMarkPlayed: false
                onMenuOpenChanged: if (menuOpen) favoriteList._keepTop = false
                // (490)
                listSelect: true
                selectMode: page.favSelecting
                selected: page.favSelecting && marks.selected[model.episodeId] === true
                onSelectStart: page.startSelect("fav", [model.episodeId])
                onSelectToggled: marks.toggle(model.episodeId)
                onSelectRange: marks.range(model.episodeId)
            }
        }

        ViewPlaceholder {
            enabled: favorites.count === 0
            text: favorites.folderKey !== "" ? qsTr("No favorites in this folder") : qsTr("No favorites")
            hintText: favorites.folderKey !== ""
                      ? qsTr("Move favorites here with \"Sort into Saved …\" in their menu")
                      : qsTr("Mark an episode with \"Add to favorites\" in its menu")
        }

        VerticalScrollDecorator {}
    }

    // --- Bookmarks ---
    BookmarkList {
        id: bookmarkList
        visible: page.tab === 1
        topHeader: tabHeader
        // (490)
        selection: marks
        bottomRoom: selectBar.height
        onSelectRequested: page.startSelect("marks", ids)
        onBookmarkListChanged: page.pruneSelection()
        onClosedFoldersChanged: page.pruneSelection()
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
        count: marks.count
        actionText: marks.kind === "marks" ? qsTr("Delete %1").arg(marks.count) : qsTr("Remove %1").arg(marks.count)
        destructive: true
        secondText: marks.kind === "marks" ? qsTr("Move %n episodes", "", page.moveIds.length)
                                           : qsTr("Move %1").arg(page.moveIds.length)
        secondEnabled: page.moveIds.length > 0
        onTriggered: page.removeSelected()
        onSecondTriggered: page.moveSelected()
        onCancelled: page.endSelect()
    }
}
