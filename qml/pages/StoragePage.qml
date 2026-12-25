// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (392, SD step 6) Settings -> Downloads -> "Where are my podcasts?": how
// many downloads lie on the phone, in the Music folder (with the Videos
// folder) and on the memory card, the state of the card, and per podcast
// where its files are. (394) Kept episodes count everywhere (the rows add
// up to the places). Before taking the card out: the episode in the player,
// if it is a file on the card, can be closed here. Sizes on the card come
// from the card worker (never read here); a file not measured yet counts
// with the size of the feed.
// (398, decided 25 Nov after the Gemini challenge) No bars any more (they
// mixed three questions with one look): the places as plain rows
// "Music folder · 65 · 2.0 GB", "Free space" as text (phone, card), the kept
// note with the link "What Sailcast deletes by itself", the place of a
// podcast as text ("Phone", "Music folder", "Memory card", mixed (398b):
// "3 in the Music folder · 2 on the card"). A tap on a podcast opens its podcast page; holding it
// offers "Location settings" and "Move downloads …".
Page {
    id: page
    objectName: "storagePage"
    readonly property bool hidesPlayerBar: true

    property int revision: 0
    Connections {
        target: core
        onDataSettled: page.revision++
        onSettingsChanged: page.revision++
        onRemovableCardsChanged: page.revision++
        onMoveStatusChanged: {
            var was = page.move.running === true
            page.move = core.moveStatus
            if (was !== (page.move.running === true)) {
                page.refreshMovable()
            }
        }
    }
    readonly property var storage: revision >= 0 ? core.storageData() : ({})
    readonly property var summary: storage.summary || ({})
    readonly property var rows: storage.rows || []
    readonly property var card: revision >= 0 ? core.cardChoice() : ({})
    // (398, review) Only the free space; downloadStats() is heavy
    readonly property real phoneFree: revision >= 0 ? core.phoneFreeBytes() : -1
    property var move: core.moveStatus
    // (422) Podcast folders without episode files (a look at the folders when the page opens)
    readonly property var emptyInfo: core.emptyFolders
    readonly property var archiveNames: emptyInfo.archiveEntries || []
    readonly property int otherFolders: emptyInfo.otherFolders || 0
    readonly property int archiveStays: emptyInfo.archiveStays || 0
    Component.onCompleted: core.scanEmptyFolders(false)
    RemorsePopup {
        id: archiveRemorse
    }
    // (398) What "Move downloads …" in a row's menu would move: podcastId ->
    // entry. (review) Planned when the page opens and when a move ends, not
    // on every data change (a move changes data per file)
    property var movable: ({})
    function refreshMovable() {
        var map = {}
        var list = core.misplacedDownloads(0)
        for (var i = 0; i < list.length; i++) {
            map["" + list[i].podcastId] = list[i]
        }
        page.movable = map
    }
    // (401b) The card folder was changed from here: the move offered once back
    property bool pendingMove: false
    // (401b) Tap on the card folder row: files in earlier folders -> the
    // move dialog for them; else the folder setting
    function openCardFolder() {
        if ((page.storage.cardEarlier || 0) > 0 && page.move.running !== true) {
            var earlierEntries = []
            var all = core.misplacedDownloads(0)
            for (var i = 0; i < all.length; i++) {
                if ((all[i].cardRenames || 0) > 0) {
                    earlierEntries.push(all[i])
                }
            }
            if (earlierEntries.length > 0) {
                pageStack.push(Qt.resolvedUrl("MoveDownloadsDialog.qml"), { entries: earlierEntries })
                return
            }
        }
        var dialog = pageStack.push(Qt.resolvedUrl("CardFolderDialog.qml"))
        dialog.accepted.connect(function() { page.pendingMove = true })
    }
    onStatusChanged: {
        if (status === PageStatus.Active && pendingMove) {
            pendingMove = false
            var entries = core.misplacedDownloads(0)
            for (var i = 0; i < entries.length; i++) {
                if ((entries[i].blocked || "") === "") {
                    pageStack.push(Qt.resolvedUrl("MoveDownloadsDialog.qml"), { entries: entries })
                    break
                }
            }
        }
        if (status === PageStatus.Active) {
            refreshMovable()
            sortMode = parseInt(core.setting("storage.sort", "0"))    // (398d) set on SortStoragePage
        }
    }
    // The player changes without a data signal
    readonly property bool cardInPlayer: revision >= 0 && appWindow.player.hasEpisode
                                         && core.episodeOnCard(appWindow.player.episodeId)

    function size(b) {
        return TimeFormat.size(b || 0, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    // "65 episodes · 2.0 GB" ((398b, Thomas 25 Nov) "65 · 2.0 GB" read as one
    // number)
    function placeDetail(place) {
        var p = page.summary[place] || {}
        return qsTr("%n episodes", "", p.count || 0) + " · " + size(p.bytes)
    }
    // (395) Second line of a row: "8 episodes" or "8 episodes · 3 kept"
    function rowCount(row) {
        var n = (row.phoneCount || 0) + (row.musicCount || 0) + (row.cardCount || 0)
        var text = qsTr("%n episodes", "", n)
        if ((row.keptCount || 0) > 0) {
            text += " · " + qsTr("%n kept", "", row.keptCount)
        }
        if ((row.archivedCount || 0) > 0) {
            text += " · " + qsTr("%n archived", "", row.archivedCount)
        }
        return text
    }
    // (398) The place in words: one place "Music folder"; several (398b,
    // Thomas 25 Nov: "Music folder 3" read like "folder number 3") in the
    // words of the settings line: "3 in the Music folder · 2 on the card"
    function rowPlaces(row) {
        var parts = []
        var names = []
        if ((row.phoneCount || 0) > 0) {
            parts.push(qsTr("%n on the phone (hidden)", "", row.phoneCount))
            names.push(qsTr("Phone (hidden)"))
        }
        if ((row.musicCount || 0) > 0) {
            parts.push(qsTr("%n in the Music folder", "", row.musicCount))
            names.push(qsTr("Music folder"))
        }
        if ((row.cardCount || 0) > 0) {
            parts.push(qsTr("%n on the card", "", row.cardCount))
            names.push(qsTr("Memory card"))
        }
        return parts.length > 1 ? parts.join(" · ") : names.join("")
    }
    // (401b) "2 in an earlier folder" (on the card, outside the card folder)
    function rowEarlier(row) {
        return (row.earlierCount || 0) > 0 ? qsTr("%n in an earlier folder", "", row.earlierCount) : ""
    }
    function rowBytes(row) {
        return (row.phoneBytes || 0) + (row.musicBytes || 0) + (row.cardBytes || 0)
    }
    // (398) "moving 5 of 12" in the row of the podcast being moved
    function movingText(podcastId) {
        if (page.move.running !== true || (page.move.podcasts || []).indexOf(podcastId) < 0) {
            return ""
        }
        return qsTr("moving %1 of %2").arg(Math.min((page.move.done || 0) + 1, page.move.total || 0))
                                     .arg(page.move.total || 0)
    }
    // (398) The free space of the card in words (or its state); (398b,
    // Thomas 25 Nov) "6.8 GB of 7.4 GB" - "free" is the section header already
    readonly property string cardFreeText: {
        var c = page.card
        if (c.state === "ok") {
            return (c.bytesTotal || 0) > 0
                   ? qsTr("%1 of %2").arg(page.size(c.bytesFree)).arg(page.size(c.bytesTotal))
                   : page.size(c.bytesFree)
        }
        return ""
    }

    // (395) Sorted by size (largest first) or A-Z (the rows come A-Z);
    // (398d, Thomas 26 Nov) a third order: by storage location, in sections
    // Phone / Music folder / Memory card (418: a podcast in several places
    // stands in each of them, with the files of that place); the choice is
    // stored (storage.sort: 0 size, 1 A-Z, 2 location) and set on SortStoragePage
    property int sortMode: parseInt(core.setting("storage.sort", "0"))
    function sortShort(mode) {
        return mode === 1 ? qsTr("A–Z") : mode === 2 ? qsTr("By location") : qsTr("By size")
    }
    // The section of a row: 0 phone, 1 music, 2 card, 3 several places (418: told apart only)
    function rowSection(row) {
        var places = ((row.phoneCount || 0) > 0 ? 1 : 0) + ((row.musicCount || 0) > 0 ? 1 : 0)
                     + ((row.cardCount || 0) > 0 ? 1 : 0)
        if (places > 1) {
            return 3
        }
        return (row.cardCount || 0) > 0 ? 2 : (row.musicCount || 0) > 0 ? 1 : 0
    }
    // (418) The row of a podcast in several places, cut to one place (its
    // files there); "full" keeps the whole row for the line below the title
    function rowOfPlace(row, place) {
        var copy = {}
        for (var key in row) {
            copy[key] = row[key]
        }
        var places = ["phone", "music", "card"]
        for (var i = 0; i < places.length; ++i) {
            if (places[i] !== place) {
                copy[places[i] + "Count"] = 0
                copy[places[i] + "Bytes"] = 0
            }
        }
        // (435, device test) kept and archived per place (were left out: "not split by place")
        copy.keptCount = row[place + "Kept"] || 0
        copy.archivedCount = row[place + "Archived"] || 0
        if (place !== "card") {
            copy.earlierCount = 0
        }
        copy.full = row
        return copy
    }
    readonly property var sortedRows: {
        var list = page.rows.slice()
        for (var i = 0; i < list.length; ++i) {
            list[i] = { row: list[i], bytes: page.rowBytes(list[i]), index: i, section: page.rowSection(list[i]) }
        }
        if (page.sortMode !== 1) {
            list.sort(function (a, b) { return b.bytes !== a.bytes ? b.bytes - a.bytes : a.index - b.index })
        }
        var result = []
        if (page.sortMode === 2) {
            // (401b) The card's section names its folder
            var names = [qsTr("Phone (hidden)"), qsTr("Music folder"),
                         qsTr("Memory card") + ((page.storage.cardFolder || "") !== "" ? " · " + page.storage.cardFolder : "")]
            var keys = ["phone", "music", "card"]
            for (var s = 0; s < 3; ++s) {
                // (418) A podcast with files in several places stands in every one of
                // them, with the files of that place only: each section adds up to
                // its line in the list of places above
                var part = []
                for (var k = 0; k < list.length; ++k) {
                    var full = list[k].row
                    if ((full[keys[s] + "Count"] || 0) <= 0) {
                        continue
                    }
                    var mixed = page.rowSection(full) === 3
                    part.push({ row: mixed ? page.rowOfPlace(full, keys[s]) : full, index: k })
                }
                if (part.length === 0) {
                    continue
                }
                part.sort(function (a, b) {
                    var x = page.rowBytes(a.row), y = page.rowBytes(b.row)
                    return y !== x ? y - x : a.index - b.index
                })
                result.push({ isHeader: true, title: names[s] })
                for (var m = 0; m < part.length; ++m) {
                    result.push(part[m].row)
                }
            }
            return result
        }
        for (var j = 0; j < list.length; ++j) {
            result.push(list[j].row)
        }
        return result
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        model: page.sortedRows

        // (465) Parts of the header come later (the look at the empty folders, sizes on the card):
        // the list grew above the view and the page opened somewhere below the top. It stays at
        // the top until the user has scrolled
        property bool atTop: true
        function keepTop() {
            if (atTop && !moving && contentY !== originY) {
                contentY = originY
            }
        }
        onOriginYChanged: keepTop()
        onMovementStarted: atTop = false
        onMovementEnded: atTop = contentY <= originY + 1
        Timer {
            id: topTimer
            interval: 20
            onTriggered: list.keepTop()
        }

        header: Column {
            width: list.width
            onHeightChanged: topTimer.restart()

            PageHeader {
                title: qsTr("Where are my podcasts?")
            }

            // (398) The places as rows: name left, "count · size" right;
            // (398b) at the page margin like the podcast rows (DetailItem put
            // them in the middle)
            NameValueRow {
                label: qsTr("Phone (hidden)")
                value: page.placeDetail("phone")
            }
            NameValueRow {
                label: qsTr("Music folder")
                value: page.placeDetail("music")
            }
            NameValueRow {
                visible: page.card.used === true || ((page.summary.card || {}).count || 0) > 0
                label: qsTr("Memory card")
                value: page.placeDetail("card")
            }
            // (401b, Thomas 27 Nov) The folder on the card, and the files left in
            // earlier folders; a tap moves those (else opens the folder setting)
            BackgroundItem {
                id: cardFolderRow
                visible: page.card.used === true || ((page.summary.card || {}).count || 0) > 0
                width: list.width
                height: cardFolderColumn.height + 2 * Theme.paddingSmall
                onClicked: page.openCardFolder()
                Column {
                    id: cardFolderColumn
                    x: Theme.horizontalPageMargin
                    width: cardFolderRow.width - 2 * Theme.horizontalPageMargin - Theme.iconSizeSmall
                    anchors.verticalCenter: parent.verticalCenter
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        color: cardFolderRow.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                        text: qsTr("Folder: %1").arg(page.storage.cardFolder || "")
                    }
                    Label {
                        visible: (page.storage.cardEarlier || 0) > 0
                        width: parent.width
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.highlightColor
                        text: qsTr("%n in earlier folders", "", page.storage.cardEarlier || 0)
                    }
                }
                PageArrow {}
            }
            // (394) The card's state directly under its row, when it is not ok
            Label {
                visible: page.card.used === true && page.card.state !== "ok"
                x: Theme.horizontalPageMargin
                width: list.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.errorColor
                text: {
                    var c = page.card
                    if (c.state === "other") {
                        return qsTr("Different memory card inserted – your downloads are on the previous card (%1 → %2)")
                               .arg(c.name || "").arg(c.newName || "")
                    }
                    if (c.state === "missing" || c.state === "none") {
                        return qsTr("%1 is not inserted. Its downloads wait for it.").arg(c.name || "")
                    }
                    if (c.state === "notReady") {
                        return qsTr("%1 does not answer.").arg(c.name || "")
                    }
                    if (c.state === "readOnly") {
                        return qsTr("%1 is read-only: nothing can be downloaded to it.").arg(c.name || "")
                    }
                    return ""
                }
            }
            ActionPill {
                visible: page.card.state === "other"
                x: Theme.horizontalPageMargin
                text: qsTr("Decide about this card …")
                onClicked: appWindow.openNewCardDialog()
            }
            // (392) Before taking the card out; (398f, Thomas 26 Nov) quieter:
            // small secondary text with air before it, a subtle pill
            Item { visible: page.cardInPlayer; width: 1; height: Theme.paddingMedium }
            Label {
                visible: page.cardInPlayer
                x: Theme.horizontalPageMargin
                width: list.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("The episode in the player is a file on the memory card. Close it before you take the card out.")
            }
            ActionPill {
                visible: page.cardInPlayer
                x: Theme.horizontalPageMargin
                kind: "secondary"
                subtle: true
                text: qsTr("Close episode")
                onClicked: {
                    appWindow.player.closeEpisode(true)
                    page.revision++
                }
            }
            Label {
                visible: (page.storage.estimated || 0) > 0
                x: Theme.horizontalPageMargin
                width: list.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Sizes on the memory card partly estimated (not measured yet).")
            }

            // (398) Free space as text only
            SectionHeader {
                text: qsTr("Free space")
            }
            NameValueRow {
                visible: page.phoneFree >= 0
                label: qsTr("Internal storage")
                value: page.size(page.phoneFree)
            }
            NameValueRow {
                visible: page.cardFreeText !== ""
                label: page.card.name || qsTr("Memory card")
                value: page.cardFreeText
            }

            // (422) Folders of podcasts without episode files. Completely empty
            // ones are removed by Sailcast itself (after deleting, once a day).
            // Folders with only episodes.json are archive entries (listening
            // state, bookmarks): deleted only on request
            SectionHeader {
                visible: page.archiveNames.length > 0 || page.otherFolders > 0 || page.archiveStays > 0
                text: qsTr("Folders without episodes")
            }
            Label {
                visible: page.archiveNames.length > 0
                x: Theme.horizontalPageMargin
                width: list.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("%n archive entries without files", "", page.archiveNames.length)
            }
            Label {
                visible: page.archiveNames.length > 0
                x: Theme.horizontalPageMargin
                width: list.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: page.archiveNames.slice(0, 8).join(", ")
                      + (page.archiveNames.length > 8 ? " …" : "")
                      + "\n" + qsTr("Only the file episodes.json is left. Listening state and bookmarks are safe in Sailcast; the file is written again when the folder is needed. It is not deleted by itself.")
            }
            Item { visible: page.archiveNames.length > 0; width: 1; height: Theme.paddingSmall }
            ActionPill {
                visible: page.archiveNames.length > 0
                x: Theme.horizontalPageMargin
                kind: "secondary"
                enabled: page.move.running !== true && !archiveRemorse.visible
                text: qsTr("Delete …")
                onClicked: archiveRemorse.execute(qsTr("Deleting archive entries"), function() {
                    var n = core.deleteArchiveEntries()
                    appWindow.showMessage(qsTr("%n archive entries deleted", "", n))
                })
            }
            Label {
                visible: page.archiveStays > 0
                x: Theme.horizontalPageMargin
                width: list.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("%n more entries stay: the podcast has ended, or it is not in Sailcast and this file is the only record of its listening state.", "", page.archiveStays)
            }
            Label {
                visible: page.otherFolders > 0
                x: Theme.horizontalPageMargin
                width: list.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("%n folders without episodes stay: other files are in them (a feed, a cover, notes …).", "", page.otherFolders)
            }

            // (398f) Air and a fine line: the entry is no third line of "Free space"
            Item { width: 1; height: Theme.paddingLarge }
            Rectangle {
                x: Theme.horizontalPageMargin
                width: list.width - 2 * Theme.horizontalPageMargin
                height: 1
                color: Theme.rgba(Theme.primaryColor, 0.15)
            }
            // (395) What Sailcast deletes by itself; (398) with the kept note
            BackgroundItem {
                id: deleteInfoRow
                width: list.width
                height: Math.max(Theme.itemSizeSmall, deleteInfoColumn.height + 2 * Theme.paddingSmall)
                onClicked: pageStack.push(Qt.resolvedUrl("AutoDeleteInfoPage.qml"))
                Column {
                    id: deleteInfoColumn
                    x: Theme.horizontalPageMargin
                    width: deleteInfoRow.width - 2 * Theme.horizontalPageMargin - Theme.iconSizeSmall
                    anchors.verticalCenter: parent.verticalCenter
                    Label {
                        width: parent.width
                        truncationMode: TruncationMode.Fade
                        color: deleteInfoRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: qsTr("Automatic clean-up")
                    }
                    Label {
                        visible: (page.storage.kept || 0) > 0
                        width: parent.width
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                        // (398d) "downloads" as everywhere
                        text: qsTr("%n of %1 downloads are kept or archived", "", page.storage.kept || 0)
                              .arg(page.storage.total || 0)
                    }
                }
                PageArrow {}
            }

            // (398d) "Podcasts" on the left, the order on the right ("⇅ By
            // size ›", opens the sort page) - as on the Downloads page;
            // (398f) more air before it (a new group, the left-aligned line
            // against the right-aligned headers above)
            Item { visible: page.rows.length > 0; width: 1; height: Theme.paddingLarge }
            BackgroundItem {
                id: sortLine
                visible: page.rows.length > 0
                width: list.width
                height: Theme.itemSizeSmall
                enabled: page.rows.length > 1
                onClicked: pageStack.push(Qt.resolvedUrl("SortStoragePage.qml"))
                Label {
                    anchors {
                        left: parent.left
                        leftMargin: Theme.horizontalPageMargin
                        right: sortRow.left
                        rightMargin: Theme.paddingMedium
                        verticalCenter: parent.verticalCenter
                    }
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("Podcasts")
                }
                Row {
                    id: sortRow
                    visible: sortLine.enabled
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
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

        delegate: ListItem {
            id: row
            // (398d) The sections of the order "By location" are entries of
            // their own ({ isHeader: true, title }) in the same list
            readonly property bool isHeader: modelData.isHeader === true
            enabled: !isHeader
            width: list.width
            contentHeight: isHeader ? sectionHeader.height : rowColumn.height + 2 * Theme.paddingSmall
            readonly property var moveInfo: page.movable["" + modelData.podcastId] || ({})
            SectionHeader {
                id: sectionHeader
                visible: row.isHeader
                text: modelData.title || ""
            }
            // (398) The podcast page (the place is changed in its settings)
            onClicked: pageStack.push(Qt.resolvedUrl("EpisodesPage.qml"), { podcastId: modelData.podcastId })
            menu: Component {
                ContextMenu {
                    MenuItem {
                        text: qsTr("Location settings")
                        onClicked: pageStack.push(Qt.resolvedUrl("PodcastFilesPage.qml"),
                                                  { podcastId: modelData.podcastId, podcastTitle: modelData.title })
                    }
                    MenuItem {
                        visible: (row.moveInfo.count || 0) > 0 && (row.moveInfo.blocked || "") === ""
                        text: qsTr("Move downloads …")
                        onClicked: appWindow.askMove(modelData.podcastId)
                    }
                }
            }
            Label {
                id: sizeLabel
                visible: !row.isHeader
                anchors.right: parent.right
                anchors.rightMargin: Theme.horizontalPageMargin
                // (398g) top-aligned with the first line of the title (the
                // title may take two lines), not centred in the row
                anchors.top: rowColumn.top
                anchors.topMargin: Math.max(0, (titleLabel.height / Math.max(1, titleLabel.lineCount) - height) / 2)
                font.pixelSize: Theme.fontSizeSmall
                color: row.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                text: page.size(page.rowBytes(modelData))
            }
            Column {
                id: rowColumn
                visible: !row.isHeader
                x: Theme.horizontalPageMargin
                width: Math.max(0, row.width - 2 * Theme.horizontalPageMargin - sizeLabel.width - Theme.paddingMedium)
                anchors.top: parent.top
                anchors.topMargin: Theme.paddingSmall
                Label {
                    id: titleLabel
                    width: rowColumn.width
                    // (398g, Thomas 26 Nov) two lines instead of fading out;
                    // the elision is only the emergency brake for extreme titles
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    color: row.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: modelData.title
                }
                Label {
                    width: rowColumn.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: page.rowCount(modelData)
                }
                Label {
                    visible: text !== ""
                    width: rowColumn.width
                    wrapMode: Text.Wrap        // large fonts
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    // (398g) In the order "By location" the section header
                    // says the place already; only a podcast in several
                    // places keeps the line (418: it stands in each of its places)
                    text: {
                        var parts = []
                        if (!(page.sortMode === 2 && !modelData.full)) {
                            parts.push(page.rowPlaces(modelData.full || modelData))
                        }
                        if (page.rowEarlier(modelData) !== "") {
                            parts.push(page.rowEarlier(modelData))     // (401b)
                        }
                        return parts.join(" · ")
                    }
                }
                Label {
                    visible: text !== ""
                    width: rowColumn.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.highlightColor
                    text: page.movingText(modelData.podcastId)
                }
            }
        }

        ViewPlaceholder {
            enabled: page.rows.length === 0
            text: qsTr("No downloads")
        }
        VerticalScrollDecorator {}
    }
}
