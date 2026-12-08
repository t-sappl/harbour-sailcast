// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// Settings → Downloads and archive (88): Wi-Fi only, automatic downloads,
// clean-up; archive folder and cloud archive address.
Page {
    id: page
    objectName: "settingsDownloadsPage"

    // -1: never, 0: right after listening, N: days after listening
    readonly property var cleanupOptions: [-1, 0, 1, 3, 7, 14, 30]

    // (212) Counts of the per-podcast choices, refreshed on changes
    property int revision: 0
    property bool showArchiveHelp: false     // (426) the long text of the archive section
    Connections {
        target: core
        onSettingsChanged: {
            page.revision++
            page._misplacedChanged("settings")
        }
        onDataSettled: {
            page.revision++
            page._statsChanged("data")
            page._misplacedChanged("data")
        }
    }
    // (395) How many downloads lie where: "2 on the phone · 67 in the Music folder · 8 on the card"
    // (399, Log 26 Nov 20:47/20:55: downloadStats and misplacedDownloads ran
    // twice when the page opened, ~0.2 s apart, ~0.95 s blocked) No
    // bindings any more: on opening the last values are shown (cache in
    // appWindow; none on the first open), counted once at the end of the
    // push animation; changes
    // while the page is not active are counted once when it is active again
    property var stats: ({})
    property bool _statsDirty: false
    function _refreshStats(why) {
        appWindow.timed("settingsDownloads stats (" + why + ")", function() { page.stats = core.downloadStats() })
        appWindow.downloadStatsCache = stats
        _statsDirty = false
    }
    function _statsChanged(why) {
        if (status === PageStatus.Active) {
            _refreshStats(why)
        } else {
            _statsDirty = true
        }
    }
    readonly property string placesText: {
        var music = page.stats.music || 0
        var card = page.stats.onCard || 0
        var phone = Math.max(0, (page.stats.count || 0) - music - card)
        var parts = []
        if (phone > 0) {
            parts.push(qsTr("%n in the Sailcast folder", "", phone))
        }
        // (397) The count includes the Videos folder: named only when some lie there
        if (music > 0) {
            parts.push((page.stats.videos || 0) > 0 ? qsTr("%n in the Music and Videos folders", "", music)
                                                    : qsTr("%n in the Music folder", "", music))
        }
        if (card > 0) {
            parts.push(qsTr("%n on the card", "", card))
        }
        return parts.join(" · ")
    }
    // (392) The download location: "phone", "music" or "card" (podcast 0 = global)
    readonly property string globalLocation: revision >= 0 ? core.locationOf(0) : "phone"
    readonly property bool globalInMusic: globalLocation === "music"
    // (392) The memory card of the downloads (state, name, entries)
    readonly property var cardChoice: revision >= 0 && cardRevision >= 0 ? core.cardChoice() : ({})
    readonly property int globalCleanup: revision >= 0 ? parseInt(core.setting("cleanup.days", "7")) : 7
    readonly property var musicChoice: revision >= 0 ? core.podcastChoice("inMusic", "1", globalInMusic) : ({})
    readonly property var keepChoice: revision >= 0 ? core.podcastChoice("cleanupDays", "-1", globalCleanup < 0) : ({})

    // (217) Downloads left in the old place after the location changed
    property var misplaced: []
    property bool _misplacedDirty: false
    function _refreshMisplaced(why) {
        appWindow.timed("settingsDownloads misplaced (" + why + ")", function() { page.misplaced = core.misplacedDownloads(0) })
        appWindow.misplacedCache = misplaced
        _misplacedDirty = false
    }
    function _misplacedChanged(why) {
        if (status === PageStatus.Active) {
            _refreshMisplaced(why)
        } else {
            _misplacedDirty = true
        }
    }
    Component.onCompleted: {
        if (appWindow.downloadStatsCache) {
            stats = appWindow.downloadStatsCache
            _statsDirty = true
        } else {
            _statsDirty = true      // (399, review) first open: counted at Active
        }
        if (appWindow.misplacedCache) {
            misplaced = appWindow.misplacedCache
            _misplacedDirty = true
        } else {
            _misplacedDirty = true
        }
    }
    readonly property var misplacedTotal: {
        var count = 0
        var bytes = 0
        for (var i = 0; i < misplaced.length; i++) {
            // (398, review) Only what can start now
            if ((misplaced[i].blocked || "") === "") {
                count += misplaced[i].count
                bytes += misplaced[i].bytes
            }
        }
        return { count: count, bytes: bytes }
    }
    // (398) The running move: progress and "Stop" instead of the pill
    property var move: core.moveStatus
    Connections {
        target: core
        onMoveStatusChanged: {
            var was = page.move.running === true
            page.move = core.moveStatus
            if (was && page.move.running !== true) {
                page.revision++
                page.cardRevision++     // (401b) the card rows once more after the move
                page._misplacedChanged("move end")
            }
        }
    }
    // Set when the list of 212 was saved: offered once back on this page
    property bool pendingMove: false

    function setLocation(value) {
        if (value === globalLocation) {
            return
        }
        core.setDownloadLocation(value)
        // (217) Offer to move the existing downloads (398: also to and from the card)
        offerMove()
    }

    // (392) The state of the chosen card in one line
    function cardStateText(c) {
        var name = c.name || qsTr("memory card")
        // (review) Not a download location (any more): only the card's state
        if (c.location !== true && c.state !== "other") {
            if (c.state === "ok") {
                return qsTr("%1: %2 free").arg(name).arg(TimeFormat.size(c.bytesFree || 0, qsTr("%1 MB"), qsTr("%1 GB")))
            }
            return c.state === "readOnly" ? qsTr("%1 is read-only").arg(name) : qsTr("%1 is not inserted").arg(name)
        }
        if (c.state === "other") {
            return qsTr("Different memory card inserted – your downloads are on the previous card (%1 → %2)")
                   .arg(name).arg(c.newName || "")
        }
        if (c.state === "missing" || c.state === "none") {
            return qsTr("Downloads go to %1 – not inserted").arg(name)
        }
        if (c.state === "notReady") {
            return qsTr("Downloads go to %1 – the card does not answer").arg(name)
        }
        if (c.state === "readOnly") {
            return qsTr("Downloads go to %1 – read-only").arg(name)
        }
        return qsTr("Downloads go to %1 (%2 free)").arg(name)
               .arg(TimeFormat.size(c.bytesFree || 0, qsTr("%1 MB"), qsTr("%1 GB")))
    }

    // (410) Every page pushed from here: the scroll position is kept
    // (back from the folder picker the page landed too far up)
    function keptPush(url, props) {
        scrollKeeper.remember()
        return props === undefined ? pageStack.push(url) : pageStack.push(url, props)
    }

    function offerMove() {
        // (399, review) page.misplaced is fresh here (settings signal or Active)
        var list = page.misplaced
        for (var i = 0; i < list.length; i++) {
            if ((list[i].blocked || "") === "") {
                page.keptPush(Qt.resolvedUrl("MoveDownloadsDialog.qml"), { entries: page.misplaced })
                return
            }
        }
    }

    // (406) Back from the folder picker of the archive folder (chosen or not):
    // the player bar may come again
    Component.onDestruction: appWindow.cardPickerOpen = false

    // (406, Forum wish) The archive folder chosen with the folder picker of
    // Sailfish OS, as the folder on the memory card; the text field stays.
    // Loaded only now: a phone without the picker keeps the text field.
    // (412) The field shows this; it is set after the picker and after typing
    // (assigning archiveField.text from the picker handler pulled the page
    // to the field - back at a fixed position 1298 in the log)
    property string archiveDir: core.archiveDirectory()

    function chooseArchiveFolder() {
        archiveField.focus = false
        var component = Qt.createComponent(Qt.resolvedUrl("ArchiveFolderPicker.qml"))
        if (component.status !== Component.Ready) {
            console.warn("Archive folder picker not available: " + component.errorString())
            appWindow.showMessage(qsTr("The folder picker is not available – please type the path"))
            return
        }
        appWindow.cardPickerOpen = true
        var picker = page.keptPush(component)
        picker.picked.connect(function(folder) {
            var path = String(folder)
            if (path.indexOf("file://") === 0) {
                path = decodeURIComponent(path.substring(7))
            }
            // Same way as the text field (message if it cannot be written to)
            if (core.setArchiveDirectory(path)) {
                page.archiveDir = core.archiveDirectory()
            }
        })
    }

    onStatusChanged: {
        if (status === PageStatus.Active) {
            appWindow.cardPickerOpen = false
            // (399) Counted once, after the animation (see stats)
            if (_statsDirty) {
                _refreshStats("active")
            }
            if (_misplacedDirty) {
                _refreshMisplaced("active")
            }
            // (376) A card mounted while the watcher could not see it
            core.checkRemovableCards()
        }
        if (status === PageStatus.Active && pendingMove) {
            pendingMove = false
            offerMove()
        }
    }

    // (376, 1.6 part 2 step 1) Memory cards: shown to test the card before
    // downloads can go there. The list is the last background scan.
    property int cardRevision: 0
    // (400) The folder on the card and why it cannot be changed now
    readonly property string cardFolderName: revision >= 0 ? core.cardFolder() : ""
    // (401b, test 4.354 (c): the row was gone after a move until the page was
    // opened again) Shown from the settings only, never from the card's state
    readonly property bool cardFolderShown: (revision + cardRevision) >= 0 ? core.cardFolderShown() : false
    readonly property string cardFolderBlocked: (revision + cardRevision + (move.running === true ? 1 : 0)) >= 0
                                                ? core.cardFolderBlocked() : ""
    readonly property var cards: cardRevision >= 0 ? core.removableCards() : []
    // (401g, Thomas 29 Nov) Downloads on a card that is neither inserted nor
    // the card downloads go to (broke, formatted, replaced): only removable here
    readonly property int formerCardCount: (revision + cardRevision) >= 0 ? core.formerCardEntries() : 0
    RemorsePopup { id: formerRemorse }
    RemorsePopup { id: cleanupRemorse }
    // card id -> "running" or a result code of core.cardWriteTested (a copy
    // is assigned: a var object does not notify changes inside)
    property var writeResults: ({})
    function setWriteResult(cardId, value) {
        var copy = {}
        for (var key in writeResults) {
            copy[key] = writeResults[key]
        }
        copy[cardId] = value
        writeResults = copy
    }
    Connections {
        target: core
        onRemovableCardsChanged: {
            // Results of cards that are gone are dropped; a running test stays
            var kept = {}
            var list = core.removableCards()
            for (var i = 0; i < list.length; i++) {
                if (page.writeResults[list[i].id] !== undefined && list[i].mounted) {
                    kept[list[i].id] = page.writeResults[list[i].id]
                }
            }
            page.writeResults = kept
            page.cardRevision++
            // (399, review) "blocked" of the move plans depends on the card
            page._misplacedChanged("cards")
        }
        onCardWriteTested: page.setWriteResult(cardId, result)
    }

    function cardTitle(card) {
        // (412) Without the name (a long UUID, shown twice and cut off); the
        // name only when several cards are there and must be told apart
        var base = card.kind === "usb" ? qsTr("USB drive") : qsTr("Memory card")
        return page.cards.length > 1 && card.name ? base + " " + card.name : base
    }

    function cardDetails(card) {
        if (!card.mounted) {
            return qsTr("Found, but Sailcast cannot open it. Close Sailcast and start it again.")
        }
        var parts = []
        if (card.fileSystem) {
            parts.push(card.fileSystem)
        }
        if (!card.ready) {
            parts.push(qsTr("not ready"))
        } else if (card.bytesTotal > 0) {
            parts.push(qsTr("%1 of %2 free")
                       .arg(TimeFormat.size(card.bytesFree, qsTr("%1 MB"), qsTr("%1 GB")))
                       .arg(TimeFormat.size(card.bytesTotal, qsTr("%1 MB"), qsTr("%1 GB"))))
        }
        if (card.readOnly) {
            parts.push(qsTr("read-only"))
        }
        return parts.join(" · ")
    }

    function writeResultText(cardId) {
        var result = writeResults[cardId]
        if (result === undefined) {
            return ""
        }
        if (result === "running") {
            return qsTr("Testing …")
        }
        if (result === "ok") {
            return qsTr("Writing works.")
        }
        if (result === "readOnly") {
            return qsTr("Writing failed: the card is read-only. It may have been switched to read-only after an error – check it on a computer.")
        }
        if (result === "noSpace") {
            return qsTr("Writing failed: the card is full.")
        }
        if (result === "missing") {
            return qsTr("Writing failed: the card is not there any more.")
        }
        if (result === "notRemoved") {
            return qsTr("Writing works, but the test file .sailcast-write-test could not be removed.")
        }
        return qsTr("Writing failed.")
    }

    function choiceText(choice) {
        return qsTr("%1 of %2").arg(choice.on || 0).arg(choice.total || 0)
    }

    // (327, Gemini: "79 of 79" under the switch that is on said nothing) The
    // podcasts that differ from the global switch
    function musicExceptionsText(choice) {
        var differ = page.globalInMusic ? (choice.total || 0) - (choice.on || 0) : (choice.on || 0)
        return differ > 0 ? qsTr("%n podcasts", "", differ) : qsTr("none")
    }

    function indexOf(list, value, fallback) {
        var i = list.indexOf(value)
        return i >= 0 ? i : fallback
    }

    // (287) Opened from the "Archived" section of the Downloads page:
    // scrolled to the section "Archive"
    property bool toArchive: false
    Timer {
        interval: 60
        running: page.toArchive
        onTriggered: settingsFlick.contentY = Math.max(0, Math.min(archiveHeader.y - Theme.paddingLarge,
                                                       settingsFlick.contentHeight - settingsFlick.height))
    }

    // (401d) Opened from the podcast settings ("Folder on the memory card"):
    // scrolled to that row
    property bool toCardFolder: false
    Timer {
        interval: 60
        running: page.toCardFolder
        onTriggered: settingsFlick.contentY = Math.max(0, Math.min(cardFolderRow.y - Theme.paddingLarge,
                                                       settingsFlick.contentHeight - settingsFlick.height))
    }

    ScrollKeeper {
        id: scrollKeeper
        flick: settingsFlick
        page: page
        name: "settings downloads"
    }

    SilicaFlickable {
        id: settingsFlick
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Downloads and storage")
            }

            // (326, settings restructured) Sections by purpose: mobile data,
            // automatic downloads, clean up, storage, archive. "Show downloaded
            // episodes" and "Downloads as a ring page" (twice: also in Pages and
            // navigation) are gone from here.

            SectionHeader { text: qsTr("Mobile data") }

            TextSwitch {
                text: qsTr("Only on Wi-Fi")
                description: qsTr("On mobile data, a download by hand asks first and automatic downloads wait for Wi-Fi.")
                checked: core.setting("downloads.wifiOnly", "0") === "1"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setSetting("downloads.wifiOnly", checked ? "1" : "0")
                }
            }

            // (245) Video streams are large: own rule for the mobile connection
            ComboBox {
                label: qsTr("Stream videos without Wi-Fi")
                description: qsTr("\"Never\": with an audio version in the feed the sound plays instead.")
                currentIndex: core.setting("video.mobile", "ask") === "always" ? 1
                            : (core.setting("video.mobile", "ask") === "never" ? 2 : 0)
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Ask")
                        onClicked: core.setSetting("video.mobile", "ask")
                    }
                    MenuItem {
                        text: qsTr("Always")
                        onClicked: core.setSetting("video.mobile", "always")
                    }
                    MenuItem {
                        text: qsTr("Never")
                        onClicked: core.setSetting("video.mobile", "never")
                    }
                }
            }

            SectionHeader { text: qsTr("Automatic downloads") }

            TextSwitch {
                text: qsTr("Download new episodes")
                description: qsTr("Up to 3 per podcast after a feed update. Also in each podcast's settings.")
                checked: core.setting("downloads.auto", "0") === "1"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setSetting("downloads.auto", checked ? "1" : "0")
                }
            }

            // (309) "+" loads as well (the quick button is always the playlist)
            TextSwitch {
                text: qsTr("Download playlist episodes")
                description: qsTr("What you add to the playlist is downloaded, so it plays without a connection. Off: it is streamed.")
                checked: core.setting("playlist.download", "1") === "1"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setSetting("playlist.download", checked ? "1" : "0")
                }
            }

            SectionHeader { text: qsTr("Clean up") }

            ComboBox {
                id: cleanupBox
                label: qsTr("Delete played downloads")
                description: qsTr("Also in each podcast's settings.")
                currentIndex: page.indexOf(page.cleanupOptions, parseInt(core.setting("cleanup.days", "7")), 4)
                menu: ContextMenu {
                    Repeater {
                        model: page.cleanupOptions
                        MenuItem {
                            text: modelData < 0 ? qsTr("Never")
                                                : (modelData === 0 ? qsTr("Right after listening")
                                                                   : qsTr("After %n days", "", modelData))
                            onClicked: core.setSetting("cleanup.days", String(modelData))
                        }
                    }
                }
            }

            // (212) Podcasts whose played downloads are never deleted -
            // with the global "Never" all are kept anyway
            ValueButton {
                visible: page.globalCleanup >= 0
                label: qsTr("Never delete played episodes")
                value: qsTr("%1 of %2 podcasts").arg(page.keepChoice.on || 0).arg(page.keepChoice.total || 0)
                onClicked: page.keptPush(Qt.resolvedUrl("PodcastChoiceDialog.qml"), {
                    title: qsTr("Never delete played episodes"),
                    hint: qsTr("On: the podcast's played episodes are never deleted – also not by \"Delete played\" on the downloads page. Off: as set above."),
                    settingName: "cleanupDays", onValue: "-1", offValue: "",
                    globalOn: false,
                    // (213) Sorted by download location: Music first
                    groupIds: core.podcastIdsWithChoice("inMusic", "1", page.globalInMusic),
                    firstTitle: qsTr("Downloads in the Music folder"),
                    restTitle: qsTr("Downloads on the phone")
                })
                PageArrow {}
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Archived podcasts and the archive folder are never cleaned up.")
            }

            Item { width: 1; height: Theme.paddingMedium }

            ActionPill {
                kind: "destructive"
                x: Theme.horizontalPageMargin
                visible: page.cleanupOptions[cleanupBox.currentIndex] >= 0
                text: qsTr("Clean up now")
                // (413, GUI review) a few seconds to take it back, as on the Downloads page
                onClicked: cleanupRemorse.execute(qsTr("Cleaning up played downloads"), function() { core.cleanupDownloads(-1) })
            }

            // (412) Belongs to the whole section, not to "Never delete"
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("If you delete a download yourself, the episode stays in the playlist and is streamed.")
            }


            SectionHeader { text: qsTr("Storage") }
            // (392) Where the downloads lie. (395) With the numbers as its value
            // like the rows below; "What Sailcast deletes by itself" is a link
            // on that page now
            // (398b, Thomas 25 Nov) A row of its own: the numbers as a small
            // description under the name (as a ValueButton value they were as
            // large as the name and faded out at the end)
            BackgroundItem {
                id: placesRow
                width: parent.width
                height: Math.max(Theme.itemSizeSmall, placesColumn.height + 2 * Theme.paddingMedium)
                onClicked: page.keptPush(Qt.resolvedUrl("StoragePage.qml"))
                Column {
                    id: placesColumn
                    x: Theme.horizontalPageMargin
                    width: placesRow.width - 2 * Theme.horizontalPageMargin - Theme.iconSizeSmall
                    anchors.verticalCenter: parent.verticalCenter
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        color: placesRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: qsTr("Where are my podcasts?")
                    }
                    Label {
                        visible: text !== ""
                        width: parent.width
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: placesRow.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                        text: page.placesText
                    }
                }
                PageArrow {}
            }

            // (209) All new downloads in Music (else per episode / podcast:
            // "Keep in Music folder"); (392) a location: phone, Music folder
            // or memory card, also in each podcast's settings
            ComboBox {
                id: locationBox
                label: qsTr("Download location")
                description: page.globalLocation === "card"
                             ? qsTr("New downloads go to %1/<podcast> on the memory card. Also in each podcast's settings.").arg(page.cardFolderName)
                             : page.globalLocation === "music"
                               ? qsTr("New downloads go to Music/Podcasts/<podcast> (videos: Videos/Podcasts), visible to other apps. Also in each podcast's settings.")
                               : qsTr("New downloads stay in Sailcast's own folder on the phone, hidden from other apps. Also in each podcast's settings.")
                currentIndex: page.globalLocation === "music" ? 1 : (page.globalLocation === "card" ? 2 : 0)
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Phone (hidden)")
                        onClicked: page.setLocation("phone")
                    }
                    MenuItem {
                        text: qsTr("Music folder")
                        onClicked: page.setLocation("music")
                    }
                    MenuItem {
                        // Only with a memory card inserted or chosen before
                        visible: page.cards.length > 0 || page.cardChoice.used === true || page.globalLocation === "card"
                        text: qsTr("Memory card")
                        onClicked: page.setLocation("card")
                    }
                }
            }

            // (212) Choose the podcasts at once instead of in each podcast's
            // settings
            ValueButton {
                label: page.globalInMusic ? qsTr("Podcasts not in the Music folder") : qsTr("Podcasts in the Music folder")
                value: page.musicExceptionsText(page.musicChoice)
                onClicked: {
                    var dialog = page.keptPush(Qt.resolvedUrl("PodcastChoiceDialog.qml"), {
                        title: qsTr("Downloads in the Music folder"),
                        hint: qsTr("On: new downloads of the podcast go to Music/Podcasts/<podcast>. Existing downloads can be moved afterwards."),
                        settingName: "inMusic", onValue: "1", offValue: "0",
                        globalOn: page.globalInMusic
                    })
                    dialog.accepted.connect(function() { page.pendingMove = true })
                }
                PageArrow {}
            }

            // (217) Downloads still in the old place (also after a change in
            // a podcast's settings, or when the move was declined)
            // (327, Gemini) An action: a pill, not a row that looks like a value
            Item { visible: page.misplaced.length > 0 || page.move.running === true; width: 1; height: Theme.paddingSmall }
            // (398) While a move runs: where it is, and "Stop"
            Label {
                visible: page.move.running === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("Moving %1 of %2 …").arg(Math.min((page.move.done || 0) + 1, page.move.total || 0))
                                               .arg(page.move.total || 0)
                      + ((page.move.cardFolder || "") !== "" ? " → " + page.move.cardFolder : "")   // (401b)
                      + ((page.move.podcastCount || 0) > 1
                         ? " · " + qsTr("podcast %1 of %2").arg(page.move.podcastIndex || 1).arg(page.move.podcastCount)
                         : "")
            }
            ActionPill {
                visible: page.move.running === true
                x: Theme.horizontalPageMargin
                text: qsTr("Stop")
                onClicked: core.stopMove()
            }
            ActionPill {
                visible: page.misplacedTotal.count > 0 && page.move.running !== true
                x: Theme.horizontalPageMargin
                text: qsTr("Move %n downloads (%1) …", "", page.misplacedTotal.count)
                      .arg(TimeFormat.size(page.misplacedTotal.bytes, qsTr("%1 MB"), qsTr("%1 GB")))
                onClicked: page.keptPush(Qt.resolvedUrl("MoveDownloadsDialog.qml"), { entries: page.misplaced })
            }

            // (375) For other players: a playlist (.m3u8) and folder.jpg in
            // each podcast folder outside the app's own folder
            // (401e) at the end of "Storage", set apart from the location rows
            Item { width: 1; height: Theme.paddingLarge }
            TextSwitch {
                text: qsTr("Playlist and cover for other players")
                description: qsTr("In visible podcast folders (Music folder, memory card, archive folder): <podcast>.m3u8 and folder.jpg. Files of your own are never changed. Also in each podcast's settings.")
                checked: core.setting("folders.playlist", "1") === "1"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setSetting("folders.playlist", checked ? "1" : "0")
                    core.refreshFolderExtras(0)
                }
            }

            // (376) Memory cards found: a test before downloads can go there
            SectionHeader {
                visible: page.cards.length > 0 || page.cardChoice.used === true || page.cardFolderShown
                         || page.formerCardCount > 0
                text: qsTr("Memory card")
            }
            // (400, Thomas 27 Nov) The folder on the memory card, one for all
            // podcasts (the location stays per podcast); (401e) with the card
            // below, not between the location and the exceptions
            ValueButton {
                id: cardFolderRow
                visible: page.cardFolderShown
                label: qsTr("Folder on the memory card")
                value: page.cardFolderName
                description: page.cardFolderBlocked === "" ? ""
                           : page.cardFolderBlocked === "busyMove" ? qsTr("Not while downloads are being moved")
                           : page.cardFolderBlocked === "busyDownloads" ? qsTr("Not while downloads are running")
                           : page.cardFolderBlocked === "cardOther" ? qsTr("A different memory card is inserted")
                           : page.cardFolderBlocked === "cardReadOnly" ? qsTr("The memory card is read-only")
                           : page.cardFolderBlocked === "cardNotReady" ? qsTr("The memory card does not answer")
                           : page.cardFolderBlocked === "cardNone" ? qsTr("No memory card is inserted")
                           : page.cardFolderBlocked === "cardUnrecognized" ? qsTr("The inserted medium is not recognized as a memory card")
                           : qsTr("Can be changed while the memory card is inserted")
                onClicked: {
                    var dialog = page.keptPush(Qt.resolvedUrl("CardFolderDialog.qml"))
                    // Downloads in the old folder: the usual move dialog
                    dialog.accepted.connect(function() { page.pendingMove = true })
                }
                PageArrow {}
            }

            // (392) The card the downloads go to (a fixed choice since 392);
            // (401e) only when something is wrong - the card row below shows
            // the free space
            Label {
                visible: page.cardChoice.used === true && page.cardChoice.state !== "ok"
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.errorColor
                text: page.cardStateText(page.cardChoice)
            }
            ActionPill {
                visible: page.cardChoice.state === "other"
                x: Theme.horizontalPageMargin
                text: qsTr("Decide about this card …")
                onClicked: appWindow.openNewCardDialog()
            }
            Repeater {
                model: page.cards
                Column {
                    width: column.width
                    spacing: Theme.paddingSmall

                    Item { width: 1; height: Theme.paddingSmall }
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        truncationMode: TruncationMode.Fade
                        text: page.cardTitle(modelData)
                    }
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                        // The folder only with the log on (device tests)
                        text: page.cardDetails(modelData) + (core.logEnabled ? "\n" + modelData.mountPoint : "")
                    }
                    Label {
                        visible: text.length > 0
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: page.writeResults[modelData.id] === "ok"
                               || page.writeResults[modelData.id] === "running"
                               ? Theme.secondaryHighlightColor : Theme.errorColor
                        text: page.writeResultText(modelData.id)
                    }
                    ActionPill {
                        visible: modelData.mounted
                        x: Theme.horizontalPageMargin
                        enabled: page.writeResults[modelData.id] !== "running"
                        text: qsTr("Test writing")
                        onClicked: {
                            page.setWriteResult(modelData.id, "running")
                            core.testCardWrite(modelData.id)
                        }
                    }
                }
            }

            // (401e) The hint under the "Test writing" buttons
            Label {
                visible: page.cards.length > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("\"Test writing\" writes a small file to the card and deletes it right away.")
            }

            // (401g, Thomas 29 Nov, found in the card-change test) Entries of a
            // card that is not there and no longer used: "Delete download" keeps
            // them ("Memory card not available"), so only this removes them
            Item { visible: page.formerCardCount > 0; width: 1; height: Theme.paddingMedium }
            Label {
                visible: page.formerCardCount > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("%n downloads are on a memory card that is not inserted and no longer used", "", page.formerCardCount)
            }
            ActionPill {
                visible: page.formerCardCount > 0
                x: Theme.horizontalPageMargin
                kind: "destructive"
                text: qsTr("Remove entries")
                onClicked: formerRemorse.execute(qsTr("Removing %n entries", "", page.formerCardCount),
                                                function() { core.removeFormerCardEntries() }, 5000)
            }
            Label {
                visible: page.formerCardCount > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Only the entries are removed, never files. The episodes can be downloaded again.")
            }

            // ---------------------------------------------------------
            SectionHeader { id: archiveHeader; text: qsTr("Archive") }

            TextField {
                id: archiveField
                width: parent.width
                // Binding below: the text stays tied to archiveDir also after typing
                label: qsTr("Archive folder")
                placeholderText: core.defaultArchiveDirectory()
                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
                onActiveFocusChanged: {
                    if (!activeFocus && text !== core.archiveDirectory()) {
                        core.setArchiveDirectory(text)
                        page.archiveDir = core.archiveDirectory()
                        if (text !== page.archiveDir) {
                            text = page.archiveDir      // rejected or tidied: show what is kept (the Binding stays)
                        }
                    }
                }
            }

            Binding {
                target: archiveField
                property: "text"
                value: page.archiveDir
            }

            // (410) As the other buttons of the page (was a grey stock Button)
            ActionPill {
                x: Theme.horizontalPageMargin
                text: qsTr("Choose folder …")
                onClicked: page.chooseArchiveFolder()
            }

            // (426) Three lines, the rest behind "More": the section was seven
            // lines of four topics
            Label {
                id: archiveHelp
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                maximumLineCount: page.showArchiveHelp ? 100 : 3
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                // (416, Thomas 5 Dec) Only the permanent copies: "Music folder"
                // downloads stay in Music/Podcasts whatever is set here
                // (416, review) The sentence about "Music folder" downloads only
                // with an own archive folder (else it is the same folder)
                text: page.archiveDir.length > 0 && core.archiveSeparate()
                      ? qsTr("Permanent copies, one folder per podcast with feed and cover (podcast settings: \"Copy podcast to archive folder …\"), and downloads kept with \"Keep\". Never cleaned up. Downloads set to \"Music folder\" always go to %1, not here. Inside the Music folder or on the memory card, not in Documents (no access there). Empty: %1").arg(core.defaultArchiveDirectory())
                      : qsTr("Permanent copies, one folder per podcast with feed and cover (podcast settings: \"Copy podcast to archive folder …\"). Never cleaned up. Inside the Music folder, not in Documents (no access there). Empty: %1").arg(core.defaultArchiveDirectory())
            }
            BackgroundItem {
                id: archiveMore
                visible: archiveHelp.truncated || page.showArchiveHelp
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: page.showArchiveHelp = !page.showArchiveHelp
                Label {
                    x: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: archiveMore.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                    text: (page.showArchiveHelp ? qsTr("Less") : qsTr("More")) + "\u00a0" + (page.showArchiveHelp ? "▴" : "▾")
                }
            }
            // (416) An archive folder on the memory card is allowed (it stays
            // in the phone): said once what it means
            Label {
                visible: page.archiveDir.length > 0 && core.archiveOnCard()
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.highlightColor
                text: qsTr("On the memory card: without the card the archive copies cannot be reached.")
            }

            // (328, Gemini) More room before the next field: the text above
            // ended right on top of it
            Item { width: 1; height: Theme.paddingLarge }

            TextField {
                id: archiveUrlField
                width: parent.width
                text: core.setting("archive.url", "")
                label: qsTr("Cloud storage address")
                placeholderText: "http://127.0.0.1:8080/"
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
                onActiveFocusChanged: {
                    if (!activeFocus) {
                        core.setSetting("archive.url", text.trim())
                    }
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Played when an episode is gone from the phone and its original address, e.g. \"rclone serve http\".")
            }
        }

        VerticalScrollDecorator {}
    }
}
