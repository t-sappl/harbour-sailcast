// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "TimeFormat.js" as TimeFormat

// (434) The downloaded files of another app (gPodder, Podcatcher, PodQast) - one block per
// place where they lie. Shared by the import pages: which podcasts, what happens with the
// files (leave them where they are, copy, move), a preview of the space and of where the files
// are afterwards, the start; files that exist twice (copied by an earlier version) can lose
// their original. The report is core.appFilesReport (same map as core.gpodderFilesReport).
Column {
    id: section

    property string app: ""
    property string appName: ""
    property string folder: ""          // the base folder of the report ("" = where the app's database says)
    property var report: ({})
    property bool canStart: true
    // (the page counts down a move and the deletion of originals)
    property var remorse: null
    signal started()

    // [] = all podcasts
    property var selected: []
    property int mode: 0                // 0 leave, 1 copy, 2 move
    property var shown: report
    property bool showPodcasts: false
    // (444, review 1.7.3) "Keep played ones" for the pages without their own switch (the
    // gPodder page has one for all places); the setting is "<app>.keepPlayed" as in importApp
    property bool offerKeepPlayed: false
    property bool keepPlayed: core.setting(section.app + ".keepPlayed", "0") === "1"
    readonly property int cleanupDays: parseInt(core.setting("cleanup.days", "7"))

    readonly property var podcastList: report.podcasts || []
    readonly property int leaveCount: shown.leave || 0
    readonly property int copyCount: shown.planned || 0
    readonly property int moveCount: shown.movePlanned || 0
    readonly property int startCount: mode === 0 ? leaveCount : mode === 1 ? copyCount : moveCount
    readonly property string whereText: (shown.folders || []).join(", ")

    width: parent ? parent.width : Screen.width
    spacing: Theme.paddingSmall

    onReportChanged: refresh()

    function size(b) {
        return TimeFormat.size(b || 0, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    function refresh() {
        section.shown = section.selected.length === 0 ? section.report
                                                      : core.appFilesReport(section.app, section.folder, section.selected)
    }
    function isChosen(podcastId) {
        return section.selected.length === 0 || section.selected.indexOf(podcastId) >= 0
    }
    function toggle(podcastId) {
        var list = []
        var all = section.podcastList
        for (var i = 0; i < all.length; ++i) {
            var id = all[i].podcastId
            var on = section.isChosen(id)
            if (id === podcastId) {
                on = !on
            }
            if (on) {
                list = list.concat([id])
            }
        }
        // every podcast chosen = all (also the ones added later); none chosen = nothing
        section.selected = list.length === all.length ? [] : (list.length === 0 ? [-1] : list)
        section.refresh()
    }
    function start() {
        var modeName = section.mode === 0 ? "leave" : section.mode === 1 ? "copy" : "move"
        var app = section.app
        var folder = section.folder
        var ids = section.selected
        if (section.mode === 2 && section.remorse) {
            section.remorse.run(qsTr("Moving the files of %1").arg(section.appName), function() {
                if (core.appFilesStart(app, folder, "move", ids)) {
                    section.started()
                }
            }, undefined, "move " + app + " " + folder + " " + ids.join(","))
            return
        }
        if (core.appFilesStart(app, folder, modeName, ids)) {
            section.started()
        }
    }

    // --- What is there ---------------------------------------------------
    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        color: Theme.primaryColor
        text: qsTr("%n files to take over (%1)", "", section.report.leave || 0).arg(section.size(section.report.leaveBytes))
    }
    Label {
        visible: section.whereText !== ""
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: qsTr("They lie in: %1").arg(section.whereText)
    }

    // --- Which podcasts --------------------------------------------------
    // (440, Thomas 17 Dec: the folded row was too discreet) A row like the other
    // choices of the app: label, value in the accent colour, arrow, and a hint
    ValueButton {
        id: podcastsRow
        visible: section.podcastList.length > 1
        width: parent.width
        label: qsTr("Choose podcasts")
        value: (section.selected.length === 0 ? qsTr("All %n podcasts", "", section.podcastList.length)
                                              : qsTr("%1 of %2 podcasts").arg(section.selected[0] === -1 ? 0 : section.selected.length)
                                                                         .arg(section.podcastList.length))
               + (section.showPodcasts ? " ▴" : " ▾")
        onClicked: section.showPodcasts = !section.showPodcasts
    }
    Label {
        visible: podcastsRow.visible && !section.showPodcasts
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: qsTr("Tap to take over only some of the podcasts.")
    }
    Repeater {
        model: section.showPodcasts ? section.podcastList : []
        TextSwitch {
            automaticCheck: false
            checked: section.isChosen(modelData.podcastId)
            text: modelData.title
            description: qsTr("%n files", "", modelData.count) + " · " + section.size(modelData.bytes)
            onClicked: section.toggle(modelData.podcastId)
        }
    }

    // --- What happens with the files --------------------------------------
    ComboBox {
        id: modeBox
        width: parent.width
        label: qsTr("The files")
        currentIndex: section.mode
        onCurrentIndexChanged: section.mode = currentIndex
        menu: ContextMenu {
            MenuItem { text: qsTr("Leave them where they are") }
            MenuItem { text: qsTr("Copy them to Sailcast") }
            MenuItem { text: qsTr("Move them to Sailcast") }
        }
    }
    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: section.mode === 0
              ? qsTr("Sailcast plays the files from where they lie now and marks them as Keep: they are never deleted automatically and need no extra space. They stay in %1's folder: if you delete them there (or in %1), they are gone in Sailcast too.").arg(section.appName)
              : section.mode === 1
                ? qsTr("Sailcast copies the files into its own folders (as set for each podcast: phone, Music folder or memory card). The originals stay where they are – delete them later to free the space.")
                : qsTr("Sailcast moves the files into its own folders: afterwards they are no longer in %1. A file that cannot be moved (a link, a file cut off, a read-only card) is copied instead.").arg(section.appName)
    }

    // (444) Copied or moved played episodes: Keep, or the clean-up deletes them after the days set
    TextSwitch {
        visible: section.offerKeepPlayed && section.mode !== 0 && (section.shown.playedCount || 0) > 0
        automaticCheck: false
        checked: section.keepPlayed
        text: qsTr("Keep played ones")
        description: qsTr("Marks the played episodes you take over as Keep (never deleted automatically).")
        onClicked: {
            core.setSetting(section.app + ".keepPlayed", section.keepPlayed ? "0" : "1")
            section.keepPlayed = !section.keepPlayed
        }
    }
    Label {
        visible: section.offerKeepPlayed && section.mode !== 0 && (section.shown.playedCount || 0) > 0
                 && !section.keepPlayed && section.cleanupDays >= 0
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: qsTr("%1 of them are already played. Without “Keep played ones”, Sailcast deletes them after %n days (setting “Delete played downloads”, or the podcast’s own).", "", section.cleanupDays)
              .arg(section.shown.playedCount || 0)
    }

    // --- Preview: what it needs and where the files are afterwards --------
    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.primaryColor
        text: section.mode === 0
              ? qsTr("Afterwards: %n files in %1, none in Sailcast's folders. Space needed: none.", "", section.leaveCount)
                .arg(section.whereText !== "" ? section.whereText : section.appName)
              : section.mode === 1
                ? qsTr("Needs %1. Free: %2 on the phone").arg(section.size(section.shown.copyBytes))
                                                          .arg(section.size((section.shown.freePhone || 0) > 0 ? section.shown.freePhone : 0))
                  + ((section.shown.freeCard !== undefined && section.shown.freeCard >= 0) ? ", " + qsTr("%1 on the memory card").arg(section.size(section.shown.freeCard)) : "")
                  + ". " + qsTr("Afterwards: %n files in Sailcast's folders, the originals stay.", "", section.copyCount)
                : qsTr("Afterwards: %n files in Sailcast's folders, gone from %1.", "", section.moveCount - (section.shown.moveCopied || 0))
                  .arg(section.appName)
                  + ((section.shown.moveCopied || 0) > 0 ? " " + qsTr("%n copied instead.", "", section.shown.moveCopied) : "")
    }
    PlaceBar {
        // (only the phone: with a memory card the files go to both, by podcast)
        visible: section.mode === 1 && (section.shown.freePhone || 0) > 0 && !(section.shown.freeCard >= 0)
        name: qsTr("Space")
        detail: qsTr("needs %1 of %2 free").arg(section.size(section.shown.copyBytes)).arg(section.size(section.shown.freePhone))
        fraction: Math.min(1, (section.shown.copyBytes || 0) / Math.max(1, section.shown.freePhone || 1))
    }
    Label {
        visible: text !== ""
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.errorColor
        text: {
            if (section.mode === 0)
                return ""
            var l = []
            var notFit = section.mode === 1 ? (section.shown.notFit || 0) : (section.shown.moveNotFit || 0)
            if (notFit > 0)
                l = l.concat([qsTr("Fits: %1 files. Does not fit: %n files (%2) – they stay where they are; the newest unplayed ones go first. Free some space and take over the rest later, or leave them where they are.", "", notFit)
                              .arg(section.mode === 1 ? section.copyCount : section.moveCount)
                              .arg(section.size(section.shown.notFitBytes))])
            if ((section.shown.cardUnavailable || 0) > 0)
                l = l.concat([qsTr("%n belong on the memory card, which is not ready", "", section.shown.cardUnavailable)])
            if ((section.shown.tooBig || 0) > 0)
                l = l.concat([qsTr("%n files of 4 GB or more do not fit on the memory card (FAT32)", "", section.shown.tooBig)])
            return l.join("\n")
        }
    }
    ActionPill {
        x: Theme.horizontalPageMargin
        kind: "primary"
        enabled: section.canStart && section.startCount > 0
        text: section.mode === 0 ? qsTr("Take over %n files", "", section.startCount)
                                 : section.mode === 1 ? qsTr("Copy %n files", "", section.startCount)
                                                      : qsTr("Move %n files", "", section.startCount)
        onClicked: section.start()
    }

    // --- Files that exist twice -------------------------------------------
    Label {
        visible: (section.report.twice || 0) > 0
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.primaryColor
        text: qsTr("%n files (%1) exist twice: in Sailcast and here as the original.", "", section.report.twice || 0)
              .arg(section.size(section.report.twiceBytes))
    }
    Label {
        visible: (section.report.twice || 0) > 0
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: qsTr("Deleting the originals frees the space. Only originals with exactly the size of Sailcast's file are deleted; Sailcast's files stay. %1 no longer finds them.").arg(section.appName)
    }
    ActionPill {
        visible: (section.report.twice || 0) > 0
        x: Theme.horizontalPageMargin
        kind: "destructive"
        enabled: section.canStart
        text: qsTr("Delete %n originals", "", section.report.twice || 0)
        onClicked: {
            var app = section.app
            var folder = section.folder
            if (section.remorse) {
                section.remorse.run(qsTr("Deleting %n originals", "", section.report.twice || 0), function() {
                    core.appFilesDeleteOriginals(app, folder)
                    section.started()
                }, undefined, "originals " + app + " " + folder)
            }
        }
    }
}
