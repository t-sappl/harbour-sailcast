// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0
import "../"

// (461) The favorites and bookmarks as a text file (Markdown) and back: Export (what, which
// folder, language, Save to Downloads, Share) and Import (choose a file made by Save to
// Downloads, a preview of what would change, Import). Nothing is deleted or overwritten by an
// import; the import runs in one step (all or nothing). The format: SAVED-FORMAT.md.
Page {
    id: page
    objectName: "savedExportPage"
    // No player bar here (choice/settings-like page, PlayerBar.isHiddenPage)
    readonly property bool hidesPlayerBar: true

    // "" = all folders, "none" = no folder, "p:<id>" / "f:<id>" (the folder the page was opened from)
    property string folderKey: ""
    readonly property string include: ["both", "favorites", "bookmarks"][includeBox.currentIndex]
    property int _tick: 0
    readonly property var counts: { page._tick; return core.exportSavedCounts(page.include, page.folderKey) }
    readonly property var folderChoices: { page._tick; return core.savedFolders(true, 2) }
    property string resultPath: ""
    // (474) The paragraphs of the transcripts at the bookmarks (remembered); a worker reads every
    // transcript with a bookmark first
    readonly property bool quotesPossible: include !== "favorites" && core.transcriptCount() > 0
    property bool quotes: core.setting("saved.quotes", "1") === "1"
    onQuotesChanged: resultPath = ""
    property var waiting: null      // what runs when they are read
    function run(work) {
        if (!(quotesPossible && quotes)) {
            work()
            return
        }
        waiting = work
        core.readSavedQuotes()
    }
    Connections {
        target: core
        onSavedQuotesRead: {
            var work = page.waiting
            page.waiting = null
            if (work) {
                work()
            }
        }
    }
    // The file shown after saving belongs to the choice it was made with: another choice hides it
    onIncludeChanged: resultPath = ""
    onFolderKeyChanged: resultPath = ""

    // Import
    property string importPath: ""
    property string pendingPath: ""
    property var preview: null
    property var imported: null
    property bool importing: false
    property bool details: false

    readonly property string formatUrl: "https://github.com/t-sappl/harbour-sailcast/blob/main/SAVED-FORMAT.md"

    function fileName(path) {
        return path.substring(path.lastIndexOf("/") + 1)
    }

    function folderIndex() {
        if (page.folderKey === "") {
            return 0
        }
        var want = page.folderKey === "none" ? "" : page.folderKey
        for (var i = 0; i < page.folderChoices.length; i++) {
            if (page.folderChoices[i].key === want) {
                return i + 1
            }
        }
        return 0
    }

    function countsText() {
        var c = page.counts
        var parts = [qsTr("%n episodes", "", c.episodes)]
        if (page.include !== "bookmarks") {
            parts.push(qsTr("%n favorites", "", c.favorites))
        }
        if (page.include !== "favorites") {
            parts.push(qsTr("%n bookmarks", "", c.bookmarks))
        }
        return parts.join(" · ")
    }

    // Save, then the page shows the file with "Share …" (ExportResult). Today's file already
    // there: replace it or a new one ("-2" …)
    function save() {
        var info = core.exportSavedFileInfo(page.folderKey)
        var go = function(replace) {
            page.run(function() {
                var path = core.exportSavedToFile(page.include, page.folderKey, langBox.lang, replace,
                                                  page.quotesPossible && page.quotes)
                if (path.length > 0) {
                    page.resultPath = path
                }
            })
        }
        if (!info.exists) {
            go(false)
            return
        }
        var dialog = pageStack.push(Qt.resolvedUrl("ExportFileDialog.qml"), { info: info })
        dialog.accepted.connect(function() { go(dialog.replace) })
    }

    function shareAsText() {
        page.run(page.shareNow)
    }
    function shareNow() {
        var share = core.exportSavedText(page.include, page.folderKey, langBox.lang, page.quotesPossible && page.quotes)
        if (share.tooLarge) {
            appWindow.showMessage(qsTr("Too long to share as text. Use Save to Downloads folder."))
            return
        }
        appWindow.shareText({ "text": share.text }, qsTr("Share saved items"))
    }

    function choose(path) {
        page.importPath = path
        page.imported = null
        page.details = false
        page.preview = core.importSavedPreview(path)
    }

    function startImport() {
        page.importing = true
        // The busy indicator is drawn first, then the import runs (100 ms, as elsewhere in the app)
        importTimer.start()
    }

    Timer {
        id: importTimer
        interval: 100
        onTriggered: {
            var r = core.importSavedFile(page.importPath)
            page.imported = r
            page.preview = null
            page.importing = false
        }
    }

    // A folder that is gone (nothing saved in it any more) or a new one: the box and the choice follow
    onFolderChoicesChanged: {
        if (page.folderKey !== "" && page.folderIndex() === 0) {
            page.folderKey = ""
        }
        folderBox.currentIndex = page.folderIndex()
    }

    Connections {
        target: core
        onFavoritesChanged: page._tick++
        onBookmarksChanged: page._tick++
        onSavedFoldersChanged: page._tick++
    }

    onStatusChanged: {
        if (status === PageStatus.Active && pendingPath.length > 0) {
            var path = pendingPath
            pendingPath = ""
            choose(path)
        }
    }

    Component {
        id: filePicker
        FilePickerPage {
            // (462) The player bar covered the end of the list; only .md (the .txt of Notes cannot be read in)
            readonly property bool hidesPlayerBar: true
            // (462b) The sub-folder pages of the picker are the system's own: the flag covers them too
            Component.onCompleted: appWindow.cardPickerOpen = true
            Component.onDestruction: appWindow.cardPickerOpen = false
            nameFilters: ["*.md"]
            onSelectedContentPropertiesChanged: page.pendingPath = selectedContentProperties.filePath
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingSmall

            PageHeader { title: qsTr("Export and import") }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: qsTr("Your favorites and bookmarks as a text file you can read, keep or send, and read back in later.")
            }

            SectionHeader { text: qsTr("Export") }

            ComboBox {
                id: includeBox
                label: qsTr("Include")
                menu: ContextMenu {
                    MenuItem { text: qsTr("Favorites and bookmarks") }
                    MenuItem { text: qsTr("Favorites only") }
                    MenuItem { text: qsTr("Bookmarks only") }
                }
            }

            ComboBox {
                id: folderBox
                visible: page.folderChoices.length > 1 || page.folderKey !== ""
                label: qsTr("Folder")
                currentIndex: page.folderIndex()
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("All folders")
                        onClicked: page.folderKey = ""
                    }
                    Repeater {
                        model: page.folderChoices
                        MenuItem {
                            text: (modelData.key === "" ? qsTr("No folder") : modelData.name) + " (" + modelData.count + ")"
                            onClicked: page.folderKey = modelData.key === "" ? "none" : modelData.key
                        }
                    }
                }
            }

            ExportLanguageBox {
                id: langBox
                hint: qsTr("The texts of the file, not of the app")
                onLangChanged: page.resultPath = ""
            }

            TextSwitch {
                visible: page.quotesPossible
                text: qsTr("With quotes from transcripts")
                description: qsTr("What is said at each bookmark, where its episode has a transcript with times on this phone.")
                checked: page.quotes
                automaticCheck: false
                onClicked: {
                    page.quotes = !page.quotes
                    core.setSetting("saved.quotes", page.quotes ? "1" : "0")
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: page.counts.episodes > 0 ? Theme.highlightColor : Theme.secondaryColor
                text: page.counts.episodes > 0 ? page.countsText() : qsTr("Nothing saved in this selection")
            }

            Item { width: 1; height: Theme.paddingSmall }

            Flow {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingMedium
                ActionPill {
                    kind: "primary"
                    enabled: page.counts.episodes > 0 && page.waiting === null
                    text: qsTr("Save to Downloads folder")
                    onClicked: page.save()
                }
                ActionPill {
                    kind: "secondary"
                    enabled: page.counts.episodes > 0 && page.waiting === null
                    text: qsTr("Share …")
                    onClicked: page.shareAsText()
                }
            }

            BusyIndicator {
                visible: page.waiting !== null
                running: visible
                size: BusyIndicatorSize.Small
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Only the saved file can be read back in. It contains when you saved each item. Shared text is for reading only.")
            }

            BackgroundItem {
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: Qt.openUrlExternally(page.formatUrl)
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    truncationMode: TruncationMode.Fade
                    color: parent.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: qsTr("How the file is built") + " ›"
                }
            }

            ExportResult {
                visible: page.resultPath.length > 0
                path: page.resultPath
                mimeType: "text/plain"
                shareTitle: qsTr("Share saved items")
            }

            SectionHeader { text: qsTr("Import") }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: qsTr("Reads a file made with Save to Downloads folder, for example on a new phone. Nothing is deleted or overwritten: favorites and bookmarks are added, and a bookmark that has no name or note yet gets them.")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("The file is called sailcast-saved-<date>.md and is in Downloads, unless you moved it.")
            }

            ActionPill {
                x: Theme.horizontalPageMargin
                visible: !page.importing
                kind: "secondary"
                text: qsTr("Choose file …")
                onClicked: pageStack.push(filePicker)
            }

            Label {
                visible: page.importPath.length > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.WrapAnywhere
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: page.fileName(page.importPath)
            }

            // The file cannot be read
            Label {
                visible: page.preview !== null && !page.preview.ok
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.errorColor
                text: page.preview !== null && !page.preview.ok ? page.preview.error : ""
            }

            // The preview: one main line, the details folded
            Column {
                id: previewBlock
                visible: page.preview !== null && page.preview.ok
                width: parent.width
                spacing: Theme.paddingSmall

                function addedText() {
                    var p = page.preview
                    var parts = []
                    if (p.favoritesNew > 0) {
                        parts.push(qsTr("%n favorites", "", p.favoritesNew))
                    }
                    if (p.bookmarksNew > 0) {
                        parts.push(qsTr("%n bookmarks", "", p.bookmarksNew))
                    }
                    if (p.bookmarksCompleted > 0) {
                        parts.push(qsTr("%n bookmarks completed", "", p.bookmarksCompleted))
                    }
                    if (p.newFolders.length > 0) {
                        parts.push(qsTr("%n new folders", "", p.newFolders.length))
                    }
                    if (p.folderMoves > 0) {
                        parts.push(qsTr("%n episodes put in folders", "", p.folderMoves))
                    }
                    return parts.join(", ")
                }

                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.highlightColor
                    text: {
                        var p = page.preview
                        if (p === null || !p.ok) {
                            return ""
                        }
                        if (p.found === 0) {
                            return qsTr("There are no episodes in this file.")
                        }
                        if (!p.changes) {
                            return qsTr("Nothing to add: everything in the file is on this phone already.")
                        }
                        return qsTr("%n episodes in the file. Will be added: %1", "", p.found).arg(previewBlock.addedText())
                    }
                }

                BackgroundItem {
                    visible: page.preview !== null && page.preview.found > 0
                    width: parent.width
                    height: Theme.itemSizeExtraSmall
                    onClicked: page.details = !page.details
                    Label {
                        x: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        color: parent.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: page.details ? qsTr("Hide details") : qsTr("Details")
                    }
                }

                Column {
                    visible: page.details && page.preview !== null
                    width: parent.width
                    spacing: Theme.paddingSmall
                    Repeater {
                        model: {
                            var p = page.preview
                            if (p === null || !p.ok) {
                                return []
                            }
                            var rows = []
                            if (p.bookmarksExisting > 0) {
                                rows.push(qsTr("%n bookmarks are there already", "", p.bookmarksExisting))
                            }
                            if (p.bookmarksDuplicate > 0) {
                                rows.push(qsTr("%n bookmarks share a position with another one (counted once)", "", p.bookmarksDuplicate))
                            }
                            if (p.newFolders.length > 0) {
                                rows.push(qsTr("New folders: %1").arg(p.newFolders.join(", ")))
                            }
                            if (p.notOnPhone > 0) {
                                rows.push(qsTr("%n episodes are not on this phone (not in the feed any more, or the podcast is not subscribed)", "", p.notOnPhone))
                            }
                            if (p.missingTitles.length > 0) {
                                rows.push(p.missingTitles.slice(0, 10).join("\n") + (p.missingTitles.length > 10 ? "\n…" : ""))
                            }
                            if (p.notUpdatedPodcasts > 0) {
                                rows.push(qsTr("%n podcasts have no episodes yet: update them first", "", p.notUpdatedPodcasts))
                            }
                            if (p.keepFolder > 0) {
                                rows.push(qsTr("%n episodes keep their current folder", "", p.keepFolder))
                            }
                            if (p.foldersIgnored > 0) {
                                rows.push(qsTr("%n episodes stay where they are (no such folder, or it cannot be made)", "", p.foldersIgnored))
                            }
                            if (p.notRead > 0) {
                                rows.push(qsTr("%n lines of the file were not read", "", p.notRead))
                            }
                            if (p.skippedBlocks > 0) {
                                rows.push(qsTr("%n entries of the file were skipped", "", p.skippedBlocks))
                            }
                            return rows
                        }
                        Label {
                            x: Theme.horizontalPageMargin
                            width: parent.width - 2 * Theme.horizontalPageMargin
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryColor
                            text: modelData
                        }
                    }
                }

                ActionPill {
                    x: Theme.horizontalPageMargin
                    visible: page.preview !== null && page.preview.ok && page.preview.changes && !page.importing
                    kind: "primary"
                    text: qsTr("Import")
                    onClicked: page.startImport()
                }
            }

            BusyIndicator {
                anchors.horizontalCenter: parent.horizontalCenter
                size: BusyIndicatorSize.Medium
                running: page.importing
                visible: page.importing
            }

            // After the import: the real numbers
            Column {
                visible: page.imported !== null
                width: parent.width
                spacing: Theme.paddingSmall

                function doneText() {
                    var r = page.imported
                    var parts = []
                    if (r.favorites > 0) {
                        parts.push(qsTr("%n favorites", "", r.favorites))
                    }
                    if (r.bookmarks > 0) {
                        parts.push(qsTr("%n bookmarks", "", r.bookmarks))
                    }
                    if (r.completed > 0) {
                        parts.push(qsTr("%n bookmarks completed", "", r.completed))
                    }
                    if (r.foldersMade > 0) {
                        parts.push(qsTr("%n new folders", "", r.foldersMade))
                    }
                    if (r.moved > 0) {
                        parts.push(qsTr("%n episodes put in folders", "", r.moved))
                    }
                    return parts.join(", ")
                }

                Label {
                    visible: page.imported !== null && !page.imported.ok
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.errorColor
                    text: page.imported !== null && !page.imported.ok ? page.imported.error : ""
                }
                Label {
                    visible: page.imported !== null && page.imported.ok
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.highlightColor
                    text: {
                        var r = page.imported
                        if (r === null || !r.ok) {
                            return ""
                        }
                        var text = parent.doneText()
                        return text.length > 0 ? qsTr("Imported: %1").arg(text) : qsTr("Nothing to add: everything in the file is on this phone already.")
                    }
                }
                Label {
                    visible: page.imported !== null && page.imported.ok && page.imported.notOnPhone > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: page.imported !== null && page.imported.ok
                          ? qsTr("%n episodes of the file are not on this phone.", "", page.imported.notOnPhone) : ""
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
