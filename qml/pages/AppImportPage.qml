// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (434) Import from Podcatcher or PodQast (Settings → Import and export → Import from another
// app). As the gPodder page: on top the database of the other app (subscriptions, listening
// state), below its downloaded files - matched through the imported database, so the second
// part waits for the first. The files are where the database says (Podcatcher: ~/Music,
// readable) or, for a folder Sailcast may not read (PodQast's own folder, Sailjail), copied
// to Downloads/<app> first; the help says how. The import can be repeated: nothing doubles.
Page {
    id: page
    objectName: "appImportPage"
    readonly property bool hidesPlayerBar: true

    property string app: "podcatcher"       // or "podqast"
    readonly property bool podqast: app === "podqast"
    readonly property string appName: podqast ? "PodQast" : "Podcatcher"
    readonly property string dbCommand: podqast
        ? "cp ~/.local/share/harbour-podqast/podqast.sqlite* ~/Downloads/"
        : "cp ~/.config/de.carmesinus/Podcatcher/podcatcher.sql ~/Downloads/"
    readonly property string filesCommand: podqast
        ? "mkdir -p ~/Downloads/podqast\ncp ~/.local/share/harbour-podqast/audio/* ~/Downloads/podqast/"
        : "mkdir -p ~/Downloads/podcatcher\ncp <folder of Podcatcher's downloads>/* ~/Downloads/podcatcher/"

    property int revision: 0
    readonly property var info: revision >= 0 ? core.appImportInfo(app) : ({})
    readonly property bool imported: info.imported === true && (info.dbPath || "") !== ""
    // (435, device test) The copy in Downloads was removed after the import: no search, a hint
    readonly property bool dbMissing: imported && !core.importDbPresent(info.dbPath || "")
    property string chosenDb: ""
    // (440) The chosen file is looked at when the page opens and after a choice
    property bool chosenMissing: false
    function checkChosen() {
        chosenMissing = chosenDb !== "" && !core.importDbPresent(chosenDb)
    }
    onChosenDbChanged: checkChosen()
    property string pendingDb: ""
    // "" = Downloads/<app> (core.appFilesReport says which: files.place)
    property string filesFolder: core.setting(app + ".filesBase", "")
    property var files: ({})
    property bool showDbHelp: false
    property bool showFilesHelp: false
    property var move: core.moveStatus
    readonly property bool running: move.running === true && move.gpodder === true
    readonly property bool canStart: imported && !move.running && !remorse.visible
    property bool wasRunning: false

    function size(b) {
        return TimeFormat.size(b || 0, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    function fileName(path) {
        return path.substring(path.lastIndexOf("/") + 1)
    }
    function shortPath(path) {
        return path.replace(/^\/home\/[^\/]+/, "~")
    }
    function scan() {
        page.revision++     // (435) the copy may be back (or gone)
        page.files = page.imported && !page.dbMissing ? core.appFilesReport(page.app, page.filesFolder) : ({})
    }
    function importDb() {
        var result = core.importApp(page.app, page.chosenDb)
        page.revision++
        if (result.ok === true) {
            page.scan()
        }
    }
    function chooseFolder() {
        var component = Qt.createComponent(Qt.resolvedUrl("GpodderFolderPicker.qml"))
        if (component.status !== Component.Ready) {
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
            page.filesFolder = path
            core.setSetting(page.app + ".filesBase", path)
            page.scan()
        })
    }

    Component.onCompleted: {
        chosenDb = info.dbPath || ""
        if (running) {
            wasRunning = true
        } else {
            scan()
        }
    }
    onStatusChanged: {
        if (status === PageStatus.Active) {
            appWindow.cardPickerOpen = false
            checkChosen()
            if (pendingDb.length > 0) {
                chosenDb = pendingDb
                pendingDb = ""
            }
        }
    }
    Component.onDestruction: appWindow.cardPickerOpen = false

    Connections {
        target: core
        onSettingsChanged: page.revision++
        onMoveStatusChanged: {
            var m = core.moveStatus
            if (page.wasRunning && m.running !== true) {
                page.wasRunning = false
                page.scan()         // what is left, or "all here"
            } else if (m.running === true && m.gpodder === true) {
                page.wasRunning = true
            }
        }
    }

    Component {
        id: filePicker
        FilePickerPage {
            // (462) The player bar covered the end of the list
            readonly property bool hidesPlayerBar: true
            // (462b) The sub-folder pages of the picker are the system's own: the flag covers them too
            Component.onCompleted: appWindow.cardPickerOpen = true
            Component.onDestruction: appWindow.cardPickerOpen = false
            onSelectedContentPropertiesChanged: page.pendingDb = selectedContentProperties.filePath
        }
    }

    CountdownPopup {
        id: remorse
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        PullDownMenu {
            enabled: page.imported && !page.running
            visible: enabled
            MenuItem {
                text: qsTr("Look for the files again")
                onClicked: page.scan()
            }
        }

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingSmall

            PageHeader {
                title: qsTr("%1 import").arg(page.appName)
            }

            // --- 1. The database ------------------------------------
            SectionHeader { text: qsTr("Subscriptions and history") }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: page.podqast
                      ? qsTr("Takes over podcasts, listened episodes, positions, chapters, the queue (into the playlist) and favorites. Favorites become hearts (page \"Saved\"); the ones with a file are also kept as downloads. External audio files are not taken over.")
                      : qsTr("Takes over podcasts and finished episodes. Podcatcher does not store where you stopped in an episode, so positions cannot be taken over.")
            }
            ImportExportItem {
                title: qsTr("Database file")
                enabled: !page.running && !remorse.visible
                description: page.chosenDb !== "" ? page.fileName(page.chosenDb) : qsTr("None chosen")
                onClicked: {
                    page.pendingDb = ""
                    pageStack.push(filePicker, { nameFilters: page.podqast ? ["*.sqlite", "*.db"] : ["*.sql", "*.db", "*.sqlite"] })
                }
            }
            ActionPill {
                x: Theme.horizontalPageMargin
                kind: "primary"
                enabled: page.chosenDb !== "" && !page.chosenMissing && !page.running && !remorse.visible
                         && !core.updating && !core.syncing
                text: page.imported ? qsTr("Import again") : qsTr("Import")
                onClicked: page.importDb()
            }
            Label {
                visible: page.chosenMissing
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.errorColor
                text: qsTr("File not found: %1").arg(page.chosenDb)
            }
            // (436, AL28) While feeds update or sync, the import waits (it
            // would be refused); the button comes back by itself
            Label {
                visible: page.chosenDb !== "" && (core.updating || core.syncing)
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Waiting until the update and the sync are finished …")
            }
            Label {
                visible: (page.info.error || "") !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.errorColor
                text: page.info.error || ""
            }
            Label {
                visible: page.imported && (page.info.error || "") === ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.primaryColor
                text: {
                    var l = [qsTr("%n podcasts", "", page.info.podcasts || 0),
                             qsTr("%n episodes", "", page.info.episodes || 0),
                             qsTr("%1 played").arg(page.info.played || 0)]
                    if ((page.info.inProgress || 0) > 0)
                        l = l.concat([page.podqast ? qsTr("%1 in progress").arg(page.info.inProgress)
                                                   : qsTr("%1 started (without position)").arg(page.info.inProgress)])
                    if ((page.info.queued || 0) > 0)
                        l = l.concat([qsTr("%1 in the playlist").arg(page.info.queued)])
                    if ((page.info.favorites || 0) > 0)
                        l = l.concat([qsTr("%1 favorites").arg(page.info.favorites)])
                    return l.join(" · ")
                }
            }
            Label {
                visible: page.imported && (page.info.notImported || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("%n podcasts were not subscribed in %1 and are left out.", "", page.info.notImported || 0).arg(page.appName)
            }
            Label {
                visible: page.imported && (page.info.error || "") === ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: page.info.today === true ? qsTr("Imported today, %1").arg(page.info.time || "")
                                               : qsTr("Imported %1").arg((page.info.date || "") + ", " + (page.info.time || ""))
            }
            BackgroundItem {
                id: dbHelpRow
                width: parent.width
                height: dbHelpTitle.height + 2 * Theme.paddingMedium
                onClicked: page.showDbHelp = !page.showDbHelp
                Label {
                    id: dbHelpTitle
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.Wrap
                    color: dbHelpRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: qsTr("Where do I find the database?") + (page.showDbHelp ? " ▴" : " ▾")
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
                    text: qsTr("Because of the app protection (Sailjail), Sailcast cannot look into %1's folder. Close %1, then copy its database to Downloads once, in the terminal or with a file manager:").arg(page.appName)
                }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    font.family: "monospace"
                    color: Theme.primaryColor
                    text: page.dbCommand.replace(/\//g, "/​")
                }
                ActionPill {
                    text: qsTr("Copy command")
                    onClicked: {
                        Clipboard.text = page.dbCommand
                        appWindow.showMessage(qsTr("Command copied"))
                    }
                }
            }

            // --- 2. The downloads ------------------------------------
            SectionHeader { text: qsTr("Downloads") }

            Label {
                visible: !page.imported
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: qsTr("Available after the import.")
            }
            Label {
                visible: page.imported && !page.running && page.files.ok === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.primaryColor
                text: {
                    var inApp = qsTr("%n downloads in %1", "", page.files.total || 0).arg(page.appName)
                    if ((page.files.leave || 0) === 0 && (page.files.missing || 0) === 0 && (page.files.alreadyHere || 0) > 0)
                        return "✓ " + qsTr("All taken over") + " (" + inApp + ")"
                    if ((page.files.alreadyHere || 0) > 0)
                        return inApp + " · " + qsTr("%1 already in Sailcast").arg(page.files.alreadyHere)
                    return inApp
                }
            }
            Label {
                visible: page.dbMissing && !page.running
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryColor
                text: qsTr("To take over the downloads of %1, Sailcast needs the copy of its database in Downloads again (see \"Where do I find the database?\" above).").arg(page.appName)
            }
            Label {
                visible: page.imported && !page.running && page.files.ok === false && (page.files.error || "") !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.errorColor
                text: qsTr("Cannot read it: %1").arg(page.files.error || "")
            }
            ImportFilesSection {
                visible: page.imported && !page.running && (page.files.leave || 0) + (page.files.twice || 0) > 0
                app: page.app
                appName: page.appName
                folder: page.filesFolder
                offerKeepPlayed: true      // (444)
                report: page.files
                canStart: page.canStart
                remorse: remorse
                onStarted: {
                    if (core.moveStatus.running === true) {
                        page.wasRunning = true
                    } else {
                        page.scan()
                    }
                }
            }
            Label {
                visible: page.imported && !page.running && (page.files.missing || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: qsTr("%n files were not found – most likely still in %1's own folder, which Sailcast may not read. See below how to bring them here.", "", page.files.missing || 0).arg(page.appName)
            }
            Label {
                visible: page.imported && !page.running && (page.files.unknown || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("%n from podcasts that are not in Sailcast", "", page.files.unknown || 0)
            }

            // --- While it runs ----------------------------------------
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
                id: filesHelpRow
                visible: page.imported
                width: parent.width
                height: filesHelpTitle.height + 2 * Theme.paddingMedium
                onClicked: page.showFilesHelp = !page.showFilesHelp
                Label {
                    id: filesHelpTitle
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.Wrap
                    color: filesHelpRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: qsTr("Files not found?") + (page.showFilesHelp ? " ▴" : " ▾")
                }
            }
            Column {
                visible: page.imported && page.showFilesHelp
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: page.podqast
                          ? qsTr("PodQast keeps its files in its own folder, which Sailcast may not read. Copy them to Downloads first, for example in the terminal:")
                          : qsTr("Sailcast looks where Podcatcher saved each file, and in the folder below. If Podcatcher saved them in a folder Sailcast may not read, copy them there first, for example in the terminal:")
                }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    font.family: "monospace"
                    color: Theme.primaryColor
                    text: page.filesCommand.replace(/\//g, "/​")
                }
                ActionPill {
                    visible: page.podqast
                    text: qsTr("Copy command")
                    onClicked: {
                        Clipboard.text = page.filesCommand
                        appWindow.showMessage(qsTr("Command copied"))
                    }
                }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("“mv” instead of “cp” moves them and saves space (%1 then no longer finds them). Then look for the files again (pull down).").arg(page.appName)
                }
                ImportExportItem {
                    width: parent.width + 2 * Theme.horizontalPageMargin
                    x: -Theme.horizontalPageMargin
                    title: qsTr("Folder with the copied files")
                    enabled: !page.running && !remorse.visible
                    description: page.files.place || page.shortPath(page.filesFolder)
                    onClicked: page.chooseFolder()
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
