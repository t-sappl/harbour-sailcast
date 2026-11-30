// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (217) After the download location changed (globally, per podcast or in
// the lists of 212): move the existing downloads to the new place - all
// podcasts or chosen ones, each with the number and size of its downloads,
// the selected total below. Kept files ("Save in Music"), archived
// podcasts and the episode in the player stay where they are.
// (398) With the memory card as source and target: rows that cannot start
// are switched off with the reason, the sizes per target against the free
// space there; one job for the chosen podcasts, one after the other.
Dialog {
    id: page
    objectName: "moveDownloadsDialog"

    // > 0: only this podcast (from its settings)
    property int podcastId: 0
    property var entries: core.misplacedDownloads(podcastId)
    // podcastId -> false where the user switched a podcast off (all on)
    property var off: ({})

    function allowed(entry) {
        return (entry.blocked || "") === ""
    }
    function isChecked(id) {
        for (var i = 0; i < entries.length; i++) {
            if (entries[i].podcastId === id && !allowed(entries[i])) {
                return false
            }
        }
        return !off.hasOwnProperty("" + id)
    }
    // (401b) Only files from an earlier folder on the memory card (the card
    // folder was changed): texts with the folder, nothing is copied
    readonly property bool allWithinCard: {
        if (entries.length === 0) {
            return false
        }
        for (var i = 0; i < entries.length; i++) {
            if (entries[i].withinCard !== true) {
                return false
            }
        }
        return true
    }
    readonly property string cardFolder: {
        for (var i = 0; i < entries.length; i++) {
            if ((entries[i].cardFolder || "") !== "") {
                return entries[i].cardFolder
            }
        }
        return ""
    }
    readonly property int allowedCount: {
        var n = 0
        for (var i = 0; i < entries.length; i++) {
            if (allowed(entries[i])) {
                n++
            }
        }
        return n
    }
    // (401c, Thomas 27 Nov) What stays because it is in the player or downloading
    function playingText(e) {
        return (e.playing === 1 && (e.playingTitle || "") !== "")
                ? qsTr("\"%1\" is loaded in the player and cannot be moved right now.").arg(e.playingTitle)
                : qsTr("%n playing or downloading stay where they are.", "", e.playing)
    }
    function reasonText(code) {
        return code === "otherMove" || code === "moving" ? qsTr("Another move is running")
             : code === "downloading" ? qsTr("A download of this podcast is running")
             : code === "cardMissing" ? qsTr("Memory card not inserted")
             : code === "cardReadOnly" ? qsTr("Memory card is read-only")
             : code === "cardOther" ? qsTr("Different memory card inserted") : ""
    }

    function toggle(id) {
        var copy = {}
        for (var k in off) {
            copy[k] = true
        }
        if (isChecked(id)) {
            copy["" + id] = true
        } else {
            delete copy["" + id]
        }
        off = copy
    }

    // (398) Per target the bytes that are copied, against its free space
    readonly property var selected: {
        var count = 0
        var bytes = 0
        var ids = []
        var targets = {}
        var copy = false
        var within = false
        for (var i = 0; i < entries.length; i++) {
            var e = entries[i]
            if (isChecked(e.podcastId)) {
                count += e.count
                bytes += e.bytes
                ids.push(e.podcastId)
                copy = copy || e.copy === true
                within = within || (e.cardRenames || 0) > 0
                var key = e.target === "card" ? "card" : "phone"   // Music folder = phone storage
                if (!targets[key]) {
                    targets[key] = { copyBytes: 0, free: e.free, reserve: e.reserve }
                }
                targets[key].copyBytes += e.copyBytes || 0
            }
        }
        var fits = true
        var lines = []
        for (var k in targets) {
            var t = targets[k]
            if (t.copyBytes <= 0) {
                continue
            }
            var ok = t.free < 0 || t.free - t.reserve >= t.copyBytes
            fits = fits && ok
            lines.push({ text: (k === "card" ? qsTr("To the memory card: %1 (%2 free)")
                                             : qsTr("To the phone: %1 (%2 free)"))
                               .arg(sizeText(t.copyBytes)).arg(sizeText(Math.max(0, t.free))),
                         ok: ok })
        }
        return { count: count, bytes: bytes, ids: ids, fits: fits, lines: lines, copy: copy, within: within }
    }

    // (246) "1 download" (no English .ts, so no %n plural form)
    function countText(n) {
        return n === 1 ? qsTr("1 download") : qsTr("%1 downloads").arg(n)
    }
    function targetText(entry) {
        // (401b) Within the card: the folder; from elsewhere: the card and its folder
        if (entry.withinCard === true) {
            return entry.cardFolder || ""
        }
        if (entry.target === "card") {
            return (entry.cardRenames || 0) > 0 || page.cardFolder !== ""
                   ? qsTr("memory card (%1)").arg(entry.cardFolder || page.cardFolder) : qsTr("memory card")
        }
        if (!entry.toMusic) {
            return qsTr("phone")
        }
        return entry.videos === 0 ? qsTr("Music folder")
             : (entry.videos === entry.count ? qsTr("Videos folder") : qsTr("Music / Videos folder"))
    }
    function selectAll(on) {
        var copy = {}
        for (var i = 0; i < entries.length; i++) {
            if (!on || !allowed(entries[i])) {
                copy["" + entries[i].podcastId] = true
            }
        }
        off = copy
    }

    function sizeText(bytes) {
        return TimeFormat.size(bytes, qsTr("%1 MB"), qsTr("%1 GB"))
    }

    canAccept: selected.count > 0 && selected.fits
    onAccepted: core.startMove(selected.ids)

    SilicaListView {
        id: list
        currentIndex: -1
        anchors.fill: parent
        model: page.entries

        header: Column {
            width: list.width

            DialogHeader {
                title: qsTr("Move downloads")
                acceptText: qsTr("Move")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: page.allWithinCard
                      ? qsTr("The folder on the memory card changed. These downloads are still in an earlier folder – move them to %1 now? New downloads go there anyway.").arg(page.cardFolder)
                      : qsTr("The download location changed. These downloads are still in the old place – move them now? New downloads go to the new place anyway.")
            }

            // (398) "3 of 5 selected"
            Label {
                visible: page.entries.length > 1
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("%1 of %2 selected").arg(page.selected.ids.length).arg(page.entries.length)
            }

            Item { width: 1; height: Theme.paddingMedium }

            // (246) All / none, as in the mark-played dialog
            Flow {
                visible: page.entries.length > 1
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                Chip {
                    text: qsTr("All")
                    on: page.selected.ids.length === page.allowedCount && page.allowedCount > 0
                    onClicked: page.selectAll(true)
                }
                Chip {
                    text: qsTr("None")
                    on: page.selected.ids.length === 0
                    onClicked: page.selectAll(false)
                }
            }

            Item { width: 1; height: Theme.paddingMedium }
        }

        delegate: TextSwitch {
            width: list.width
            text: modelData.title
            enabled: page.allowed(modelData)
            // (401b) All within the card: the folder is in the text above
            description: page.countText(modelData.count) + " · " + page.sizeText(modelData.bytes)
                         + (page.allWithinCard ? "" : " → " + page.targetText(modelData))
                         + (page.allowed(modelData) ? "" : "\n" + page.reasonText(modelData.blocked))
                         + ((modelData.playing || 0) > 0 ? "\n" + page.playingText(modelData) : "")
            checked: page.isChecked(modelData.podcastId)
            automaticCheck: false
            onClicked: page.toggle(modelData.podcastId)
        }

        footer: Column {
            width: list.width

            Item { width: 1; height: Theme.paddingMedium }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("Selected: %1").arg(page.countText(page.selected.count)) + " · " + page.sizeText(page.selected.bytes)
            }

            // (398) Per target: size against the free space there
            Repeater {
                model: page.selected.lines
                Label {
                    x: Theme.horizontalPageMargin
                    width: list.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: modelData.ok ? Theme.secondaryHighlightColor : Theme.errorColor
                    text: modelData.text
                }
            }
            Label {
                visible: page.selected.copy
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Each file is copied and checked before the old copy is removed.")
            }
            Label {
                visible: page.selected.within
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("The files are moved within the memory card, nothing is copied.")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Kept episodes, archived podcasts and the episode playing stay where they are.")
            }

            Item { width: 1; height: Theme.paddingLarge }
        }

        ViewPlaceholder {
            enabled: page.entries.length === 0
            text: qsTr("All downloads are in place")
        }

        VerticalScrollDecorator {}
    }
}
