// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (348) The context menu of an episode - one for every list (EpisodeDelegate,
// search results, later the bookmarks page), so the items and their order
// stay the same everywhere. `ep` is anything with the episode's status:
// the row's `model` in a list, or core.episodeStatus(id) elsewhere.
ContextMenu {
    id: menu

    property var ep: ({})
    // "Set aside" (only on New episodes, view "New")
    property bool setAsideOffered: false
    property bool inPlaylist: false
    // Downloads page: file before status, selection items
    property bool selectable: false
    property bool showMarkOlder: false
    property bool showPodcastTitle: true
    // (460) false on the page Saved: a favorite is kept at hand, played or not
    property bool showMarkPlayed: true
    readonly property bool isCurrent: ep !== undefined && ep !== null
                                      && appWindow.player.episodeId === ep.episodeId
    signal selectStart()
    signal selectPodcast()
    // (review 348) The episode is gone (e.g. removed by a sync while the
    // search results were shown): no actions on it
    readonly property bool known: ep !== undefined && ep !== null && ep.episodeId > 0
    // (435, device test) Keep state from the core (the list's "kept" role is only a hint)
    readonly property var keepInfo: known && ep.downloaded ? core.episode(ep.episodeId) : ({})
    MenuItem {
        visible: !menu.known
        enabled: false
        text: qsTr("This episode is no longer there")
    }

    // (384, Thomas 22 Nov) A running download: first in the menu (it was
    // among the file items further down)
    MenuItem {
        visible: menu.known && (ep.downloading)
        text: qsTr("Cancel download")
        onClicked: core.userCancelDownload(ep.episodeId)
    }

    // (304, Thomas 13 Nov: first item) (253, usability audit #35) Out of "New episodes" without
    // pretending it was heard: only the "new" flag goes
    MenuItem {
        visible: menu.known && (menu.setAsideOffered && ep.isNew === true && !ep.played)
        text: qsTr("Set aside")
        onClicked: core.removeFromNew(ep.episodeId)
    }
    // Playlist and (475) own lists
    readonly property int queueListId: known ? core.queueList(ep.episodeId) : -1
    // (475) "Play next" = right after the episode playing, in the list that runs (else in the
    // playlist); not for one that is there already - there it is dragged
    MenuItem {
        // Without a player nothing runs: an episode of an own list stays where it is
        visible: menu.known && (!menu.isCurrent && menu.queueListId !== core.playNextList()
                                && !(menu.queueListId > 0 && appWindow.player.episodeId <= 0))
        text: qsTr("Play next")
        onClicked: core.queueAddPlaced(ep.episodeId, true)
    }
    MenuItem {
        visible: menu.known && (!menu.inPlaylist && !ep.queued)
        text: qsTr("Add to end of playlist")
        onClicked: core.queueAddPlaced(ep.episodeId, false)
    }
    // (334, forum 16 Nov) ➕ with the other download choice: steer
    // "playlist" and "download" apart without the setting. Where ➕
    // puts it (end or next), only for episodes not downloaded
    MenuItem {
        visible: menu.known && (!menu.inPlaylist && !ep.queued && ep.downloaded !== true && ep.downloading !== true && ep.local !== true)
        text: core.setting("playlist.download", "1") === "1" ? qsTr("Add to playlist without downloading")
                                                             : qsTr("Add to playlist and download")
        onClicked: core.queueAddDefaultOtherDownload(ep.episodeId)
    }
    MenuItem {
        visible: menu.known && core.listCount > 0
        text: menu.queueListId >= 0 ? qsTr("Move to list …") : qsTr("Add to list …")
        onClicked: appWindow.chooseList(ep.episodeId, ep.title || "")
    }
    MenuItem {
        visible: menu.known && (ep.queued)
        text: menu.queueListId > 0 ? qsTr("Remove from list") : qsTr("Remove from playlist")
        onClicked: core.queueRemove(ep.episodeId)
    }
    // (277) Lets go of the pin of this episode alone
    MenuItem {
        visible: menu.known && (ep.queued && ep.pinned === true)
        text: qsTr("Release pin")
        onClicked: core.queueUnpin(ep.episodeId)
    }
    // (445) The heart: the whole episode, kept for later; a favorite is not deleted by
    // the automatic clean-up (a bookmark is a place in the episode, set in the player)
    MenuItem {
        visible: menu.known
        text: ep.favorite === true ? qsTr("Remove from favorites") : qsTr("Add to favorites")
        onClicked: core.setFavorite(ep.episodeId, ep.favorite !== true)
    }
    // (457) A favorite goes into a folder (default: the folder of its podcast)
    MenuItem {
        visible: menu.known && (ep.favorite === true || (ep.bookmarkCount || 0) > 0)
        text: qsTr("Sort into Saved …")      // (482) not the folder of the podcast
        onClicked: pageStack.push(Qt.resolvedUrl("pages/FavoriteFolderChoicePage.qml"),
                                  { episodeId: ep.episodeId, episodeTitle: ep.title || "" })
    }
    // (314) Status before the file (Gemini 14 Nov: with ➕ loading by
    // itself "Download" is rare, marking as played is the clean-up);
    // on the Downloads page (selectable) the file comes first, the
    // status follows below.
    // Status; started episodes offer both: finish them or start
    // over (22)
    MenuItem {
        visible: menu.known && menu.showMarkPlayed && (!menu.selectable && !ep.played)
        text: qsTr("Mark as played")
        onClicked: {
            if (menu.isCurrent) {
                appWindow.player.pause()
            }
            core.markPlayed(ep.episodeId)
        }
    }
    MenuItem {
        visible: menu.known && menu.showMarkPlayed && (!menu.selectable && (ep.played || ep.inProgress))
        text: qsTr("Mark as unplayed")
        onClicked: {
            if (menu.isCurrent) {
                appWindow.player.pause()
                appWindow.player.seek(0)
            }
            core.markUnplayed(ep.episodeId)
        }
    }
    // Catching up in the middle of a podcast (53); countdown in the
    // app window (not in this menu)
    // (320) Only where the list runs by publication date (podcast
    // page, New episodes): "older" means the feed's date, and it
    // reaches episodes the page may not show
    MenuItem {
        visible: menu.known && (menu.showMarkOlder && ep.book !== true)
        text: qsTr("Mark older ones as played")
        onClicked: appWindow.remorseMarkOlderPlayed(ep.episodeId)
    }
    // File
    MenuItem {
        visible: menu.known && (!ep.downloaded && !ep.downloading && ep.local !== true)
        text: qsTr("Download")
        onClicked: appWindow.requestDownload(ep.episodeId)
    }
    MenuItem {
        visible: menu.known && (ep.downloaded)
        text: qsTr("Delete download")
        // The countdown and its action live in the app window: a
        // function created in this menu loses its context when the
        // menu is destroyed - the countdown ran, the row went blank,
        // but nothing was deleted (25)
        onClicked: appWindow.remorseDeleteDownload(ep.episodeId)
    }
    // (435, device test: looked for here, it was only in the episode page's pulley)
    MenuItem {
        visible: menu.known && menu.keepInfo.downloaded === true && menu.keepInfo.kept !== true
        text: qsTr("Keep download …")
        onClicked: appWindow.askKeep(ep.episodeId)
    }
    MenuItem {
        visible: menu.known && menu.keepInfo.kept === true && core.canStopKeeping(ep.episodeId)
        text: qsTr("Stop keeping …")
        onClicked: appWindow.askStopKeeping(ep.episodeId)
    }
    // (313) Starts the selection mode with this row marked; (314)
    // named after what it is for. "… of this podcast": all its
    // downloads marked, to look over before "Delete"
    MenuItem {
        visible: menu.known && (menu.selectable && ep.downloaded)
        text: qsTr("Delete several …")
        onClicked: menu.selectStart()
    }
    MenuItem {
        visible: menu.known && (menu.selectable && ep.downloaded)
        text: qsTr("Delete all of this podcast …")
        onClicked: menu.selectPodcast()
    }
    // (314) Status on the Downloads page: after the file
    MenuItem {
        visible: menu.known && (menu.selectable && !ep.played)
        text: qsTr("Mark as played")
        onClicked: {
            if (menu.isCurrent) {
                appWindow.player.pause()
            }
            core.markPlayed(ep.episodeId)
        }
    }
    MenuItem {
        visible: menu.known && (menu.selectable && (ep.played || ep.inProgress))
        text: qsTr("Mark as unplayed")
        onClicked: {
            if (menu.isCurrent) {
                appWindow.player.pause()
                appWindow.player.seek(0)
            }
            core.markUnplayed(ep.episodeId)
        }
    }
    // Other. (156) Its podcast is not subscribed (147)
    MenuItem {
        visible: menu.known && (ep.provisional === true)
        text: qsTr("Subscribe to the podcast")
        onClicked: appWindow.subscribeWithFolder(core.podcast(ep.podcastId).url || "", ep.podcastTitle || "")
    }
    // (256) Where the podcast name is shown - not on its own page
    MenuItem {
        visible: menu.known && (menu.showPodcastTitle)
        text: ep.book === true ? qsTr("Show book") : qsTr("Show podcast")
        onClicked: pageStack.push(appWindow.podcastPage(ep.podcastId), { podcastId: ep.podcastId })
    }
    // (83, 259) Link, file or download: the share page
    MenuItem {
        visible: menu.known && ep.local !== true
        text: qsTr("Share …")
        onClicked: pageStack.push(Qt.resolvedUrl("pages/ShareChoicePage.qml"), { episodeId: ep.episodeId })
    }
}
