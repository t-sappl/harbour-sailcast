// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (422) The page "gpodder-sailfish" (opened from Import and export): at the
// top the database of the old app (subscriptions, played episodes,
// positions), below the downloads - the second part depends on the first
// (the files are matched to the episodes through the imported database):
// its buttons stay off and a fixed hint says so until the import has
// worked; the search starts by itself right after it.
// (420, GPODDER-FILES-PLAN.md "Build 2"; 421 search) The downloads of
// gpodder-sailfish. Its database names the podcast folders and files, not
// the folder they lie in (that is in gPodder's settings, which Sailcast may
// not read), so Sailcast looks for them where it may read: Downloads, Music,
// Videos, the memory card (core.gpodderFilesSearch, a worker). Each place
// found is listed with its own report and its choices: copy (the original
// stays) or, when every file there is a rename on the same file system or
// card, move (with a countdown). What is found nowhere is most likely still
// in gPodder's own folder: the help says how to bring it to Downloads. The
// work is done by the move job of "Move downloads"; progress and Stop as
// there. A folder chosen by hand is searched too (rarely needed).
Page {
    id: page
    objectName: "gpodderFilesPage"
    readonly property bool hidesPlayerBar: true

    // (422) The file of the last successful import (the downloads are matched
    // through it); chosenDb: what the file picker gave, imported by "Import"
    property string dbPath: core.setting("gpodder.dbPath", "")
    property string chosenDb: dbPath
    property int revision: 0
    readonly property var importInfo: revision >= 0 ? core.gpodderImportInfo() : ({})
    readonly property bool imported: importInfo.imported === true && dbPath !== ""
    property string extraFolder: core.setting("gpodder.filesBase", "")
    property var search: core.gpodderSearch
    property bool showHelp: false
    property bool showDbHelp: false      // (424) always closed at first: the command is needed once
    // (424) "Keep played ones": the played episodes taken over are marked Keep
    readonly property bool keepPlayed: revision >= 0 ? core.setting("gpodder.keepPlayed", "0") === "1" : false
    readonly property int cleanupDays: revision >= 0 ? parseInt(core.setting("cleanup.days", "7")) : 7
    property int playedTotal: 0
    property var move: core.moveStatus
    readonly property bool running: move.running === true && move.gpodder === true
    readonly property bool otherRunning: move.running === true && move.gpodder !== true
    readonly property bool searching: search.running === true
    readonly property bool searched: search.done === true && imported
    readonly property var locations: search.locations || []
    readonly property int notFound: search.notFound || 0
    onLocationsChanged: {
        var n = 0
        for (var i = 0; i < locations.length; ++i)
            n += locations[i].playedCount || 0
        playedTotal = n
    }
    readonly property bool canStart: searched && !searching && !move.running && !remorse.visible
    property bool wasRunning: false

    // The file picker closes itself; the path is taken once this page is
    // active again (as on ImportExportPage)
    property string pendingDb: ""

    function size(b) {
        return TimeFormat.size(b || 0, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    function fileName(path) {
        return path.substring(path.lastIndexOf("/") + 1)
    }
    // the home folder is shown as "~" (a path below Downloads, say)
    function shortPath(path) {
        return path.replace(/^\/home\/[^\/]+/, "~")
    }
    function startSearch() {
        core.gpodderFilesSearch(page.dbPath, page.extraFolder)     // (no file: clears)
    }
    function chooseDb() {
        page.pendingDb = ""
        pageStack.push(filePicker, { nameFilters: ["*.minidb", "Database*", "database*", "*.db", "*.sqlite"] })
    }
    // (422) The import; right after it the search for the files
    function importDb() {
        if (core.importGpodder(page.chosenDb)) {
            page.dbPath = page.chosenDb
            page.startSearch()
        }
        page.revision++
    }
    function chooseFolder() {
        var component = Qt.createComponent(Qt.resolvedUrl("GpodderFolderPicker.qml"))
        if (component.status !== Component.Ready) {
            console.warn("gPodder folder picker not available: " + component.errorString())
            appWindow.showMessage(qsTr("The folder picker is not available"))
            return
        }
        appWindow.cardPickerOpen = true
        var picker = pageStack.push(component)
        picker.picked.connect(function(folder) {
            var path = String(folder)
            if (path.indexOf("file://") === 0) {
                path = decodeURIComponent(path.substring(7))
            }
            page.extraFolder = path
            core.setSetting("gpodder.filesBase", path)
            page.startSearch()
        })
    }

    onStatusChanged: {
        if (status === PageStatus.Active) {
            appWindow.cardPickerOpen = false
            if (pendingDb.length > 0) {
                chosenDb = pendingDb     // (422) only imported by the button
                pendingDb = ""
            }
        }
    }
    Component.onDestruction: appWindow.cardPickerOpen = false
    // The search starts by itself (a worker; the page stays usable). Opened
    // again while its job runs: the search follows at the job's end
    Component.onCompleted: {
        if (running) {
            wasRunning = true
        } else if (imported) {
            startSearch()
        }
    }

    onSearchedChanged: {
        // Nothing found anywhere: the help is what is needed
        if (searched && locations.length === 0 && notFound > 0) {
            showHelp = true
        }
    }

    Connections {
        target: core
        onSettingsChanged: page.revision++
        onMoveStatusChanged: {
            var m = core.moveStatus
            // The job ended: search again (what is left, or "all here")
            if (page.wasRunning && m.running !== true) {
                page.wasRunning = false
                page.startSearch()
            } else if (m.running === true && m.gpodder === true) {
                page.wasRunning = true
            }
        }
    }

    Component {
        id: filePicker
        FilePickerPage {
            onSelectedContentPropertiesChanged: page.pendingDb = selectedContentProperties.filePath
        }
    }

    RemorsePopup {
        id: remorse
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        PullDownMenu {
            enabled: !page.running
            visible: enabled
            MenuItem {
                text: qsTr("Search again")
                enabled: page.imported && !page.searching && !page.running
                onClicked: page.startSearch()
            }
        }

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingSmall

            PageHeader {
                title: qsTr("gPodder import")
            }

            // --- 1. The database ------------------------------------
            SectionHeader { text: qsTr("Subscriptions and history") }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: qsTr("Takes over podcasts, played episodes and positions.")
            }
            ImportExportItem {
                title: qsTr("Database file")
                enabled: !page.running && !remorse.visible
                description: page.chosenDb !== "" ? page.fileName(page.chosenDb)
                                                  : qsTr("None chosen")
                onClicked: page.chooseDb()
            }
            ActionPill {
                x: Theme.horizontalPageMargin
                kind: "primary"
                enabled: page.chosenDb !== "" && !page.running && !remorse.visible
                text: qsTr("Import")
                onClicked: page.importDb()
            }
            Label {
                visible: (page.importInfo.error || "") !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.errorColor
                text: page.importInfo.error || ""
            }
            // (424) The result in one line, the time small below it
            Label {
                visible: page.importInfo.imported === true && (page.importInfo.error || "") === ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("%n podcasts", "", page.importInfo.podcasts || 0) + " · "
                      + TimeFormat.grouped(qsTr("%n episodes", "", page.importInfo.episodes || 0), page.importInfo.episodes || 0) + " · "
                      + TimeFormat.grouped(qsTr("%1 played").arg(page.importInfo.played || 0), page.importInfo.played || 0)
            }
            Label {
                visible: page.importInfo.imported === true && (page.importInfo.error || "") === ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: page.importInfo.today === true ? qsTr("Imported today, %1").arg(page.importInfo.time || "")
                                                     : qsTr("Imported %1").arg((page.importInfo.date || "") + ", " + (page.importInfo.time || ""))
            }
            // (424) How to get the file: closed, under the button (it is needed once)
            BackgroundItem {
                width: parent.width
                height: dbHelpTitle.height + 2 * Theme.paddingMedium
                onClicked: page.showDbHelp = !page.showDbHelp
                Label {
                    id: dbHelpTitle
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.Wrap
                    color: parent.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: qsTr("Where do I find the database?") + (page.showDbHelp ? "\u00a0▴" : "\u00a0▾")
                }
            }
            Column {
                visible: page.showDbHelp
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("Because of the app protection (Sailjail), Sailcast cannot look into gPodder's folder. Copy its database to Downloads once, in the terminal or with a file manager:")
                }
                Label {
                    width: parent.width
                    // (426) Breaks after a "/" (zero width space), not inside a name
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    font.family: "monospace"
                    color: Theme.highlightColor
                    text: "cp ~/.local/share/harbour-org.gpodder.sailfish/Database.minidb ~/Downloads/".replace(/\//g, "/\u200b")
                }
            }

            // --- 2. The downloads ------------------------------------
            SectionHeader { text: qsTr("Downloads") }

            // (424) One dim line until the import has worked
            Label {
                visible: !page.imported
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: qsTr("Available after the import.")
            }

            // --- Searching --------------------------------------------
            Row {
                visible: page.searching
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingMedium
                BusyIndicator {
                    id: busy
                    size: BusyIndicatorSize.Small
                    running: page.searching
                    anchors.verticalCenter: parent.verticalCenter
                }
                Label {
                    width: parent.width - busy.width - Theme.paddingMedium
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("Looking in Downloads, Music, Videos and on the memory card …")
                }
            }
            Label {
                visible: page.searched && !page.searching && (page.search.error || "") !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.errorColor
                text: qsTr("Cannot read it: %1").arg(page.search.error || "")
            }

            // --- What was found (not while the job runs) -------------
            Column {
                id: result
                visible: page.searched && !page.searching && !page.running && (page.search.error || "") === ""
                width: parent.width
                spacing: Theme.paddingSmall

                // (424) One line: "✓ All taken over (8 downloads in gPodder)" or "8 downloads in gPodder · 3 already in Sailcast"
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.highlightColor
                    text: {
                        var inGpodder = qsTr("%n downloads in gPodder", "", page.search.total || 0)
                        if (page.locations.length === 0 && page.notFound === 0 && (page.search.alreadyHere || 0) > 0)
                            return "✓ " + qsTr("All taken over") + " (" + inGpodder + ")"
                        if ((page.search.alreadyHere || 0) > 0)
                            return inGpodder + "\u00a0· " + qsTr("%1 already in Sailcast").arg(page.search.alreadyHere)
                        return inGpodder
                    }
                }
                Label {
                    visible: (page.search.unknown || 0) > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("%n from podcasts that are not in Sailcast (import the database first)", "",
                               page.search.unknown || 0)
                }
                // (424) "Keep played ones": once for all places, when played episodes are among the files
                TextSwitch {
                    visible: page.playedTotal > 0
                    automaticCheck: false
                    checked: page.keepPlayed
                    text: qsTr("Keep played ones")
                    description: qsTr("Marks the played episodes you take over as Keep (never deleted automatically). Files from the download folder move to the Music folder.")
                    onClicked: core.setSetting("gpodder.keepPlayed", page.keepPlayed ? "0" : "1")
                }

                // One block per place
                Repeater {
                    model: page.locations
                    Column {
                        id: place
                        readonly property var loc: modelData
                        readonly property int planned: loc.planned || 0
                        width: result.width
                        spacing: Theme.paddingSmall

                        SectionHeader {
                            text: place.loc.place || ""
                        }
                        Label {
                            x: Theme.horizontalPageMargin
                            width: parent.width - 2 * Theme.horizontalPageMargin
                            wrapMode: Text.Wrap
                            color: Theme.highlightColor
                            text: qsTr("%n episodes (%1)", "", place.loc.usable || 0).arg(page.size(place.loc.usableBytes))
                        }
                        Label {
                            visible: text !== ""
                            x: Theme.horizontalPageMargin
                            width: parent.width - 2 * Theme.horizontalPageMargin
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryColor
                            // Only the lines that say something, one under the other
                            text: {
                                var l = []
                                if ((place.loc.alsoAbove || 0) > 0)
                                    l = l.concat([qsTr("%n of them also in a place above", "", place.loc.alsoAbove)])
                                if ((place.loc.sizeDiffers || 0) > 0)
                                    l = l.concat([qsTr("%n files differ in size from gPodder's record – imported anyway", "", place.loc.sizeDiffers)])
                                if ((place.loc.keepCount || 0) > 0)
                                    l = l.concat([qsTr("%n kept in gPodder – kept in Sailcast too", "", place.loc.keepCount)])
                                if ((place.loc.skipped || 0) > 0)
                                    l = l.concat([qsTr("%n left out (the same file twice, or already used in Sailcast)", "", place.loc.skipped)])
                                return l.join("\n")
                            }
                        }
                        Label {
                            visible: text !== ""
                            x: Theme.horizontalPageMargin
                            width: parent.width - 2 * Theme.horizontalPageMargin
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.errorColor
                            text: {
                                var l = []
                                if ((place.loc.cardUnavailable || 0) > 0)
                                    l = l.concat([qsTr("%n belong on the memory card, which is not ready", "", place.loc.cardUnavailable)])
                                if ((place.loc.tooBig || 0) > 0)
                                    l = l.concat([qsTr("%n files of 4 GB or more do not fit on the memory card (FAT32)", "", place.loc.tooBig)])
                                if ((place.loc.notFit || 0) > 0)
                                    l = l.concat([qsTr("Only %1 of %2 fit – the newest unheard ones first. Free some space and search again for the rest.")
                                                  .arg(place.planned).arg(place.loc.usable || 0)])
                                return l.join("\n")
                            }
                        }
                        // (424) Said before the buttons: what the clean-up does with the played ones
                        Label {
                            visible: (place.loc.playedCount || 0) > 0 && !page.keepPlayed && page.cleanupDays >= 0
                            x: Theme.horizontalPageMargin
                            width: parent.width - 2 * Theme.horizontalPageMargin
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryColor
                            text: qsTr("%1 of them are already played. Without “Keep played ones”, Sailcast deletes them after %n days (setting “Delete played downloads”, or the podcast’s own).", "", page.cleanupDays)
                                  .arg(place.loc.playedCount || 0)
                        }
                        Flow {
                            visible: place.planned > 0
                            x: Theme.horizontalPageMargin
                            width: parent.width - 2 * Theme.horizontalPageMargin
                            spacing: Theme.paddingMedium
                            ActionPill {
                                kind: "primary"
                                enabled: page.canStart
                                text: qsTr("Copy %n files", "", place.planned)
                                onClicked: core.gpodderFilesStart(page.dbPath, place.loc.base, "copy")
                            }
                            ActionPill {
                                visible: place.loc.canMove === true
                                enabled: page.canStart
                                text: qsTr("Move instead")
                                // The place of this block and the file of now,
                                // not what is chosen during the countdown
                                onClicked: {
                                    var db = page.dbPath
                                    var base = place.loc.base
                                    remorse.execute(qsTr("Moving the files of gPodder"), function() {
                                        core.gpodderFilesStart(db, base, "move")
                                    })
                                }
                            }
                        }
                        Label {
                            visible: place.planned > 0
                            x: Theme.horizontalPageMargin
                            width: parent.width - 2 * Theme.horizontalPageMargin
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryColor
                            text: place.loc.canMove === true
                                  ? qsTr("Copy: needs %1 more space, the files stay here too. Move: hardly any extra space (one file at a time), but they are then no longer in gPodder.")
                                    .arg(page.size(place.loc.copyBytes))
                                  : qsTr("Copy: needs %1 more space, the files stay here too (delete them here to free it).")
                                    .arg(page.size(place.loc.copyBytes))
                        }
                    }
                }

                // Found nowhere Sailcast may look
                SectionHeader {
                    visible: page.notFound > 0
                    text: qsTr("Not found")
                }
                Label {
                    visible: page.notFound > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("%n episodes are not in Downloads, Music, Videos or on the memory card – most likely still in gPodder's own folder, which Sailcast may not read. See below how to bring them here, then search again (pull down).", "", page.notFound)
                }
                Label {
                    visible: page.otherRunning
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.errorColor
                    text: qsTr("Another move is running")
                }
            }

            // --- While it runs ----------------------------------------
            SectionHeader {
                visible: page.running
                text: qsTr("Taking over")
            }
            Label {
                visible: page.running
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("File %1 of %2 …").arg(Math.min((page.move.done || 0) + 1, page.move.total || 0))
                                             .arg(page.move.total || 0)
            }
            ProgressBar {
                visible: page.running
                width: parent.width
                minimumValue: 0
                maximumValue: Math.max(1, page.move.total || 0)
                value: (page.move.done || 0) + (page.move.percent || 0) / 100
                label: (page.move.title || "") + " · " + (page.move.percent || 0) + " %"
            }
            ActionPill {
                visible: page.running
                x: Theme.horizontalPageMargin
                text: qsTr("Stop")
                onClicked: core.stopMove()
            }
            Label {
                visible: page.running
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("It goes on when you leave this page. What is taken over stays; after a stop, the rest is offered again.")
            }

            // --- Help: where the files are ----------------------------
            Item { width: 1; height: Theme.paddingLarge }
            BackgroundItem {
                width: parent.width
                height: helpTitle.height + 2 * Theme.paddingMedium
                onClicked: page.showHelp = !page.showHelp
                Label {
                    id: helpTitle
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.Wrap
                    color: parent.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: qsTr("Files not found?")
                          + (page.showHelp ? "\u00a0▴" : "\u00a0▾")
                }
            }
            Column {
                visible: page.showHelp
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("Sailcast may only read Downloads, Music, Videos and the memory card. gPodder keeps its files in its own folder unless you chose another one in its settings (\"Downloads directory\"). Copy its podcast folders to Downloads first, for example in the terminal:")
                }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    font.family: "monospace"
                    color: Theme.highlightColor
                    text: "cd ~/.local/share/harbour-org.gpodder.sailfish\nmkdir -p ~/Downloads/gpodder\ncp -r */ ~/Downloads/gpodder/".replace(/\//g, "/\u200b")
                }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("To save space, \"mv */\" instead of \"cp -r */\" moves them (gPodder then no longer finds them). Then search again (pull down). Files on another device or a computer: copy them to the phone (USB) first.")
                }
                // Rarely needed: a folder deeper than the search goes
                ImportExportItem {
                    width: parent.width + 2 * Theme.horizontalPageMargin
                    x: -Theme.horizontalPageMargin
                    title: qsTr("Also search another folder")
                    enabled: !page.running && !remorse.visible
                    description: page.extraFolder !== "" ? page.shortPath(page.extraFolder)
                                                         : qsTr("For files deeper than three folders below Downloads, Music, Videos or the card")
                    onClicked: page.chooseFolder()
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
