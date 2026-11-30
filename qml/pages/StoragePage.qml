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
        return text
    }
    // (398) The place in words: one place "Music folder"; several (398b,
    // Thomas 25 Nov: "Music folder 3" read like "folder number 3") in the
    // words of the settings line: "3 in the Music folder · 2 on the card"
    function rowPlaces(row) {
        var parts = []
        var names = []
        if ((row.phoneCount || 0) > 0) {
            parts.push(qsTr("%n on the phone", "", row.phoneCount))
            names.push(qsTr("Phone"))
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
    // Phone / Music folder / Memory card / Several places (a podcast stands
    // once, in the section of its place, or "Several places"); the choice is
    // stored (storage.sort: 0 size, 1 A-Z, 2 location) and set on SortStoragePage
    property int sortMode: parseInt(core.setting("storage.sort", "0"))
    function sortShort(mode) {
        return mode === 1 ? qsTr("A–Z") : mode === 2 ? qsTr("By location") : qsTr("By size")
    }
    // The section of a row: 0 phone, 1 music, 2 card, 3 several places
    function rowSection(row) {
        var places = ((row.phoneCount || 0) > 0 ? 1 : 0) + ((row.musicCount || 0) > 0 ? 1 : 0)
                     + ((row.cardCount || 0) > 0 ? 1 : 0)
        if (places > 1) {
            return 3
        }
        return (row.cardCount || 0) > 0 ? 2 : (row.musicCount || 0) > 0 ? 1 : 0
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
            var names = [qsTr("Phone"), qsTr("Music folder"),
                         qsTr("Memory card") + ((page.storage.cardFolder || "") !== "" ? " · " + page.storage.cardFolder : ""),
                         qsTr("Several places")]
            for (var s = 0; s < 4; ++s) {
                var first = true
                for (var k = 0; k < list.length; ++k) {
                    if (list[k].section !== s) {
                        continue
                    }
                    if (first) {
                        result.push({ isHeader: true, title: names[s] })
                        first = false
                    }
                    result.push(list[k].row)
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

        header: Column {
            width: list.width

            PageHeader {
                title: qsTr("Where are my podcasts?")
            }

            // (398) The places as rows: name left, "count · size" right;
            // (398b) at the page margin like the podcast rows (DetailItem put
            // them in the middle)
            NameValueRow {
                label: qsTr("Phone")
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
                label: qsTr("Phone")
                value: page.size(page.phoneFree)
            }
            NameValueRow {
                visible: page.cardFreeText !== ""
                label: page.card.name || qsTr("Memory card")
                value: page.cardFreeText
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
                        text: qsTr("%n of %1 downloads are kept", "", page.storage.kept || 0)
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
                        onClicked: pageStack.push(Qt.resolvedUrl("PodcastSettingsPage.qml"),
                                                  { podcastId: modelData.podcastId, podcastTitle: modelData.title,
                                                    showLocation: true })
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
                    // places keeps the line (it stands in "Several places")
                    text: {
                        var parts = []
                        if (!(page.sortMode === 2 && page.rowSection(modelData) !== 3)) {
                            parts.push(page.rowPlaces(modelData))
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
