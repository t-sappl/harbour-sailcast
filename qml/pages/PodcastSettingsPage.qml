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
            if (page.status === PageStatus.Active) {
                page._misplacedSoon()
            }
            if (page.status === PageStatus.Active && page._revisionStale) {
                page._revisionStale = false
                page.locationRevision++
            }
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
    // (398) The running move (its settings are on the page "Files" since 405)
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
    // (431) Step and counts of the running copy: {step, total, done, failed}
    property var archiveInfo: core.archiveProgress()
    Connections {
        target: core
        onArchiveProgressChanged: if (page.archiving) page.archiveInfo = core.archiveProgress()
        onArchivingChanged: page.archiveInfo = core.archiveProgress()
    }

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
    }

    // (275) Auto-Add to the playlist: "" = off, "end" or "top"; limit per update
    // (431, code review 412) With locationRevision: read again when a setting
    // changes ("At most per update" did not appear until the page was opened again)
    readonly property string autoAdd: locationRevision >= 0 ? core.setting(key("autoAdd"), "") : ""
    readonly property string autoAddLimit: locationRevision >= 0 ? core.setting(key("autoAddLimit"), "3") : "3"
    readonly property string autoDownload: locationRevision >= 0 ? core.setting(key("autoDownload"), "") : ""
    readonly property bool globalAutoDownload: core.setting("downloads.auto", "0") === "1"
    // (405) The podcast's folder is set to "Update only by hand": it is then left
    // out of "Update" whatever the switch below says (hint under the switch)
    readonly property bool folderByHand: (podcast.folderId || 0) > 0 && core.folderManualUpdate(podcast.folderId)
    // (1.7) Chapters from the show notes: the global switch (Settings -> Playback)
    readonly property bool globalNotesChapters: core.setting("playback.notesChapters", "1") !== "0"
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
    // (392) Where the files of this podcast lie, and the card's state
    readonly property var storage: locationRevision >= 0 ? core.podcastStorage(podcastId) : ({})
    property var vanished: core.vanishedFor(podcastId)
    function locationName(value) {
        return value === "music" ? qsTr("Music folder")
             : value === "card" ? qsTr("Memory card") : qsTr("Phone (hidden)")
    }
    // (405) The row "Files" (the page "Files" has the rest): a short value,
    // the numbers and notes below it, a warning on a line of its own
    readonly property int filesCount: (storage.phoneCount || 0) + (storage.musicCount || 0) + (storage.cardCount || 0)
    readonly property real filesBytes: (storage.phoneBytes || 0) + (storage.musicBytes || 0) + (storage.cardBytes || 0)
    // (412) Inside parentheses: "(after 7 days)", not "(After 7 days)"
    function lcFirst(text) {
        return text.length > 0 ? text.charAt(0).toLowerCase() + text.slice(1) : text
    }

    readonly property string filesValue: folders.length > 1 ? qsTr("%n folders", "", folders.length)
                                                            : locationName(location)
    readonly property string filesInfo: {
        var lines = []
        lines.push(filesCount > 0
                   ? qsTr("%n downloads", "", filesCount) + " · "
                     + TimeFormat.size(filesBytes, qsTr("%1 MB"), qsTr("%1 GB"))
                   : qsTr("No downloads"))
        lines.push(ownLocation === "" ? qsTr("Location as set globally") : qsTr("Own location for this podcast"))
        if (hasEarlierFolder) {
            lines.push(qsTr("Some episodes are in an earlier folder."))
        }
        if (moving) {
            lines.push(qsTr("Moving downloads …"))
        }
        return lines.join("\n")
    }
    readonly property string filesWarning: {
        var lines = []
        // (storage.cardMissing is about the card, not about this podcast: only
        // for one that is set to the card or has files there)
        var usesCard = location === "card" || (storage.cardCount || 0) > 0
        if (storage.cardMissing === true && usesCard) {
            lines.push(qsTr("Memory card not available"))
        } else if (location === "card" && storage.cardReadOnly === true) {
            lines.push(qsTr("Memory card is read-only"))
        }
        if ((cardNotice.missing || 0) > 0 && !(storage.cardMissing === true && usesCard)) {
            lines.push(qsTr("%n files are no longer on the memory card", "", cardNotice.missing))
        }
        if ((vanished.removed || 0) > 0) {
            lines.push(qsTr("%n files are gone from the folder", "", vanished.removed))
        }
        return lines.join("\n")
    }
    function misplacedReason(code) {
        return code === "downloading" ? qsTr("a download of this podcast is running")
             : code === "cardMissing" ? qsTr("memory card not inserted")
             : code === "cardReadOnly" ? qsTr("memory card is read-only")
             : code === "cardOther" ? qsTr("different memory card inserted")
             : qsTr("another move is running")
    }
    // (410) Every page pushed from here: the scroll position is kept (back from
    // "Files" the page landed somewhere else: the texts of the row changed)
    function keptPush(url, props) {
        scrollKeeper.remember()
        return props === undefined ? pageStack.push(url) : pageStack.push(url, props)
    }
    readonly property Flickable pageFlick: flick
    ScrollKeeper {
        id: scrollKeeper
        flick: page.pageFlick
        page: page
        name: "podcast settings"
    }

    // (410, Thomas 1 Dez) Downloads not at the place chosen for this podcast
    // (location or card folder changed, not moved yet): a line on this page,
    // not only on the page "Files". Read a little after the page is shown (the
    // plan costs 70-85 ms), again after a change and when a move ends.
    property var misplaced: []
    readonly property var misplacedInfo: {
        var count = 0, bytes = 0, blocked = ""
        for (var i = 0; i < misplaced.length; i++) {
            if (misplaced[i].count > 0) {
                if ((misplaced[i].blocked || "") === "") {
                    count += misplaced[i].count
                    bytes += misplaced[i].bytes
                } else if (blocked === "") {
                    blocked = misplaced[i].blocked
                }
            }
        }
        return { count: count, bytes: bytes, blocked: blocked }
    }
    function _readMisplaced() {
        misplaced = moving ? [] : core.misplacedDownloads(podcastId)
    }
    Timer {
        id: misplacedTimer
        interval: 500
        onTriggered: page._readMisplaced()
    }
    function _misplacedSoon() {
        if (status === PageStatus.Active) {
            misplacedTimer.restart()
        }
    }
    onMovingChanged: { if (!moving) { _misplacedSoon() } else { misplaced = [] } }

    // (217) Re-evaluates the "move downloads" button
    property int locationRevision: 0
    // (405, review) Only while the page is shown (the page "Files" lies over it
    // and has the same figures); once when it comes back
    property bool _revisionStale: false
    Connections {
        target: core
        onSettingsChanged: page._bumpRevision()
        onDataSettled: page._bumpRevision()
    }
    function _bumpRevision() {
        if (status === PageStatus.Active) {
            _misplacedSoon()
            locationRevision++
        } else {
            _revisionStale = true
        }
    }

    // (474) Loading of the transcripts: "" = as set globally
    readonly property string transcriptRule: locationRevision >= 0 ? core.transcriptRule(podcastId) : ""
    property var transcripts: core.podcastTranscripts(podcastId)
    Connections {
        target: core
        onTranscriptsChanged: page.transcripts = core.podcastTranscripts(page.podcastId)
    }
    // Short: it stands in brackets behind "As set globally"
    function globalTranscriptRuleText(rule) {
        return rule === "never" ? qsTr("never") : rule === "all" ? qsTr("all new episodes") : qsTr("with downloads")
    }
    function transcriptRuleText(rule) {
        return rule === "never" ? qsTr("Never")
                                : rule === "all" ? qsTr("For all new episodes (only on Wi-Fi)") : qsTr("With downloaded episodes")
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

    CountdownPopup {
        id: remorse
    }

    SilicaFlickable {
        id: flick
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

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

            SectionHeader { text: qsTr("Display") }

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
                description: qsTr("Oldest first for series listened to from the beginning")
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

            // (412) Moved here from "Update": they say what is shown, not what is updated
            // (302) Hidden podcasts: setting home.hiddenPodcasts
            TextSwitch {
                // (440, Thomas 17 Dec) Like the page "Hide from New episodes" (437): on = hidden
                // (323 had it positive, "Show in …"); what is stored stays "hidden"
                text: qsTr("Hide from New episodes")
                description: qsTr("On: its episodes are hidden from New episodes. Playlist, downloads and the podcast page are unaffected.")
                checked: core.hiddenFromNew(page.podcastId)
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setHiddenFromNew(page.podcastId, checked)
                }
            }

            // (334) Positive ("Show in statistics"); what is stored is
            // "hidden" (stats.hiddenPodcasts)
            TextSwitch {
                text: qsTr("Show in statistics")
                description: qsTr("Off: listening time is kept but excluded from statistics, the listening line and the shared web page.")
                checked: !core.hiddenFromStats(page.podcastId)
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setHiddenFromStats(page.podcastId, !checked)
                }
            }

            SectionHeader { text: qsTr("Update") }

            TextSwitch {
                text: qsTr("Include in \"Update\"")
                description: qsTr("Off: only updated on its own page (pull down → Update). Subscription and listening state still sync.")
                             + (page.folderByHand ? "\n" + qsTr("This podcast's folder is set to \"Update only by hand\".") : "")
                checked: !core.podcast(page.podcastId).manualUpdate
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setManualUpdate(page.podcastId, !checked)
                }
            }

            // (255) Was "Stop updates (archived)" in the Archive section:
            // "archived" now only means the folder with copies
            TextSwitch {
                text: qsTr("Podcast has ended")
                description: qsTr("Nothing is updated, downloaded or added to the playlist by itself. Episodes, downloads and listening state stay; \"Update\" on its own page still works. \"Delete played\" skips this podcast.")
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
                label: qsTr("Skip the start (intro)")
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
                text: qsTr("With \"Skip the start\", an episode that starts from the beginning starts after the intro. \"Skip the end\" ends the episode early: it counts as played and the next one follows. With a speed of its own, the speed on the episode page changes this podcast's speed.")
            }

            // (1.7) Chapters read from the time stamps in the show notes
            ComboBox {
                label: qsTr("Chapters from the show notes")
                description: qsTr("Wrong chapters in this podcast? Switch them off here; they are only hidden.")
                currentIndex: {
                    var own = core.setting("podcast." + page.podcastId + ".notesChapters", "")
                    return own === "on" ? 1 : own === "off" ? 2 : 0
                }
                menu: ContextMenu {
                    MenuItem {
                        text: page.globalNotesChapters ? qsTr("As set globally (on)") : qsTr("As set globally (off)")
                        onClicked: core.setNotesChapters(page.podcastId, "")
                    }
                    MenuItem {
                        text: qsTr("On")
                        onClicked: core.setNotesChapters(page.podcastId, "on")
                    }
                    MenuItem {
                        text: qsTr("Off")
                        onClicked: core.setNotesChapters(page.podcastId, "off")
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

            SectionHeader { text: qsTr("Playlist") }

            ComboBox {
                label: qsTr("Add new episodes to the playlist")
                // (323, blind test) Shorter: one paragraph of terms was too much
                description: qsTr("After a feed update, new unplayed episodes are added to the playlist. \"To the front\" means right after the episode playing; \"Sorted in\" follows the sorting of the playlist. Added episodes show a circle arrow until you move them.")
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
                             ? qsTr("After a feed update, up to 3 new episodes. Video files are large and are only downloaded on Wi-Fi.")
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

            // (488) Every download of the podcast is kept when it has finished, also one of an
            // older episode; what is downloaded already stays as it is ("Keep downloads …")
            TextSwitch {
                text: qsTr("Keep downloads automatically")
                description: {
                    var lines = qsTr("Each download of this podcast is kept when it finishes, as with \"Keep download\".")
                    var loadsNew = page.autoDownload === "1" || (page.autoDownload === "" && page.globalAutoDownload)
                    return loadsNew ? lines
                                    : lines + "\n" + qsTr("\"Download new episodes\" is off: only downloads started by hand or by the playlist are kept.")
                }
                checked: page.locationRevision >= 0 && core.setting(page.key("keepDownloads"), "") === "1"
                automaticCheck: false
                onClicked: core.setSetting(page.key("keepDownloads"), checked ? "" : "1")
            }

            // (143) All episodes at once - all or only the unplayed ones
            ActionPill {
                kind: "secondary"
                x: Theme.horizontalPageMargin
                // (159) with a choice of episodes
                text: qsTr("Download episodes …")
                onClicked: page.keptPush(Qt.resolvedUrl("DownloadAllDialog.qml"),
                                          { podcastId: page.podcastId,
                                            podcastTitle: page.podcast.title || page.podcastTitle })
            }

            // (405, Thomas 30 Nov) Where the downloads lie and what can be done
            // with the files: download location, memory card folder, move,
            // rescan, playlist and cover - on a page of its own (this page was
            // over three screens long)
            ValueButton {
                rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2    // (482) room for the arrow
                label: qsTr("Download location")
                value: page.filesValue
                description: page.filesInfo
                onClicked: page.keptPush(Qt.resolvedUrl("PodcastFilesPage.qml"),
                                          { podcastId: page.podcastId,
                                            podcastTitle: page.podcast.title || page.podcastTitle })
                PageArrow {}
            }
            // (410) Downloads not at the chosen place: tap = the move dialog
            BackgroundItem {
                id: misplacedRow
                visible: page.misplacedInfo.count > 0 || page.misplacedInfo.blocked !== ""
                enabled: page.misplacedInfo.count > 0
                width: parent.width
                height: Math.max(Theme.itemSizeExtraSmall, misplacedLabel.height + Theme.paddingMedium * 2)
                onClicked: page.keptPush(Qt.resolvedUrl("MoveDownloadsDialog.qml"),
                                         { podcastId: page.podcastId, entries: page.misplaced })
                Label {
                    id: misplacedLabel
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: misplacedRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: page.misplacedInfo.count > 0
                          ? "⚠ " + qsTr("%n downloads are not at the chosen place – tap to move them", "", page.misplacedInfo.count)
                          : "⚠ " + qsTr("Downloads are not at the chosen place; moving is not possible now (%1)")
                            .arg(page.misplacedReason(page.misplacedInfo.blocked))
                }
            }
            // A warning (card missing, files gone) stays in view without opening the page
            Label {
                visible: page.filesWarning !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.errorColor
                text: page.filesWarning
            }

            // (474) Only for podcasts with transcripts (or a choice made before)
            SectionHeader {
                visible: transcriptBox.visible
                text: qsTr("Transcripts")
            }

            ComboBox {
                id: transcriptBox
                visible: page.transcripts.offered === true || page.transcripts.stored > 0 || page.transcriptRule !== ""
                label: qsTr("Load transcripts")
                description: page.podcast.archived === true
                             ? qsTr("The podcast has ended: nothing is loaded by itself.")
                             : page.transcripts.stored > 0 ? qsTr("%n transcripts on this phone", "", page.transcripts.stored) : ""
                currentIndex: ["", "never", "downloads", "all"].indexOf(page.transcriptRule)
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("As set globally (%1)").arg(page.globalTranscriptRuleText(page.locationRevision >= 0 ? core.transcriptRule(0) : ""))
                        onClicked: core.setTranscriptRule(page.podcastId, "")
                    }
                    MenuItem {
                        text: page.transcriptRuleText("never")
                        onClicked: core.setTranscriptRule(page.podcastId, "never")
                    }
                    MenuItem {
                        text: page.transcriptRuleText("downloads")
                        onClicked: core.setTranscriptRule(page.podcastId, "downloads")
                    }
                    MenuItem {
                        text: page.transcriptRuleText("all")
                        onClicked: core.setTranscriptRule(page.podcastId, "all")
                    }
                }
            }

            BackgroundItem {
                id: loadTranscriptsLink
                visible: page.transcripts.offered === true
                width: parent.width
                height: Math.max(Theme.itemSizeSmall, loadTranscriptsLinkText.height + 2 * Theme.paddingMedium)
                onClicked: page.keptPush(Qt.resolvedUrl("TranscriptLoadPage.qml"),
                                         { podcastId: page.podcastId, podcastTitle: page.podcast.title || page.podcastTitle })
                Label {
                    id: loadTranscriptsLinkText
                    anchors {
                        left: parent.left
                        right: parent.right
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.horizontalPageMargin + Theme.iconSizeSmall
                        verticalCenter: parent.verticalCenter
                    }
                    wrapMode: Text.Wrap    // (482)
                    color: loadTranscriptsLink.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: qsTr("Load missing transcripts …")
                }
                PageArrow {}
            }
            TranscriptTaskProgress { podcastId: page.podcastId }

            SectionHeader { text: qsTr("Clean up") }

            ComboBox {
                label: qsTr("Delete played downloads")
                description: qsTr("With \"Never\", played downloads of this podcast are not deleted, not even by \"Delete played\" on the downloads page.")
                currentIndex: {
                    var i = page.cleanupOptions.indexOf(page.cleanupDays === "" ? -2 : parseInt(page.cleanupDays))
                    return i >= 0 ? i : 0
                }
                menu: ContextMenu {
                    Repeater {
                        model: page.cleanupOptions
                        MenuItem {
                            text: modelData === -2 ? qsTr("As set globally (%1)").arg(page.lcFirst(page.cleanupText(page.globalCleanupDays)))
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
                    remorse.run(qsTr("Deleting %n downloads", "", info.count || 0) + " · "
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
                    var dialog = page.keptPush(Qt.resolvedUrl("KeepConfirmDialog.qml"), { podcastId: page.podcastId })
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
                    var dialog = page.keptPush(Qt.resolvedUrl("KeepConfirmDialog.qml"),
                                                { podcastId: page.podcastId, stop: true })
                    var id = page.podcastId
                    dialog.accepted.connect(function() {
                        if (dialog.alsoDelete) {
                            appWindow.stopKeepingSeveral(core.keptEpisodeIds(id), true, dialog.deleteCount)
                        } else {
                            core.stopKeepingPodcast(id)
                        }
                    })
                }
            }

            SectionHeader { text: qsTr("Archive") }

            // (254, usability audit #4/jargon) "Archive podcast" is a
            // different thing from "archived" above (that one only stops
            // updates) - this one copies the episodes out to a folder, e.g.
            // for the rclone/cloud backup described in DESIGN.md.
            Label {
                visible: !page.archiving && core.archivingPodcastId === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                // (431) It loads every episode: said here, not only in the dialog
                text: (page.podcast.declaredBytes || 0) > 0
                      ? qsTr("Loads all %n episodes (about %1) with the feed and cover into a folder you can back up elsewhere", "",
                             page.podcast.mediaCount || 0)
                            .arg(TimeFormat.size(page.podcast.declaredBytes, qsTr("%1 MB"), qsTr("%1 GB")))
                      : qsTr("Loads all %n episodes with the feed and cover into a folder you can back up elsewhere", "",
                             page.podcast.mediaCount || 0)
            }

            // (431) While it runs: the step, the count and a bar
            Label {
                visible: page.archiving
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.highlightColor
                text: {
                    var info = page.archiveInfo
                    if (info.step === 1) return qsTr("Updating the feed …")
                    if (info.step === 2) return qsTr("Saving the cover …")
                    if (info.step === 4) return qsTr("Writing the list of episodes …")
                    var line = qsTr("%1 of %2 episodes in the archive").arg(info.done).arg(info.total)
                    if (info.failed > 0) {
                        line += " · " + qsTr("%n failed", "", info.failed)
                    }
                    return line
                }
            }
            ProgressBar {
                visible: page.archiving
                width: parent.width
                minimumValue: 0
                maximumValue: Math.max(1, page.archiveInfo.total)
                value: page.archiveInfo.step >= 4 ? maximumValue : page.archiveInfo.step === 3 ? page.archiveInfo.done + (page.archiveInfo.partial || 0) : 0
                indeterminate: page.archiveInfo.step > 0 && page.archiveInfo.step < 3
            }

            // (413, GUI review) the reason while the pill is not there
            Label {
                visible: !page.archiving && core.archivingPodcastId !== 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Another podcast is being copied – wait until it is done")
            }

            ActionPill {
                kind: page.archiving ? "destructive" : "secondary"
                x: Theme.horizontalPageMargin
                visible: page.archiving || core.archivingPodcastId === 0
                text: page.archiving ? qsTr("Cancel copying") : qsTr("Copy podcast to archive folder …")
                onClicked: {
                    if (page.archiving) {
                        core.cancelArchive()
                        return
                    }
                    var dialog = page.keptPush(Qt.resolvedUrl("ArchiveDialog.qml"), { podcast: page.podcast })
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
                    var dialog = page.keptPush(Qt.resolvedUrl("FeedLoginDialog.qml"),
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

            // (466) The ways to stop side by side; unsubscribing is one of them
            ActionPill {
                kind: "destructive"
                filled: true        // (488) red like the button on the page it opens
                x: Theme.horizontalPageMargin
                text: qsTr("Unsubscribe …")
                onClicked: page.keptPush(Qt.resolvedUrl("UnsubscribeDialog.qml"),
                                         { podcastId: page.podcastId, podcastTitle: page.podcast.title || "", way: "keep" })
            }

            Item { width: 1; height: Theme.paddingLarge }
        }
    }
}
