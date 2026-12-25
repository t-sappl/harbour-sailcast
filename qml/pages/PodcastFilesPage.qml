// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (1.7, build 405) The files of one podcast, moved here from the podcast
// settings (Thomas 30 Nov: the settings page was over three screens long):
// the download location, the folder on the memory card, where the files lie,
// move, rescan (with the file name it looks for), playlist and cover for other
// players. The settings page keeps one row "Files" that opens this page.
Page {
    id: page
    objectName: "podcastFilesPage"
    // No player bar over the buttons (the podcast settings are in the list of PlayerBar.qml)
    readonly property bool hidesPlayerBar: true

    property int podcastId: 0
    property string podcastTitle: ""

    // (398) Move downloads: what can be moved, the running move
    readonly property var moveInfo: locationRevision >= 0 ? core.moveInfo(podcastId) : ({})
    property var move: core.moveStatus
    readonly property bool moving: move.running === true && (move.podcasts || []).indexOf(podcastId) >= 0
    property var podcast: core.podcast(podcastId)
    // (388, SD step 4) Files of this podcast that are no longer on the card
    property var cardNotice: core.cardNoticeFor(podcastId)
    // The card is looked at when the page opens (a folder renamed on a PC)
    Component.onCompleted: core.verifyCardNow()
    // The file name the rescan looks for (the newest episode as an example)
    readonly property string exampleName: locationRevision >= 0 ? core.exampleFileName(podcastId) : ""

    // (390b) A data change while the page was not shown: refreshed when it
    // becomes active again
    property bool _dataStale: false
    onStatusChanged: {
        if (status === PageStatus.Active && _dataStale) {
            _dataStale = false
            podcast = core.podcast(podcastId)
        }
        // (398b) Back from the confirmation with the move running: its progress in view
        if (status === PageStatus.Active && moving) {
            showMoveTimer.restart()
        }
    }
    onMovingChanged: if (moving && status === PageStatus.Active) showMoveTimer.restart()
    function showMoveSection() {
        if (!page.moving) {
            return
        }
        var top = moveSection.mapToItem(column, 0, 0).y
        if (top < flick.contentY || top + moveSection.height > flick.contentY + flick.height) {
            flick.contentY = Math.max(0, Math.min(top - Theme.paddingLarge, flick.contentHeight - flick.height))
        }
    }

    Connections {
        target: core
        onDataSettled: {
            // (390b) Only while the page is shown; else once when it comes back
            if (page.status !== PageStatus.Active) {
                page._dataStale = true
                return
            }
            page.podcast = core.podcast(page.podcastId)
        }
        onCardNoticesChanged: page.cardNotice = core.cardNoticeFor(page.podcastId)
        onVanishedChanged: page.vanished = core.vanishedFor(page.podcastId)
        onRemovableCardsChanged: page.locationRevision++
        onMoveStatusChanged: {
            var wasMoving = page.moving
            page.move = core.moveStatus
            if (wasMoving && !page.moving) {
                page.locationRevision++
            }
        }
    }

    function key(name) {
        return "podcast." + podcastId + "." + name
    }

    // (211) Download location; (392) "podcast.<id>.location": "phone",
    // "music", "card", empty = global (before 392: "podcast.<id>.inMusic")
    readonly property string ownLocation: {
        locationRevision
        var own = core.setting(key("location"), "")
        if (own === "phone" || own === "music" || own === "card") {
            return own
        }
        var old = core.setting(key("inMusic"), "")
        return old === "1" ? "music" : (old === "0" ? "phone" : "")
    }
    readonly property string globalLocation: locationRevision >= 0 ? core.locationOf(0) : "phone"
    readonly property string location: ownLocation !== "" ? ownLocation : globalLocation
    // (401b) The folder on the card (changed in Settings -> Downloads)
    readonly property string cardFolderName: locationRevision >= 0 ? core.cardFolder() : ""
    // (416) Where "Music folder" downloads of this podcast go ("Music/Podcasts/<folder>")
    readonly property string musicFolder: locationRevision >= 0 ? core.musicFolderOf(podcastId) : ""
    // (401b) The folders the downloads lie in (several: an earlier card folder, ...)
    readonly property var folders: locationRevision >= 0 ? core.podcastFolders(podcastId) : []
    readonly property bool hasEarlierFolder: {
        for (var i = 0; i < folders.length; i++) {
            if (folders[i].earlier === true) {
                return true
            }
        }
        return false
    }
    readonly property bool globalInMusic: globalLocation === "music"
    // (401d) The section "Files": with a visible folder (Music folder, memory
    // card) also without downloads ("Playlist and cover" can be set before
    // the first one)
    readonly property bool filesVisible: {
        locationRevision
        return core.podcastHasExternalFiles(podcastId) || folders.length > 0
               || (podcast.downloadedCount || 0) > 0 || (vanished.removed || 0) > 0
    }
    // (401d) "Rescan folder": with files or entries; (401e) also without
    // downloads in the Music folder and on the memory card - files put in by
    // hand are linked by the naming scheme
    readonly property bool rescanVisible: {
        locationRevision
        return folders.length > 0 || (podcast.downloadedCount || 0) > 0
               || (vanished.removed || 0) > 0 || location === "music" || location === "card"
    }
    // (401d) A path as short as it helps: the memory card without its mount
    // point, the home folder as "~" (a tap on the row copies the full path)
    function shortPath(path) {
        var card = /^\/run\/media\/[^\/]+\/[^\/]+\/(.+)$/.exec(path)
        if (card) {
            return card[1]
        }
        var home = /^\/home\/[^\/]+\/(.+)$/.exec(path)
        return home ? "~/" + home[1] : path
    }
    // (392) Where the files of this podcast lie, and the card's state
    readonly property var storage: locationRevision >= 0 ? core.podcastStorage(podcastId) : ({})
    property var vanished: core.vanishedFor(podcastId)
    readonly property bool cardOffered: locationRevision >= 0
                                        && (location === "card" || core.cardChoice().used === true
                                            || core.removableCards().length > 0)
    function locationName(value) {
        return value === "music" ? qsTr("Music folder")
             : value === "card" ? qsTr("Memory card") : qsTr("Phone (hidden)")
    }
    // (375) Playlist and cover for other players ("podcast.<id>.playlist":
    // "1", "0", empty = global)
    readonly property string playlistSetting: { locationRevision; return core.setting(key("playlist"), "") }
    readonly property bool globalPlaylist: core.setting("folders.playlist", "1") === "1"
    // (410, Thomas 1 Dez) After the location of this podcast was changed: the
    // question "move the downloads?" right away (the move dialog; "Later" =
    // back), not only as a section further down the page. Nothing if there is
    // nothing to move or it cannot start now (card out, a download running).
    function offerMoveSoon() {
        offerMoveTimer.restart()
    }
    Timer {
        id: offerMoveTimer
        interval: 400
        onTriggered: {
            if (page.status !== PageStatus.Active || page.moving) {
                return
            }
            var list = core.misplacedDownloads(page.podcastId)
            for (var i = 0; i < list.length; i++) {
                if ((list[i].blocked || "") === "" && list[i].count > 0) {
                    pageStack.push(Qt.resolvedUrl("MoveDownloadsDialog.qml"),
                                   { podcastId: page.podcastId, entries: list })
                    return
                }
            }
        }
    }

    // (217) Re-evaluates the "move downloads" button
    property int locationRevision: 0
    Connections {
        target: core
        onSettingsChanged: page.locationRevision++
        onDataSettled: page.locationRevision++
    }


    RemorsePopup {
        id: remorse
    }

    SilicaFlickable {
        id: flick
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge
        // (398b) The running move in view (after the layout of the new state)
        Timer {
            id: showMoveTimer
            interval: 50
            onTriggered: page.showMoveSection()
        }

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Download location")
                description: page.podcast.title || page.podcastTitle
            }

            // (211) Download location per podcast, as the global choice;
            // (392) with the memory card
            ComboBox {
                id: locationBox
                // (398, 17.1) Not while its downloads are being moved
                enabled: !page.moving
                label: qsTr("Download location")
                // (416, Thomas 5 Dec) "Music folder": the real folder (always in
                // Music/Podcasts, also with an own archive folder)
                description: page.location === "card"
                             ? qsTr("For new downloads, visible to other apps. Without the card nothing is downloaded.")
                             : page.location === "music"
                             ? qsTr("For new downloads: %1 (video episodes: Videos/Podcasts), visible to other apps, also the music player. To keep the episodes there, set \"Delete played downloads\" in the podcast settings to \"Never\".").arg(page.musicFolder)
                             : qsTr("For new downloads. Music/Podcasts/<podcast> (video episodes: Videos/Podcasts/<podcast>) is visible to other apps, also the music player. To keep the episodes there, set \"Delete played downloads\" in the podcast settings to \"Never\".")
                currentIndex: page.ownLocation === "phone" ? 1
                            : page.ownLocation === "music" ? 2
                            : page.ownLocation === "card" ? 3 : 0
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("As set globally (%1)").arg(page.locationName(page.globalLocation))
                        onClicked: { core.setPodcastLocation(page.podcastId, ""); page.offerMoveSoon() }
                    }
                    MenuItem {
                        text: qsTr("Phone (hidden)")
                        onClicked: { core.setPodcastLocation(page.podcastId, "phone"); page.offerMoveSoon() }
                    }
                    MenuItem {
                        text: qsTr("Music folder")
                        onClicked: { core.setPodcastLocation(page.podcastId, "music"); page.offerMoveSoon() }
                    }
                    MenuItem {
                        visible: page.cardOffered
                        text: qsTr("Memory card")
                        onClicked: { core.setPodcastLocation(page.podcastId, "card"); page.offerMoveSoon() }
                    }
                }
            }

            // (401d, Thomas 27 Nov) The folder on the memory card is one for
            // all podcasts: only shown here, with a jump to where it is changed
            // (Settings -> Downloads: the same dialog, lock and move as before)
            ValueButton {
                rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2    // (482) room for the arrow
                // (401f, test 4.359) Only for a podcast on the card or with files there,
                // not for every podcast that merely follows a global "Memory card"
                visible: page.location === "card" || (page.storage.cardCount || 0) > 0
                label: qsTr("Folder on the memory card")
                value: page.cardFolderName
                description: qsTr("Shared by all podcasts. Change in Settings → Downloads and storage.")
                onClicked: pageStack.push(Qt.resolvedUrl("SettingsDownloadsPage.qml"), { toCardFolder: true })
                PageArrow {}
            }

            // (401d, Thomas 27 Nov) The files of this podcast: where they lie,
            // what is in an earlier folder, move, rescan, playlist and cover
            SectionHeader {
                visible: page.filesVisible
                text: qsTr("Downloaded files")
            }

            // (392) Where the downloads of this podcast are now
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                visible: text.length > 0
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.primaryColor
                text: {
                    var st = page.storage
                    var parts = []
                    if ((st.phoneCount || 0) > 0) {
                        parts.push(qsTr("On the phone: %1 (%2)").arg(st.phoneCount)
                                   .arg(TimeFormat.size(st.phoneBytes, qsTr("%1 MB"), qsTr("%1 GB"))))
                    }
                    if ((st.musicCount || 0) > 0) {
                        parts.push(qsTr("In the Music folder: %1 (%2)").arg(st.musicCount)
                                   .arg(TimeFormat.size(st.musicBytes, qsTr("%1 MB"), qsTr("%1 GB"))))
                    }
                    if ((st.cardCount || 0) > 0) {
                        parts.push(qsTr("On the memory card: %1 (%2)").arg(st.cardCount)
                                   .arg(TimeFormat.size(st.cardBytes, qsTr("%1 MB"), qsTr("%1 GB")))
                                   + (st.cardMissing ? " – " + qsTr("card not available") : ""))
                    }
                    if (page.location === "card" && st.cardMissing) {
                        parts.push(qsTr("Memory card not available – downloads of this podcast wait for it"))
                    } else if (page.location === "card" && st.cardReadOnly) {
                        parts.push(qsTr("The memory card is read-only – nothing can be downloaded to it"))
                    }
                    return parts.join("\n")
                }
            }

            // (374) Where the files lie: the real folder, a tap copies the path;
            // (401b, Thomas 27 Nov) one row per folder when the files lie in
            // several ("3 in …/Podcasts/X"), an earlier card folder marked
            Repeater {
                model: page.folders
                BackgroundItem {
                    id: folderItem
                    width: column.width
                    height: folderColumn.height + 2 * Theme.paddingSmall
                    onClicked: {
                        Clipboard.text = modelData.path
                        appWindow.showMessage(qsTr("Folder path copied"))
                    }
                    Column {
                        id: folderColumn
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        Label {
                            width: parent.width
                            text: page.folders.length > 1
                                  ? qsTr("%n in %1", "", modelData.count).arg(page.shortPath(modelData.path))
                                    + (modelData.earlier === true ? " · " + qsTr("earlier folder") : "")
                                  : page.shortPath(modelData.path)
                            wrapMode: Text.WrapAnywhere
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: folderItem.highlighted ? Theme.highlightColor : Theme.secondaryColor
                        }
                    }
                }
            }
            // (401e) The hint once under the folders (there can be several)
            Label {
                visible: page.folders.length > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Tap to copy the folder path")
            }
            Item { width: 1; height: Theme.paddingMedium; visible: page.hasEarlierFolder }
            // (401b) Files left in an earlier card folder: the move below takes them
            // (401e) in the grey of the note about the episode in the player
            Label {
                visible: page.hasEarlierFolder
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Some episodes are in an earlier folder.")
            }

            // (217) Existing downloads in the other place: move them.
            // (398) Also to and from the memory card, in a worker: a line
            // what is not in place, the button (or why it cannot start), the
            // progress with "Stop" while it runs
            MoveSection {
                id: moveSection
                podcastId: page.podcastId
                info: page.moveInfo
                move: page.move
            }
            Item { width: 1; height: Theme.paddingMedium; visible: page.rescanVisible }

            // (392) Files added or removed outside Sailcast; (401d) also without
            // downloads in the Music folder (see rescanVisible)
            ActionPill {
                kind: "secondary"
                x: Theme.horizontalPageMargin
                visible: page.rescanVisible
                text: qsTr("Rescan folder")
                onClicked: core.rescanFolder(page.podcastId)
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                visible: page.rescanVisible
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: page.location === "card"
                      ? qsTr("Finds files added or removed outside Sailcast, also in earlier folders.")
                      : qsTr("Finds files added or removed outside Sailcast.")
            }
            // (1.7, Thomas 30 Nov) The name the rescan looks for: nowhere in the
            // app before ("Where do I get <date> <title>.mp3 from?", test 4.359)
            Label {
                visible: page.rescanVisible && page.exampleName !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Files are recognized by this name (date = publication in UTC), for example:")
            }
            BackgroundItem {
                id: exampleItem
                visible: page.rescanVisible && page.exampleName !== ""
                width: column.width
                height: exampleLabel.height + 2 * Theme.paddingSmall
                onClicked: {
                    Clipboard.text = page.exampleName
                    appWindow.showMessage(qsTr("File name copied"))
                }
                Label {
                    id: exampleLabel
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.WrapAnywhere
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: exampleItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: page.exampleName
                }
            }
            Label {
                visible: page.rescanVisible && page.exampleName !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Tap to copy the file name")
            }
            VanishedNotice {
                podcastId: page.podcastId
                showTitle: false
                removed: page.vanished.removed || 0
                onRescanClicked: core.rescanFolder(page.podcastId)
                onDismissClicked: core.dismissVanished(page.podcastId)
            }

            // (388, SD step 4) Files of this podcast are no longer on the memory card
            CardMissingNotice {
                podcastId: page.podcastId
                showTitle: false
                missing: page.cardNotice.missing || 0
                total: page.cardNotice.total || 0
                folderMissing: page.cardNotice.folderMissing === true
                onRescanClicked: core.rescanCardEntries(page.podcastId)
                onRemoveClicked: remorse.execute(qsTr("Removing %n entries", "", missing),
                                                 function() { core.removeMissingCardEntries(page.podcastId) }, 5000)
            }

            // (375) Playlist and cover for other players, as the global switch;
            // only for podcasts with files outside the app's own folder
            Item {
                width: 1
                height: Theme.paddingLarge
                visible: { page.locationRevision; return core.podcastHasExternalFiles(page.podcastId) }
            }
            ComboBox {
                visible: {
                    page.locationRevision
                    return core.podcastHasExternalFiles(page.podcastId)
                }
                label: qsTr("Playlist and cover")
                description: qsTr("For other players: <podcast>.m3u8 and folder.jpg in the podcast folder. Files of your own are never changed.")
                currentIndex: page.playlistSetting === "1" ? 1 : (page.playlistSetting === "0" ? 2 : 0)
                menu: ContextMenu {
                    MenuItem {
                        text: page.globalPlaylist ? qsTr("As set globally (on)") : qsTr("As set globally (off)")
                        onClicked: {
                            core.setSetting(page.key("playlist"), "")
                            core.refreshFolderExtras(page.podcastId)
                        }
                    }
                    MenuItem {
                        text: qsTr("On")
                        onClicked: {
                            core.setSetting(page.key("playlist"), "1")
                            core.refreshFolderExtras(page.podcastId)
                        }
                    }
                    MenuItem {
                        text: qsTr("Off")
                        onClicked: {
                            core.setSetting(page.key("playlist"), "0")
                            core.refreshFolderExtras(page.podcastId)
                        }
                    }
                }
            }

            Item { width: 1; height: Theme.paddingLarge }
        }
    }
}
