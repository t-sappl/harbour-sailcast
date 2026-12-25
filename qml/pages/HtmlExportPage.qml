// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (294) The web page of the subscriptions: one HTML file (folders, covers,
// last episodes with chapters and bookmarks, links, OPML per folder and a
// selection to save as OPML). With chapters the missing ones are loaded
// first - the page says how many, shows the progress and can stop (the file
// is then written with what was loaded). The switches are remembered;
// bookmarks and listening time are off by default (private).
Page {
    // (338) No player bar here (choice/settings-like page, PlayerBar.isHiddenPage)
    readonly property bool hidesPlayerBar: true
    id: page
    objectName: "htmlExportPage"

    // (479) The quick overview of the listening instead of the full list
    property bool overview: false
    property string period: "year"      // "30", "year", "last", "all"
    readonly property var periods: ["30", "year", "last", "all"]
    property var overviewInfo: overview ? core.overviewPreview(period, langBox.lang) : ({})
    property bool painting: false
    property string overviewPath: ""
    readonly property bool overviewPicture: overviewPath.substring(overviewPath.length - 4) === ".png"

    // (480) The days the overview really counts, small under "Period"
    function rangeText() {
        var info = page.overviewInfo
        if (!info.from) {
            return info.period || ""
        }
        var pattern = qsTr("d MMM yyyy")
        var end = page.period === "last" ? Qt.formatDate(new Date(info.to), pattern) : qsTr("today")
        return Qt.formatDate(new Date(info.from), pattern) + " \u2013 " + end
    }

    function startOverview(picture) {
        var replace = false
        var go = function() {
            page.painting = true
            page.overviewPath = ""
            core.startOverview({
                "period": page.period,
                "title": titleField.text,
                "lang": langBox.lang,
                "excluded": page.excluded,
                "picture": picture,
                "replace": replace
            })
        }
        var info = core.exportFileInfo(picture ? "overviewPng" : "overviewHtml", 0)
        if (!info.exists) {
            go()
            return
        }
        var fileDialog = pageStack.push(Qt.resolvedUrl("ExportFileDialog.qml"), { info: info })
        fileDialog.accepted.connect(function() {
            replace = fileDialog.replace
            page.whenIdle(go)
        })
    }
    Connections {
        target: core
        onOverviewFinished: {
            page.painting = false
            page.overviewPath = path
            if (path.length > 0) {
                resultTimer.restart()
            }
        }
    }

    property var folders: []
    // (479, review) The overview is about all folders: the choice of the full list does not count there
    readonly property var usedFolders: page.overview ? [] : page.folders
    // (348) Podcasts left out (ids), kept in htmlExport.excluded
    property var excluded: {
        var text = core.setting("htmlExport.excluded", "")
        var list = []
        var parts = text.length > 0 ? text.split(",") : []
        for (var i = 0; i < parts.length; i++) {
            var id = parseInt(parts[i], 10)
            if (id > 0) {
                list.push(id)
            }
        }
        return list
    }
    onExcludedChanged: {
        core.setSetting("htmlExport.excluded", page.excluded.join(","))
        previewTimer.restart()
    }
    // (481) Counted a moment after the page is shown, once per choice of folders and podcasts:
    // "Overview" and back does not count again
    property var counted: ({})
    function recount() {
        var key = JSON.stringify(page.usedFolders) + "|" + page.excluded.join(",")
        var found = page.counted[key]
        if (!found) {
            found = core.htmlExportPreview(page.usedFolders, page.excluded)
            page.counted[key] = found
        }
        page.preview = found
    }
    property var preview: ({ "podcasts": 0, "skipped": 0, "excluded": 0, "chapterEpisodes": 0, "chapterEpisodesAll": 0, "episodesAll": 0 })
    property bool running: false
    property bool building: false
    property int buildDone: 0
    property int buildTotal: 0
    // (436) The file of the last export, shown with "Open in browser" / "Share …"
    property string resultPath: ""
    // (465) The newest page still in Downloads, shown until a new one was made here
    readonly property var lastFile: core.lastHtmlExport()
    // The result stands below the button: scrolled to it when it is out of sight
    Timer {
        id: resultTimer
        interval: 60
        onTriggered: {
            var result = page.overview ? overviewResult : fullResult
            var bottom = result.mapToItem(column, 0, result.height).y + Theme.paddingLarge
            resultScroll.to = Math.max(0, Math.min(bottom - flick.height, flick.contentHeight - flick.height))
            if (resultScroll.to > flick.contentY) {
                resultScroll.start()
            }
        }
    }
    NumberAnimation {
        id: resultScroll
        target: flick
        property: "contentY"
        duration: 300
        easing.type: Easing.InOutQuad
    }
    property int done: 0
    property int total: 0

    function options() {
        return {
            "descriptions": descriptionsSwitch.checked,
            "episodes": episodesBox.currentIndex,
            "episodeNotes": episodesBox.currentIndex > 0 && notesSwitch.checked,
            "chapters": episodesBox.currentIndex > 0 && chaptersSwitch.checked,
            "bookmarks": episodesBox.currentIndex > 0 && bookmarksSwitch.checked,
            "statistics": statisticsBox.currentIndex,
            "lang": langBox.lang,
            "excluded": page.excluded
        }
    }

    // (304, Thomas 13 Nov: "Share" after "Save" loaded all 11 000 episodes
    // again) The file made last on this page, with what it was made from:
    // unchanged choices use it again
    property string lastPath: ""
    property string lastKey: ""
    property string _pendingKey: ""
    function choiceKey() {
        return JSON.stringify(page.folders) + JSON.stringify(page.options())
    }

    // (436, Thomas 14 Dec) Save, then the page shows the file with "Open in
    // browser" and "Share …" (ExportResult) - the share menu has no "Open".
    // Today's file already there: replace it or a new one ("-2", "-3" …).
    function start() {
        if (page.lastPath.length > 0 && page.lastKey === page.choiceKey()) {
            appWindow.showMessage(qsTr("Saved as %1").arg(page.lastPath.substring(page.lastPath.lastIndexOf("/") + 1)))
            return
        }
        page._pendingKey = page.choiceKey()
        var replace = false
        var go = function() {
            page.running = true
            page.building = false
            page.done = 0
            page.total = 0
            var options = page.options()
            options.replace = replace
            core.startHtmlExport(page.folders, options)
        }
        var loads = episodesBox.currentIndex > 0 && chaptersSwitch.checked && page.chaptersToLoad > 0
        var checkData = function() {
            if (!loads || core.downloadAllowed()) {
                go()
                return
            }
            var dialog = pageStack.push(Qt.resolvedUrl("MobileDataDialog.qml"), {
                acceptLabel: qsTr("Load"),
                message: qsTr("Downloads are set to Wi-Fi only. Load the chapters of %n episodes over mobile data anyway?", "", page.chaptersToLoad)
            })
            dialog.accepted.connect(go)
        }
        var info = core.exportFileInfo("html", 0)
        if (!info.exists) {
            checkData()
            return
        }
        var fileDialog = pageStack.push(Qt.resolvedUrl("ExportFileDialog.qml"), { info: info })
        fileDialog.accepted.connect(function() {
            replace = fileDialog.replace
            // The second question only once the first dialog has gone
            page.whenIdle(checkData)
        })
    }
    function whenIdle(fn) {
        if (!pageStack.busy) {
            fn()
            return
        }
        var wait = function() {
            if (!pageStack.busy) {
                pageStack.busyChanged.disconnect(wait)
                fn()
            }
        }
        pageStack.busyChanged.connect(wait)
    }

    // Chapters still to load for the chosen episodes
    readonly property int chaptersToLoad: episodesBox.currentIndex === 2 ? preview.chapterEpisodesAll : preview.chapterEpisodes

    Timer {
        id: previewTimer
        interval: 80
        running: true
        onTriggered: page.whenIdle(page.recount)    // not during the page transition
    }
    // (330) A new folder choice: count again
    onUsedFoldersChanged: previewTimer.restart()

    // (330, Thomas 15 Nov: the choice was gone since 326) Folders of the web
    // page, chosen here (as for the OPML file, but its own choice);
    // [] = everything, [-1] = none (Save/Share then off: 0 podcasts)
    function foldersText() {
        if (page.folders.length === 0) {
            return qsTr("Everything")
        }
        if (page.folders.length === 1 && page.folders[0] === -1) {
            return qsTr("None")
        }
        var names = []
        var list = core.folders()
        for (var i = 0; i < list.length; i++) {
            if (page.folders.indexOf(list[i].folderId) >= 0) {
                names.push(list[i].name)
            }
        }
        if (page.folders.indexOf(0) >= 0) {
            names.push(qsTr("Other podcasts"))
        }
        return names.join(", ")
    }

    function remember(key, on) {
        core.setSetting("htmlExport." + key, on ? "1" : "0")
    }

    Connections {
        target: core
        onHtmlExportProgress: {
            page.done = done
            page.total = total
        }
        onHtmlExportBuilding: {
            page.building = true
            page.buildDone = done
            page.buildTotal = total
        }
        onHtmlExportFinished: {
            page.running = false
            page.building = false
            page.counted = ({})     // chapters were loaded
            page.recount()
            if (path.length === 0) {
                return
            }
            var name = path.substring(path.lastIndexOf("/") + 1)
            // A cancelled export (chapters only partly loaded) is not kept
            page.lastPath = cancelled ? "" : path
            page.lastKey = cancelled ? "" : page._pendingKey
            page.resultPath = path
            resultTimer.restart()
            if (cancelled) {
                appWindow.showMessage(qsTr("Saved as %1 (with the chapters loaded so far)").arg(name))
            }
        }
    }


    SilicaFlickable {
        id: flick
        anchors.fill: parent
        onMovementStarted: resultScroll.stop()
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingSmall

            PageHeader { title: qsTr("Share my podcasts") }

            // (479) What to share: the list of all podcasts, or the overview of the listening
            ComboBox {
                id: kindBox
                enabled: !page.running && !page.painting
                label: qsTr("Page")
                description: page.overview ? qsTr("Your listening at a glance, as a web page or a picture")
                                           : qsTr("All podcasts with details, as a web page")
                currentIndex: page.overview ? 1 : 0
                menu: ContextMenu {
                    MenuItem { text: qsTr("Full list") }
                    MenuItem { text: qsTr("Overview") }
                }
                onCurrentIndexChanged: page.overview = currentIndex === 1
            }

            // (480) Saving stands above the choices: below them it was not seen
            Column {
                visible: !page.overview
                width: parent.width
                spacing: Theme.paddingMedium

                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.secondaryHighlightColor
                    font.pixelSize: Theme.fontSizeSmall
                    text: qsTr("One web page with your %n podcasts, for any browser.", "", page.preview.podcasts)
                }

                // Progress while chapters are loaded, then while the page is put together
                ProgressBar {
                    visible: page.running && (page.building ? page.buildTotal > 0 : page.total > 0)
                    width: parent.width
                    minimumValue: 0
                    maximumValue: Math.max(1, page.building ? page.buildTotal : page.total)
                    value: page.building ? page.buildDone : page.done
                    label: page.building ? qsTr("Building the page %1 / %2").arg(page.buildDone).arg(page.buildTotal)
                                         : qsTr("Loading chapters %1 / %2").arg(page.done).arg(page.total)
                }

                ActionPill {
                    visible: page.running && !page.building
                    kind: "secondary"
                    x: Theme.horizontalPageMargin
                    text: qsTr("Stop and save what is loaded")
                    onClicked: core.cancelHtmlExport()
                }

                ActionPill {
                    visible: !page.running
                    enabled: page.preview.podcasts > 0
                    kind: "primary"
                    x: Theme.horizontalPageMargin
                    text: qsTr("Save to Downloads folder")
                    onClicked: page.start()
                }

                Item { width: 1; height: Theme.paddingLarge; visible: page.resultPath.length > 0 && !page.running }

                ExportResult {
                    id: fullResult
                    visible: page.resultPath.length > 0 && !page.running
                    path: page.resultPath
                    shareTitle: qsTr("Share my podcasts")
                }

                // (466) The file made earlier, in a section of its own
                SectionHeader {
                    visible: lastResult.visible
                    text: qsTr("Last file")
                }
                ExportResult {
                    id: lastResult
                    visible: path.length > 0 && page.resultPath.length === 0
                    enabled: !page.running
                    opacity: enabled ? 1.0 : 0.4
                    earlier: true
                    path: page.lastFile.path || ""
                    detail: TimeFormat.dateTime(page.lastFile.modified || 0, qsTr("today"), qsTr("yesterday"), "")
                            + " · " + TimeFormat.size(page.lastFile.bytes, qsTr("%1 MB"), qsTr("%1 GB"))
                            + " · " + qsTr("in Downloads")
                    shareTitle: qsTr("Share my podcasts")
                }
            }

            Column {
                visible: page.overview
                width: parent.width
                spacing: Theme.paddingLarge

                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                    text: qsTr("Shows your listening time and your most listened podcasts – private until you share it. Podcasts with a login and local folders are not named.")
                }
                Flow {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    spacing: Theme.paddingMedium
                    enabled: !page.painting && (page.overviewInfo.seconds || 0) >= 60
                    opacity: enabled ? 1.0 : 0.4
                    ActionPill {
                        kind: "primary"
                        text: qsTr("Save as picture")
                        onClicked: page.startOverview(true)
                    }
                    ActionPill {
                        kind: "secondary"
                        text: qsTr("Save as web page")
                        onClicked: page.startOverview(false)
                    }
                }
                BusyIndicator {
                    visible: running
                    anchors.horizontalCenter: parent.horizontalCenter
                    size: BusyIndicatorSize.Medium
                    running: page.painting
                }
                Image {
                    visible: page.overviewPicture
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: Math.round(parent.width * 0.6)
                    height: Math.round(width * 16 / 9)
                    // Another picture may have the same name
                    cache: false
                    asynchronous: true
                    sourceSize.width: width
                    source: page.overviewPicture ? "file://" + page.overviewPath : ""
                }
                ExportResult {
                    id: overviewResult
                    path: page.overviewPath
                    mimeType: page.overviewPicture ? "image/png" : "text/html"
                    shareTitle: qsTr("Share my podcasts")
                }
            }

            SectionHeader {
                visible: !page.overview
                text: qsTr("Content")
            }

            Column {
                visible: page.overview
                width: parent.width
                spacing: Theme.paddingSmall

                ComboBox {
                    enabled: !page.painting
                    label: qsTr("Period")
                    description: (page.overviewInfo.seconds || 0) < 60
                                 ? qsTr("Nothing listened to in this period")
                                 : page.rangeText() + " \u00b7 "
                                   + TimeFormat.length(page.overviewInfo.seconds, qsTr("%1 h %2 min"), qsTr("%1 min"))
                    currentIndex: Math.max(0, page.periods.indexOf(page.period))
                    menu: ContextMenu {
                        MenuItem { text: qsTr("30 days") }
                        MenuItem { text: qsTr("This year") }
                        MenuItem { text: qsTr("Last year") }
                        MenuItem { text: qsTr("All") }
                    }
                    onCurrentIndexChanged: page.period = page.periods[Math.max(0, currentIndex)]
                }
                // (481) The placeholder is the default title: the header says what the field is
                SectionHeader { text: qsTr("Headline") }
                TextField {
                    id: titleField
                    enabled: !page.painting
                    width: parent.width
                    label: ""
                    placeholderText: page.overviewInfo.title || qsTr("Headline")
                    EnterKey.iconSource: "image://theme/icon-m-enter-close"
                    EnterKey.onClicked: focus = false
                }
            }

            // (330) Which folders go into the page
            ValueButton {
                rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2    // (482) room for the arrow
                visible: !page.overview && core.folders().length > 0
                enabled: !page.running
                label: qsTr("Folders")
                value: page.foldersText()
                onClicked: {
                    var selectPage = pageStack.push(Qt.resolvedUrl("FolderSelectPage.qml"), { selected: page.folders })
                    selectPage.selectedChanged.connect(function() { page.folders = selectPage.selected })
                }
                PageArrow {}
            }

            // (348) Single podcasts of the chosen folders
            ValueButton {
                rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2    // (482) room for the arrow
                enabled: !page.running
                label: qsTr("Podcasts")
                value: page.preview.excluded > 0
                       ? qsTr("%1 of %2").arg(page.preview.podcasts).arg(page.preview.podcasts + page.preview.excluded)
                       : qsTr("All")
                onClicked: {
                    var choice = pageStack.push(Qt.resolvedUrl("HtmlExportPodcastsPage.qml"),
                                                { folders: page.usedFolders, excluded: page.excluded })
                    choice.excludedChanged.connect(function() { page.excluded = choice.excluded })
                }
                PageArrow {}
            }

            Column {
                visible: !page.overview
                width: parent.width
                spacing: Theme.paddingSmall

                Label {
                    visible: page.preview.skipped > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.secondaryHighlightColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: qsTr("%n private feeds (with a password or a personal link) are left out.", "", page.preview.skipped)
                }

                TextSwitch {
                    id: descriptionsSwitch
                    enabled: !page.running
                    text: qsTr("Descriptions")
                    checked: core.setting("htmlExport.descriptions", "1") === "1"
                    onCheckedChanged: page.remember("descriptions", checked)
                }

                ComboBox {
                    id: episodesBox
                    enabled: !page.running
                    label: qsTr("Episodes")
                    description: currentIndex === 2
                                 ? qsTr("All %n episodes: 5 shown, the others folded under \"More episodes\". Makes the file bigger.", "", page.preview.episodesAll)
                                 : qsTr("Title, date, length and whether you played it")
                    currentIndex: parseInt(core.setting("htmlExport.episodes", "1"))
                    menu: ContextMenu {
                        MenuItem { text: qsTr("None") }
                        MenuItem { text: qsTr("Last 5") }
                        MenuItem { text: qsTr("All") }
                    }
                    onCurrentIndexChanged: core.setSetting("htmlExport.episodes", String(currentIndex))
                }

                TextSwitch {
                    id: notesSwitch
                    enabled: episodesBox.currentIndex > 0 && !page.running
                    text: qsTr("Descriptions of these episodes")
                    description: qsTr("Already on the phone with the episodes, nothing is loaded")
                    checked: core.setting("htmlExport.episodeNotes", "1") === "1"
                    onCheckedChanged: page.remember("episodeNotes", checked)
                }

                TextSwitch {
                    id: chaptersSwitch
                    enabled: episodesBox.currentIndex > 0 && !page.running
                    text: qsTr("Chapters of these episodes")
                    description: (page.chaptersToLoad > 0
                                  ? qsTr("Loads the chapters of %n episodes from the internet first.", "", page.chaptersToLoad)
                                  : qsTr("All known chapters are already loaded."))
                                 + " " + qsTr("Chapters only inside the audio file are missing for episodes that are not downloaded.")
                    checked: core.setting("htmlExport.chapters", "0") === "1"
                    onCheckedChanged: page.remember("chapters", checked)
                }

                TextSwitch {
                    id: bookmarksSwitch
                    enabled: episodesBox.currentIndex > 0 && !page.running
                    text: qsTr("Bookmarks of these episodes")
                    description: qsTr("Your own bookmarks with their notes – private")
                    checked: core.setting("htmlExport.bookmarks", "0") === "1"
                    onCheckedChanged: page.remember("bookmarks", checked)
                }

                ComboBox {
                    id: statisticsBox
                    enabled: !page.running
                    label: qsTr("Listening statistics")
                    description: currentIndex === 2
                                 ? qsTr("Contains detailed listening habits: top podcasts, weekdays, time per podcast – private")
                                 : currentIndex === 1
                                   ? qsTr("Total time, time saved by speed, episodes – folded at the top of the page")
                                   : qsTr("Not in the page")
                    currentIndex: parseInt(core.setting("htmlExport.statistics", "0"))
                    menu: ContextMenu {
                        MenuItem { text: qsTr("None") }
                        MenuItem { text: qsTr("Totals only") }
                        MenuItem { text: qsTr("Everything") }
                    }
                    onCurrentIndexChanged: core.setSetting("htmlExport.statistics", String(currentIndex))
                }
            }

            // (454) The texts of the page (labels, dates, statistics)
            ExportLanguageBox {
                id: langBox
                enabled: !page.running
                hint: qsTr("The texts of the page, not of the app")
            }
        }
        VerticalScrollDecorator {}
    }
}
