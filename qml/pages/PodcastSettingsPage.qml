// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// Settings of one podcast (35): own speed, skip intro and outro. Stored as
// settings "podcast.<id>.rate/.skipIntro/.skipOutro" (0 = off / global),
// removed when unsubscribing. Changes apply at once (also to the episode
// playing now). Since 112 also an own name (column custom_title) and the
// automatic download ("podcast.<id>.autoDownload": "1", "0", empty = global),
// download location (211; 392: "podcast.<id>.location": phone, music, card, empty = global)
// and since 117 the clean-up ("podcast.<id>.cleanupDays": -1, 0, N, empty = global).
// Since 143 also the actions moved from the podcast page's pulley:
// download all, save in Music, login, support, unsubscribe.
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
                appWindow.timed("PodcastSettingsPage (back)", function() { page.podcast = core.podcast(page.podcastId) })
            }
        }
    }
    // (192) One width for all buttons (they were as wide as their text)
    readonly property real buttonWidth: Math.min(width - 2 * Theme.horizontalPageMargin, Theme.itemSizeHuge * 2.4)
    objectName: "podcastSettingsPage"

    property int podcastId: 0
    property string podcastTitle: ""
    // (398) Opened from the storage page ("Location settings"): scrolled to the location
    property bool showLocation: false
    // (398) Move downloads: what can be moved, the running move
    readonly property var moveInfo: locationRevision >= 0 ? core.moveInfo(podcastId) : ({})
    property var move: core.moveStatus
    readonly property bool moving: move.running === true && (move.podcasts || []).indexOf(podcastId) >= 0
    // (398b) What "Keep downloads …" and "Stop keeping …" would take
    readonly property var keepCounts: {
        page.locationRevision
        page.podcast
        return { keep: core.keepInfo(podcastId, 0, false).count || 0,
                 stop: core.keepInfo(podcastId, 0, true).count || 0 }
    }
    // Archive state and functions (50, moved here from the podcast page's
    // pulley)
    property var podcast: core.podcast(podcastId)
    readonly property bool archiving: core.archivingPodcastId === podcastId

    // (388, SD step 4) Files of this podcast that are no longer on the card
    property var cardNotice: core.cardNoticeFor(podcastId)
    // The card is looked at when the page opens (a folder renamed on a PC)
    Component.onCompleted: core.verifyCardNow()

    Connections {
        target: core
        onDataSettled: {
            // (390b) Only while the page is shown; else once when it comes back
            if (page.status !== PageStatus.Active) {
                page._dataStale = true
                return
            }
            appWindow.timed("PodcastSettingsPage podcast", function() { page.podcast = core.podcast(page.podcastId) })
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

    readonly property var speeds: [0, 0.8, 0.9, 1.0, 1.1, 1.2, 1.3, 1.5, 1.75, 2.0]
    readonly property var skipTimes: [0, 5, 10, 15, 20, 30, 45, 60, 90, 120]

    function key(name) {
        return "podcast." + podcastId + "." + name
    }

    function number(name) {
        var value = parseFloat(core.setting(key(name), "0"))
        return isNaN(value) ? 0 : value
    }

    function indexOf(list, value) {
        for (var i = 0; i < list.length; i++) {
            if (Math.abs(list[i] - value) < 0.01) {
                return i
            }
        }
        return 0
    }

    function speedText(value) {
        var decimals = Math.round(value * 100) % 10 === 0 ? 1 : 2
        return Number(value).toLocaleString(Qt.locale(), "f", decimals) + "×"
    }

    // Own name: stored when the field loses focus, on Enter and when the
    // page is left (the word being typed is committed first)
    function saveName() {
        Qt.inputMethod.commit()
        core.setPodcastTitle(podcastId, nameField.text)
    }

    onStatusChanged: {
        if (status === PageStatus.Deactivating) {
            saveName()
        }
        // (398b, Thomas 25 Nov) Back from the confirmation with the move
        // running: its progress in view (the page stood too high)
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

    // (275) Auto-Add to the playlist: "" = off, "end" or "top"; limit per update
    readonly property string autoAdd: core.setting(key("autoAdd"), "")
    readonly property string autoAddLimit: core.setting(key("autoAddLimit"), "3")
    readonly property string autoDownload: core.setting(key("autoDownload"), "")
    readonly property bool globalAutoDownload: core.setting("downloads.auto", "0") === "1"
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
    readonly property string playlistSetting: core.setting(key("playlist"), "")
    readonly property bool globalPlaylist: core.setting("folders.playlist", "1") === "1"
    // (217) Re-evaluates the "move downloads" button
    property int locationRevision: 0
    Connections {
        target: core
        onSettingsChanged: page.locationRevision++
        onDataSettled: page.locationRevision++
    }

    // Delete played downloads (117): -2 = as set globally (stored as "")
    readonly property var cleanupOptions: [-2, -1, 0, 1, 3, 7, 14, 30]
    readonly property string cleanupDays: core.setting(key("cleanupDays"), "")
    readonly property int globalCleanupDays: parseInt(core.setting("cleanup.days", "7"))

    function cleanupText(days) {
        return days < 0 ? qsTr("Never")
                        : (days === 0 ? qsTr("Right after listening") : qsTr("After %n days", "", days))
    }

    function store(name, value) {
        core.setSetting(key(name), value > 0 ? "" + value : "0")
        if (appWindow.player.podcastId === podcastId) {
            appWindow.player.reloadPodcastSettings()
        }
    }

    // Unsubscribe (143, before in the podcast page's pulley): back to the
    // page below the podcast page first - neither page may be in the way
    // while the podcast disappears
    // (366) Through the app window: a page about the downloads, or the
    // countdown; it pops this page and the podcast page itself
    function unsubscribe() {
        appWindow.askUnsubscribe(podcastId, (core.podcast(podcastId).title || ""))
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
        // (398) "Location settings" from the storage page: the location at the top
        Timer {
            running: page.showLocation && page.status === PageStatus.Active
            interval: 50
            onTriggered: {
                page.showLocation = false
                flick.contentY = Math.max(0, Math.min(locationBox.mapToItem(column, 0, 0).y - Theme.paddingLarge,
                                                      flick.contentHeight - flick.height))
            }
        }

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Podcast settings")
                description: page.podcast.title || page.podcastTitle
            }

            SectionHeader { text: qsTr("Name") }

            TextField {
                id: nameField
                width: parent.width
                label: qsTr("Name")
                placeholderText: page.podcast.feedTitle || page.podcastTitle
                // Set once, not bound: a list reload (dataChanged) while typing
                // would otherwise replace the typed text
                Component.onCompleted: text = page.podcast.customTitle || ""
                inputMethodHints: Qt.ImhNoAutoUppercase
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: {
                    page.saveName()
                    focus = false
                }
                onActiveFocusChanged: {
                    if (!activeFocus) {
                        page.saveName()
                    }
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: (page.podcast.customTitle || "").length > 0
                      ? qsTr("Name in the feed: %1").arg(page.podcast.feedTitle || "")
                      : qsTr("Empty: the name from the feed. Only shown on this phone – not synchronized.")
            }

            SectionHeader { text: qsTr("Folder") }

            FolderComboBox {
                folderId: core.podcast(page.podcastId).folderId || 0
                onFolderIdChanged: {
                    if ((core.podcast(page.podcastId).folderId || 0) !== folderId) {
                        core.setPodcastFolder(page.podcastId, folderId)
                    }
                }
            }

            ComboBox {
                label: qsTr("Order")
                description: qsTr("Oldest first for series heard from the beginning")
                currentIndex: core.setting("podcast." + page.podcastId + ".oldestFirst", "0") === "1" ? 1 : 0
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Newest first")
                        onClicked: core.setSetting("podcast." + page.podcastId + ".oldestFirst", "0")
                    }
                    MenuItem {
                        text: qsTr("Oldest first")
                        onClicked: core.setSetting("podcast." + page.podcastId + ".oldestFirst", "1")
                    }
                }
            }

            // (244) The feed offers a video version (podcast:alternateEnclosure)
            ComboBox {
                visible: core.podcastHasVideoVersion(page.podcastId)
                label: qsTr("Version")
                description: qsTr("The feed offers the episodes also as video. Video is streamed; downloads stay audio.")
                currentIndex: core.setting("podcast." + page.podcastId + ".version", "") === "video" ? 1 : 0
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Audio")
                        onClicked: {
                            core.setSetting("podcast." + page.podcastId + ".version", "")
                            // (245) The episode playing switches at once
                            appWindow.player.reloadVersion(page.podcastId)
                        }
                    }
                    MenuItem {
                        text: qsTr("Video")
                        onClicked: {
                            core.setSetting("podcast." + page.podcastId + ".version", "video")
                            appWindow.player.reloadVersion(page.podcastId)
                        }
                    }
                }
            }

            SectionHeader { text: qsTr("Update") }

            TextSwitch {
                text: qsTr("Include in \"Update\"")
                description: qsTr("Off: the podcast is only updated on its own page (pull down → Update), with automatic download and playlist as usual. Subscription and listening state are still synchronized. A folder set to \"Update only by hand\" does the same for all podcasts in it.")
                checked: !core.podcast(page.podcastId).manualUpdate
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setManualUpdate(page.podcastId, !checked)
                }
            }

            // (302) Hidden podcasts: setting home.hiddenPodcasts
            TextSwitch {
                // (323, blind test) Positive, not "Don't show" (switching it off
                // was a double negative); what is stored stays "hidden"
                text: qsTr("Show in New episodes")
                description: qsTr("Off: the podcast's episodes stay out of the page New episodes (both views). Playlist, downloads and the podcast page work as usual.")
                checked: !core.hiddenFromNew(page.podcastId)
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setHiddenFromNew(page.podcastId, !checked)
                }
            }

            // (334) Positive like "Show in New episodes"; what is stored is
            // "hidden" (stats.hiddenPodcasts)
            TextSwitch {
                text: qsTr("Show in statistics")
                description: qsTr("Off: its listening time is kept but not counted in the statistics, the listening line and the shared web page.")
                checked: !core.hiddenFromStats(page.podcastId)
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setHiddenFromStats(page.podcastId, !checked)
                }
            }

            // (255) Was "Stop updates (archived)" in the Archive section:
            // "archived" now only means the folder with copies
            TextSwitch {
                text: qsTr("Podcast has ended")
                description: qsTr("For a podcast that has ended: no more automatic updates, no automatic downloads and no adding to the playlist. \"Update\" on its own page still works. Episodes, downloads and the listening state are kept; \"Delete played downloads\" leaves its downloads alone.")
                checked: page.podcast.archived === true
                automaticCheck: false
                // (390b, review) The page refreshes up to 150 ms later
                // (dataSettled): the switch moves at once, as the ones above
                onClicked: {
                    checked = !checked
                    core.setArchived(page.podcastId, checked)
                }
            }

            // (326, settings restructured) Same order as the global settings:
            // update, playback, playlist, downloads
            SectionHeader { text: qsTr("Playback") }

            ComboBox {
                label: qsTr("Speed")
                currentIndex: page.indexOf(page.speeds, page.number("rate"))
                menu: ContextMenu {
                    Repeater {
                        model: page.speeds
                        MenuItem {
                            text: modelData > 0
                                  ? page.speedText(modelData)
                                  : qsTr("As set globally (%1)").arg(page.speedText(appWindow.player.globalRate))
                            onClicked: page.store("rate", modelData)
                        }
                    }
                }
            }

            ComboBox {
                label: qsTr("Skip intro")
                currentIndex: page.indexOf(page.skipTimes, page.number("skipIntro"))
                menu: ContextMenu {
                    Repeater {
                        model: page.skipTimes
                        MenuItem {
                            text: modelData > 0 ? qsTr("%1 s").arg(modelData) : qsTr("Off")
                            onClicked: page.store("skipIntro", modelData)
                        }
                    }
                }
            }

            ComboBox {
                // (253, usability audit #15) "Skip outro" read as "skip over
                // the outro while it still plays" - it actually ends the
                // episode early, the hint text below says so
                label: qsTr("Skip the end (outro)")
                currentIndex: page.indexOf(page.skipTimes, page.number("skipOutro"))
                menu: ContextMenu {
                    Repeater {
                        model: page.skipTimes
                        MenuItem {
                            text: modelData > 0 ? qsTr("%1 s").arg(modelData) : qsTr("Off")
                            onClicked: page.store("skipOutro", modelData)
                        }
                    }
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("An episode that starts from the beginning starts after the intro. The outro ends the episode early: it counts as played and the next one follows. With a speed of its own, the speed on the episode page changes this podcast's speed.")
            }

            SectionHeader { text: qsTr("Playlist") }

            ComboBox {
                label: qsTr("Add new episodes to the playlist")
                // (323, blind test) Shorter: one paragraph of terms was too much
                description: qsTr("After a feed update, new unplayed episodes are added to the playlist. \"To the front\" means right after the episode playing; \"Sorted in\" follows the sorting of the playlist. The circle arrow at the handle stays until you move the episode.")
                currentIndex: page.autoAdd === "end" ? 1 : (page.autoAdd === "top" ? 2 : (page.autoAdd === "sorted" ? 3 : 0))
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Off")
                        onClicked: core.setSetting(page.key("autoAdd"), "")
                    }
                    MenuItem {
                        text: qsTr("To the end")
                        onClicked: core.setSetting(page.key("autoAdd"), "end")
                    }
                    MenuItem {
                        text: qsTr("To the front")
                        onClicked: core.setSetting(page.key("autoAdd"), "top")
                    }
                    MenuItem {
                        text: qsTr("Sorted in")
                        onClicked: core.setSetting(page.key("autoAdd"), "sorted")
                    }
                }
            }

            ComboBox {
                visible: page.autoAdd !== ""
                label: qsTr("At most per update")
                description: qsTr("Of the episodes found in one update the newest ones; the others are not added later.")
                currentIndex: page.autoAddLimit === "all" ? 0 : (page.autoAddLimit === "1" ? 1 : (page.autoAddLimit === "5" ? 3 : 2))
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("All new episodes")
                        onClicked: core.setSetting(page.key("autoAddLimit"), "all")
                    }
                    MenuItem {
                        text: qsTr("1 episode")
                        onClicked: core.setSetting(page.key("autoAddLimit"), "1")
                    }
                    MenuItem {
                        text: qsTr("3 episodes")
                        onClicked: core.setSetting(page.key("autoAddLimit"), "3")
                    }
                    MenuItem {
                        text: qsTr("5 episodes")
                        onClicked: core.setSetting(page.key("autoAddLimit"), "5")
                    }
                }
            }

            SectionHeader { text: qsTr("Downloads") }

            ComboBox {
                label: qsTr("Download new episodes")
                // (245) Video podcasts: the files are large
                description: core.podcast(page.podcastId).video === true
                             ? qsTr("After a feed update, up to 3 new episodes – this is a video podcast, its files are large (loaded only on Wi-Fi)")
                             : qsTr("After a feed update, up to 3 new episodes")
                currentIndex: page.autoDownload === "1" ? 1 : (page.autoDownload === "0" ? 2 : 0)
                menu: ContextMenu {
                    MenuItem {
                        text: page.globalAutoDownload ? qsTr("As set globally (on)") : qsTr("As set globally (off)")
                        onClicked: core.setSetting(page.key("autoDownload"), "")
                    }
                    MenuItem {
                        text: qsTr("Always")
                        onClicked: core.setSetting(page.key("autoDownload"), "1")
                    }
                    MenuItem {
                        text: qsTr("Never")
                        onClicked: core.setSetting(page.key("autoDownload"), "0")
                    }
                }
            }

            // (211) Download location per podcast, as the global choice;
            // (392) with the memory card
            ComboBox {
                id: locationBox
                // (398, 17.1) Not while its downloads are being moved
                enabled: !page.moving
                label: qsTr("Download location")
                description: page.location === "card"
                             ? qsTr("For new downloads, visible to other apps. Without the card nothing is downloaded.")
                             : qsTr("For new downloads. Music/Podcasts/<podcast> (video episodes: Videos/Podcasts/<podcast>) is visible to other apps, also the music player. To keep the episodes there, set \"Delete played downloads\" below to \"Never\".")
                currentIndex: page.ownLocation === "phone" ? 1
                            : page.ownLocation === "music" ? 2
                            : page.ownLocation === "card" ? 3 : 0
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("As set globally (%1)").arg(page.locationName(page.globalLocation))
                        onClicked: core.setPodcastLocation(page.podcastId, "")
                    }
                    MenuItem {
                        text: qsTr("Phone (hidden)")
                        onClicked: core.setPodcastLocation(page.podcastId, "phone")
                    }
                    MenuItem {
                        text: qsTr("Music folder")
                        onClicked: core.setPodcastLocation(page.podcastId, "music")
                    }
                    MenuItem {
                        visible: page.cardOffered
                        text: qsTr("Memory card")
                        onClicked: core.setPodcastLocation(page.podcastId, "card")
                    }
                }
            }

            // (401d, Thomas 27 Nov) The folder on the memory card is one for
            // all podcasts: only shown here, with a jump to where it is changed
            // (Settings -> Downloads: the same dialog, lock and move as before)
            ValueButton {
                // (401f, test 4.359) Only for a podcast on the card or with files there,
                // not for every podcast that merely follows a global "Memory card"
                visible: page.location === "card" || (page.storage.cardCount || 0) > 0
                label: qsTr("Folder on the memory card")
                value: page.cardFolderName
                description: qsTr("Shared by all podcasts. Change in Settings → Downloads.")
                onClicked: pageStack.push(Qt.resolvedUrl("SettingsDownloadsPage.qml"), { toCardFolder: true })
                PageArrow {}
            }

            // (143) All episodes at once - all or only the unplayed ones
            ActionPill {
                kind: "secondary"
                x: Theme.horizontalPageMargin
                // (159) with a choice of episodes
                text: qsTr("Download episodes …")
                onClicked: pageStack.push(Qt.resolvedUrl("DownloadAllDialog.qml"),
                                          { podcastId: page.podcastId,
                                            podcastTitle: page.podcast.title || page.podcastTitle })
            }

            // (401d, Thomas 27 Nov) The files of this podcast: where they lie,
            // what is in an earlier folder, move, rescan, playlist and cover
            SectionHeader {
                visible: page.filesVisible
                text: qsTr("Files")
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

            SectionHeader { text: qsTr("Clean up") }

            ComboBox {
                label: qsTr("Delete played downloads")
                description: qsTr("With \"Never\", played downloads of this podcast are not deleted, not even by \"Delete played\" on the downloads page")
                currentIndex: {
                    var i = page.cleanupOptions.indexOf(page.cleanupDays === "" ? -2 : parseInt(page.cleanupDays))
                    return i >= 0 ? i : 0
                }
                menu: ContextMenu {
                    Repeater {
                        model: page.cleanupOptions
                        MenuItem {
                            text: modelData === -2 ? qsTr("As set globally (%1)").arg(page.cleanupText(page.globalCleanupDays))
                                                   : page.cleanupText(modelData)
                            onClicked: core.setSetting(page.key("cleanupDays"), modelData === -2 ? "" : String(modelData))
                        }
                    }
                }
            }

            // (323, blind test) All downloads of the podcast at once (before:
            // only filter + "Delete several" on the downloads page); the
            // archive and the episode in the player stay
            ActionPill {
                kind: "destructive"
                x: Theme.horizontalPageMargin
                property var info: {
                    page.locationRevision
                    return core.deletableDownloads(page.podcastId)
                }
                visible: (info.count || 0) > 0
                text: qsTr("Delete %n downloads (%1)", "", info.count || 0)
                      .arg(TimeFormat.size(info.bytes || 0, qsTr("%1 MB"), qsTr("%1 GB")))
                onClicked: {
                    var id = page.podcastId
                    remorse.execute(qsTr("Deleting %n downloads", "", info.count || 0) + " · "
                                    + TimeFormat.size(info.bytes || 0, qsTr("%1 MB"), qsTr("%1 GB")),
                                    function() { core.deletePodcastDownloads(id) }, 5000)
                }
            }

            // (121, from the pulley since 143) Keep the downloads in Music.
            // (398b, Thomas 25 Nov) With a confirmation that says what keeping
            // means; "in Music folder" left the name (files on the memory card
            // are only marked, they stay there). Only when some are not kept.
            ActionPill {
                kind: "secondary"
                x: Theme.horizontalPageMargin
                visible: (page.podcast.downloadedCount || 0) > 0 && page.keepCounts.keep > 0
                text: qsTr("Keep downloads …")
                onClicked: {
                    var dialog = pageStack.push(Qt.resolvedUrl("KeepConfirmDialog.qml"), { podcastId: page.podcastId })
                    dialog.accepted.connect(function() { core.keepPodcastDownloads(page.podcastId) })
                }
            }
            // (398b) The way back for the downloads kept with "Keep"
            ActionPill {
                kind: "secondary"
                x: Theme.horizontalPageMargin
                visible: page.keepCounts.stop > 0
                text: qsTr("Stop keeping %n downloads …", "", page.keepCounts.stop)
                onClicked: {
                    var dialog = pageStack.push(Qt.resolvedUrl("KeepConfirmDialog.qml"),
                                                { podcastId: page.podcastId, stop: true })
                    dialog.accepted.connect(function() { core.stopKeepingPodcast(page.podcastId) })
                }
            }

            SectionHeader { text: qsTr("Archive") }

            // (254, usability audit #4/jargon) "Archive podcast" is a
            // different thing from "archived" above (that one only stops
            // updates) - this one copies the episodes out to a folder, e.g.
            // for the rclone/cloud backup described in DESIGN.md.
            Label {
                visible: page.archiving || core.archivingPodcastId === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Copies the episodes, feed and cover into a folder you can back up elsewhere (e.g. with rclone)")
            }

            ActionPill {
                kind: page.archiving ? "destructive" : "secondary"
                x: Theme.horizontalPageMargin
                visible: page.archiving || core.archivingPodcastId === 0
                text: page.archiving ? qsTr("Cancel copying") : qsTr("Copy podcast to archive folder")
                onClicked: {
                    if (page.archiving) {
                        core.cancelArchive()
                        return
                    }
                    var dialog = pageStack.push(Qt.resolvedUrl("ArchiveDialog.qml"), { podcast: page.podcast })
                    dialog.accepted.connect(function() { core.archivePodcast(page.podcastId) })
                }
            }

            Label {
                visible: (page.podcast.archiveFolder || "").length > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.WrapAnywhere
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Archive folder: %1").arg(page.podcast.archiveFolder || "")
            }

            // Login (from the pulley since 143): only when the feed has a
            // login or asked for one
            SectionHeader {
                visible: loginButton.visible
                text: qsTr("Login")
            }

            ActionPill {
                kind: "secondary"
                x: Theme.horizontalPageMargin
                id: loginButton
                visible: (page.podcast.authUser || "").length > 0
                         || /HTTP 40[13]/.test(page.podcast.lastError || "")
                text: (page.podcast.authUser || "").length > 0 ? qsTr("Change login") : qsTr("Login")
                onClicked: {
                    var dialog = pageStack.push(Qt.resolvedUrl("FeedLoginDialog.qml"),
                                                { podcastId: page.podcastId, podcastTitle: page.podcast.title || "",
                                                  user: page.podcast.authUser || "" })
                    dialog.accepted.connect(function() {
                        appWindow.setFeedLogin(page.podcastId, dialog.user.trim(), dialog.password)
                        core.updatePodcast(page.podcastId)
                    })
                }
            }

            // podcast:funding of the feed (83; from the pulley since 143)
            SectionHeader {
                visible: supportButton.visible
                text: qsTr("Support")
            }

            ActionPill {
                kind: "secondary"
                x: Theme.horizontalPageMargin
                id: supportButton
                visible: (page.podcast.funding || []).length > 0
                text: qsTr("Support the podcast")
                onClicked: Qt.openUrlExternally(page.podcast.funding[0].url)
            }

            SectionHeader { text: qsTr("Subscription") }

            ActionPill {
                kind: "destructive"
                x: Theme.horizontalPageMargin
                text: qsTr("Unsubscribe")
                onClicked: page.unsubscribe()
            }

            Item { width: 1; height: Theme.paddingLarge }
        }
    }
}
