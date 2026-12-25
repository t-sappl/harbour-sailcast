// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0
import Sailfish.Share 1.0
import "../"

// Import and export (replaces the test import of stage 4a):
//  - Import: OPML file, gpodder-sailfish (its own page, 422), Sailcast database
//    (replaces everything) - each through the Sailfish file picker
//  - Export: OPML file and a copy of the database into Downloads, or the
//    OPML file through the sharing menu
//  - Archive folders: podcast folders in the archive folder (episodes.json)
//    that can be taken over without network
// Writing goes to Downloads only (Sailjail permission "Downloads"), as
// Sailwave rejected a free folder picker for the same reason.
Page {
    id: page
    objectName: "importExportPage"

    property var archiveFolders: core.archiveFolders()
    // Folders (45): target of an OPML import (for podcasts the file puts in
    // no folder; 0 = "Other podcasts") and the folders of an OPML export
    // (empty = everything)
    property int importFolderId: 0
    property var exportFolders: []
    readonly property bool hasFolders: core.folders().length > 0
    readonly property bool noFolders: exportFolders.length === 1 && exportFolders[0] === -1

    function exportFoldersText() {
        if (exportFolders.length === 0) {
            return qsTr("Everything")
        }
        // (248) None chosen: no export
        if (page.noFolders) {
            return qsTr("None")
        }
        var names = []
        var list = core.folders()
        for (var i = 0; i < list.length; i++) {
            if (exportFolders.indexOf(list[i].folderId) >= 0) {
                names.push(list[i].name)
            }
        }
        if (exportFolders.indexOf(0) >= 0) {
            names.push(qsTr("Other podcasts"))
        }
        return names.join(", ")
    }

    // The picker closes itself after the choice; the action runs once this
    // page is active again (no push during an animation, as in Sailwave)
    property string pendingAction: ""
    property string pendingPath: ""

    onStatusChanged: {
        // (327) Back from the archive folders page: taken over ones changed
        if (status === PageStatus.Active) {
            archiveFolders = core.archiveFolders()
        }
        if (status === PageStatus.Active && pendingPath.length > 0) {
            var action = pendingAction
            var path = pendingPath
            pendingAction = ""
            pendingPath = ""
            run(action, path)
        }
    }

    function fileName(path) {
        return path.substring(path.lastIndexOf("/") + 1)
    }

    function pick(action, filters) {
        pendingAction = action
        pendingPath = ""
        pageStack.push(filePicker, { nameFilters: filters })
    }

    function run(action, path) {
        if (action === "opml") {
            core.importOpml(path, importFolderId, markOlderSwitch.checked)
        } else if (action === "database") {
            remorse.execute(qsTr("Replacing the database"), function() {
                core.restoreBackup(path)        // (472) onRestoreFinished follows
            })
        }
    }

    // (472) The copy and its check run in the background; the page stays until it is done
    backNavigation: !core.restoring
    Connections {
        target: core
        onRestoreFinished: {
            page.archiveFolders = core.archiveFolders()
            if (ok && page.status === PageStatus.Active && !pageStack.busy) {
                pageStack.push(Qt.resolvedUrl("RestoreResultPage.qml"))     // (464)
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
            onSelectedContentPropertiesChanged: page.pendingPath = selectedContentProperties.filePath
        }
    }

    ShareAction {
        id: shareAction
        title: qsTr("Share subscriptions")
        mimeType: "application/xml"
    }

    RemorsePopup {
        id: remorse
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Import, export and sharing")
            }

            // (331, Thomas: "zu unübersichtlich"; Gemini challenge) Three
            // sections Import / Export / Clean up and replace. The OPML
            // sentence moved into the "OPML file" row.
            // ---------------------------------------------------------
            SectionHeader { text: qsTr("Import") }

            // (331, Gemini) The two OPML options before the action: the import
            // starts right after the file choice. They apply to OPML only, so
            // their texts say so (gpodder-sailfish below ignores them)
            FolderComboBox {
                id: importFolderBox
                visible: page.hasFolders
                label: qsTr("Folder for imported podcasts")
                description: qsTr("For an OPML file that names no folder; folders named in it are kept.")
                folderId: page.importFolderId
                onFolderIdChanged: page.importFolderId = folderId
            }

            // (168) Otherwise every episode of every imported podcast is
            // unplayed - many hundreds after a move from another app. Off by
            // default (174, Thomas)
            TextSwitch {
                id: markOlderSwitch
                text: qsTr("Only the newest episode unplayed")
                description: qsTr("After an OPML import, all older episodes are marked as played.")
                checked: core.setting("ui.importMarkOlder", "0") === "1"
                onCheckedChanged: core.setSetting("ui.importMarkOlder", checked ? "1" : "0")
            }

            ImportExportItem {
                title: qsTr("OPML file")
                description: qsTr("Adds the podcasts of a subscription list (OPML) from another app.")
                onClicked: page.pick("opml", ["*.opml", "*.xml"])
            }

            // (422) The old app on a page of its own: database (subscriptions,
            // played episodes, positions) on top, the downloaded files below.
            // (434) gPodder, Podcatcher and PodQast behind one row
            ImportExportItem {
                title: qsTr("Import from another app")
                description: qsTr("Subscriptions, listening state and downloaded episodes from gPodder, Podcatcher or PodQast.")
                onClicked: pageStack.push(Qt.resolvedUrl("OtherAppsPage.qml"))
            }

            // (327, Gemini) The archive folders on a page of their own: the list
            // (one row per podcast) pushed Export far down
            ImportExportItem {
                title: qsTr("Import from the archive folder")
                // (328, Gemini) The count as a value next to the title, like
                // "Never delete for 0 of 83"
                value: page.archiveFolders.length > 0 ? qsTr("%n podcasts", "", page.archiveFolders.length) : ""
                description: page.archiveFolders.length > 0
                             ? qsTr("Podcasts copied to the archive folder: episodes, files and listening state – without a network.")
                             : qsTr("No archived podcasts in %1").arg(core.archiveDirectory())
                enabled: page.archiveFolders.length > 0
                onClicked: pageStack.push(Qt.resolvedUrl("ArchiveFoldersPage.qml"))
            }

            // ---------------------------------------------------------
            SectionHeader { text: qsTr("Export") }

            // (326, settings restructured) Actions as pills, not rows that look
            // like settings; "Back up database" is gone (Backup and restore:
            // "Back up now")
            ValueButton {
                rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2    // (482) room for the arrow
                visible: page.hasFolders
                // (328, Gemini) "OPML folders": only for the OPML file;
                // "Share my podcasts" has its own folder choice on its page (330)
                label: qsTr("OPML folders")
                value: page.exportFoldersText()
                onClicked: {
                    var selectPage = pageStack.push(Qt.resolvedUrl("FolderSelectPage.qml"), { selected: page.exportFolders })
                    selectPage.selectedChanged.connect(function() { page.exportFolders = selectPage.selected })
                }
                PageArrow {}
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                // (331) Without folders there is no choice above
                text: page.hasFolders
                      ? qsTr("The chosen folders as an OPML file in Downloads. Private feed addresses with a key are included.")
                      : qsTr("Your subscriptions as an OPML file in Downloads. Private feed addresses with a key are included.")
            }

            Item { width: 1; height: Theme.paddingSmall }

            Flow {
                property bool flow: true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingMedium
                ActionPill {
                    text: qsTr("Save OPML file")
                    enabled: core.podcastCount > 0 && !page.noFolders
                    onClicked: {
                        var path = core.exportOpml(page.exportFolders)
                        if (path.length > 0) {
                            appWindow.showMessage(qsTr("Saved as %1").arg(page.fileName(path)))
                        }
                    }
                }
                ActionPill {
                    text: qsTr("Share OPML file")
                    enabled: core.podcastCount > 0 && !page.noFolders
                    onClicked: {
                        var path = core.exportOpml(page.exportFolders)
                        if (path.length > 0) {
                            shareAction.resources = [path]
                            shareAction.trigger()
                        }
                    }
                }
            }

            // ---------------------------------------------------------
            // (461) Favorites and bookmarks as a text file, and back
            ImportExportItem {
                title: qsTr("Favorites and bookmarks")
                description: qsTr("Save them as a text file, or read such a file back in – for example on a new phone.")
                onClicked: pageStack.push(Qt.resolvedUrl("SavedExportPage.qml"))
            }

            // (438, Thomas 16 Dec) The page is called "Import, export and
            // sharing": its own section, with the way to the share menus
            SectionHeader { text: qsTr("Share") }

            // (294) Web page: own page (switches, chapter loading, progress);
            // (330) with its own folder choice there ("OPML folders" above is
            // for the OPML file only; 326-329 the page always got everything). (327, Gemini) A row with ›, as it opens a page
            ImportExportItem {
                title: qsTr("Share my podcasts")
                description: qsTr("A web page with your podcasts, or what you listened to as a picture or web page – to send on or keep. Podcasts with a login are left out.")
                enabled: core.podcastCount > 0
                onClicked: pageStack.push(Qt.resolvedUrl("HtmlExportPage.qml"), { folders: [] })
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("A single podcast or a folder: Share … in its menu (podcast page, or press and hold the folder header).")
            }

            Item { width: 1; height: Theme.paddingLarge }

            // ---------------------------------------------------------
            // (331, Gemini) Rare and far-reaching: at the end of the page.
            // "Sailcast database" replaces everything (with a countdown and
            // before-restore.db)
            SectionHeader { text: qsTr("More tools") }

            // (326, settings restructured) From General: needed mostly after a
            // move from another app
            SettingsEntry {
                visible: core.podcastCount > 0
                title: qsTr("Mark podcasts as played")
                summary: qsTr("Of all or chosen podcasts – all episodes, or all but the newest of each")
                target: Qt.resolvedUrl("MarkAllPlayedDialog.qml")
            }

            ImportExportItem {
                title: qsTr("Sailcast database")
                description: qsTr("Replaces your entire Sailcast database (podcasts, listening state, playlist, sync account) with another file. For your own backups: Backup and restore.")
                onClicked: page.pick("database", ["*.db", "*.db.gz"])
            }
        }

        VerticalScrollDecorator {}
    }

    RestoreRunning {}       // (472)
}
