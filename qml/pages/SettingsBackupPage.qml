// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// Settings → Backup (83, own page since 88): automatic database backup into
// Downloads and the Nextcloud of the sync account, "Back up now",
// "Restore …" (93).
Page {
    id: page
    objectName: "settingsBackupPage"

    // Automatic database backup (83): 0 = off, 1 = daily, 7 = weekly
    readonly property var backupOptions: [0, 1, 7]
    // Re-reads the times of the last backups
    property int settingsVersion: 0
    // (467) "running"/"open": the last restore is not complete yet
    property string restoreState: core.restoreState()
    onStatusChanged: {
        if (status === PageStatus.Activating) {
            page.restoreState = core.restoreState()
            autoBox.show()
            core.listCardBackups()
            core.lookForNextcloudOld()      // (473) only when the password is known already
        }
    }
    property bool cardBackups: false        // (471) a backup on an inserted memory card
    readonly property bool nextcloud: core.setting("sync.backend", "nextcloud") === "nextcloud"
    // The sync password for the Nextcloud copy and the restore page (97:
    // loaded when needed, not when the page opens - Sailfish Secrets may ask
    // for the security code, and a backup started before that answer went
    // to the phone only)
    property string syncPassword: ""
    property bool passwordAsked: false
    // What to do once the password is there: "backup", "restore" or "clean" (473)
    property string pendingAction: ""

    readonly property bool needsPassword: settingsVersion >= 0 && core.syncConfigured && nextcloud
                                          && core.setting("backup.nextcloud", "1") === "1"

    Connections {
        target: core
        onSettingsChanged: {
            page.settingsVersion++
            autoBox.show()
        }
        onCardBackupsListed: page.cardBackups = backups.length > 0
        onRemovableCardsChanged: core.listCardBackups()
        onRestoreResultChanged: page.restoreState = core.restoreState()
    }

    Connections {
        target: secretStore
        onLoaded: {
            if (name !== "sync-password" || page.pendingAction.length === 0) {
                return
            }
            if (ok) {
                page.syncPassword = value
            }
            var action = page.pendingAction
            page.pendingAction = ""
            page.run(action)
        }
    }

    // Gets the password first when the Nextcloud is involved
    function start(action) {
        if (needsPassword && syncPassword.length === 0 && !passwordAsked && !core.syncPasswordStale()) {
            passwordAsked = true
            pendingAction = action
            secretStore.load("sync-password")
            return
        }
        run(action)
    }

    function run(action) {
        if (action === "backup") {
            core.backupNow(syncPassword)
        } else if (action === "restore") {
            pageStack.push(Qt.resolvedUrl("RestoreBackupPage.qml"), { password: syncPassword })
        } else if (action === "clean") {
            pageStack.push(Qt.resolvedUrl("NextcloudCleanPage.qml"), { password: syncPassword })
        }
    }

    function indexOf(list, value, fallback) {
        var i = list.indexOf(value)
        return i >= 0 ? i : fallback
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                // (326, settings restructured) "Back up database" of Import and
                // export is gone - "Back up now" here does the same
                title: qsTr("Backup and restore")
            }


            // (450) "What would you like to do?": shown when there is something to
            // restore (a copy on this phone or on the Nextcloud)
            TasksBlock {
                pageKey: "backup"
                // (466) The core refuses a restore during a move
                lockedText: core.moveStatus.running === true || appWindow.moveStarting
                            ? qsTr("Downloads are being moved – available again when this has finished.") : ""
                tasks: [
                    { key: "result",
                      shown: page.restoreState !== "",
                      title: qsTr("Last restore"),
                      text: page.restoreState === "running" ? qsTr("Looking for the downloaded files")
                                                            : qsTr("Downloads or passwords are still missing") },
                    { key: "restore",
                      shown: page.settingsVersion >= 0 && (page.cardBackups || core.localBackups().length > 0 || core.nextcloudBackupPossible()),
                      title: qsTr("Restore from a backup"),
                      text: qsTr("Get your data back from a backup on this phone or the Nextcloud") },
                    // (471)
                    { key: "move",
                      shown: core.podcastCount > 0,
                      title: qsTr("Move to a new phone"),
                      text: qsTr("Take podcasts, settings and files along, step by step") }
                ]
                onTaskClicked: {
                    if (key === "restore") {
                        page.start("restore")
                    } else if (key === "move") {
                        pageStack.push(Qt.resolvedUrl("MovePhonePage.qml"))
                    } else if (key === "result") {
                        pageStack.push(Qt.resolvedUrl("RestoreResultPage.qml"))
                    }
                }
            }

            SectionHeader { text: qsTr("Automatic") }

            ComboBox {
                id: autoBox
                // (471) Also changed on "Move to a new phone"
                function show() {
                    currentIndex = page.indexOf(page.backupOptions, parseInt(core.setting("backup.days", "7")), 2)
                }
                label: qsTr("Back up automatically")
                description: qsTr("Playlist, folders, bookmarks and settings are not on the sync server – a backup keeps them.")
                currentIndex: page.indexOf(page.backupOptions, parseInt(core.setting("backup.days", "7")), 2)
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Off")
                        onClicked: core.setSetting("backup.days", "0")
                    }
                    MenuItem {
                        text: qsTr("Daily")
                        onClicked: core.setSetting("backup.days", "1")
                    }
                    MenuItem {
                        text: qsTr("Weekly")
                        onClicked: core.setSetting("backup.days", "7")
                    }
                }
            }

            // Where the copies go (93: sections instead of "Also to the Nextcloud")
            SectionHeader { text: qsTr("On this phone") }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                // settingsVersion: re-read after "Back up now"
                text: {
                    var dummy = page.settingsVersion
                    var last = core.lastBackup()
                    return qsTr("Into the folder %1, the newest 5 are kept. Always made, also without Nextcloud.").arg(core.backupDirectory())
                            + "\n" + qsTr("Last backup: %1").arg(TimeFormat.dateTime(last, qsTr("today"), qsTr("yesterday"), qsTr("never")))
                }
            }

            // (470) They cannot be loaded again
            Label {
                readonly property int own: page.settingsVersion >= 0 ? core.loadedTranscripts().own : 0
                visible: own > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("With %n transcripts from your own files, they are always included.", "", own)
            }

            // (469) Off: they can be loaded again. Kept visible while on, also without any
            TextSwitch {
                id: transcriptSwitch
                readonly property var loaded: page.settingsVersion >= 0 ? core.loadedTranscripts() : ({})
                readonly property bool wanted: page.settingsVersion >= 0 && core.setting("backup.transcripts", "0") === "1"
                visible: loaded.count > 0 || wanted
                text: qsTr("Include loaded transcripts")
                description: qsTr("%n transcripts", "", loaded.count) + " · "
                             + TimeFormat.size(loaded.bytes, qsTr("%1 MB"), qsTr("%1 GB")) + "\n"
                             + qsTr("Makes each backup larger. Without this they can be loaded again from the podcast.")
                checked: wanted
                automaticCheck: false
                onClicked: {
                    core.setSetting("backup.transcripts", wanted ? "0" : "1")
                    page.settingsVersion++
                }
            }

            SectionHeader {
                visible: core.syncConfigured && page.nextcloud
                text: qsTr("Nextcloud")
            }

            // Copy into the Nextcloud of the sync account (83)
            TextSwitch {
                visible: core.syncConfigured && page.nextcloud
                text: qsTr("Back up to Nextcloud")
                description: {
                    var dummy = page.settingsVersion
                    var last = core.lastNextcloudBackup()
                    return qsTr("Into the folder \"Sailcast-Backups\" of the sync account, the newest 5 are kept.")
                            + "\n" + qsTr("Last backup: %1").arg(TimeFormat.dateTime(last, qsTr("today"), qsTr("yesterday"), qsTr("never")))
                }
                checked: core.setting("backup.nextcloud", "1") === "1"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setSetting("backup.nextcloud", checked ? "1" : "0")
                }
            }

            // (471) A large backup takes minutes; (472) how far it is, and "Stop"
            NextcloudTransfer {}

            // (473) Copies from before the backups were packed
            Column {
                id: oldCopies
                readonly property bool working: core.cloudClean.running === true
                visible: core.syncConfigured && page.nextcloud && (working || core.nextcloudOld.count > 0)
                width: parent.width
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: oldCopies.working
                          ? qsTr("Cleaning up: %1 of %2").arg(core.cloudClean.number || 0).arg(core.cloudClean.count || 0)
                          : qsTr("%n older copies in the Nextcloud use %1. Packed ones need about a quarter.", "", core.nextcloudOld.count)
                            .arg(TimeFormat.size(core.nextcloudOld.bytes, qsTr("%1 MB"), qsTr("%1 GB")))
                }
                Item { width: 1; height: Theme.paddingSmall }
                ActionPill {
                    x: Theme.horizontalPageMargin
                    text: oldCopies.working ? qsTr("Show") : qsTr("Clean up …")
                    enabled: page.pendingAction.length === 0
                    onClicked: page.start("clean")
                }
            }

            Item { width: 1; height: Theme.paddingLarge }
            Flow {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingMedium
                ActionPill {
                    kind: "primary"     // (471) the main action of the page
                    text: core.backupRunning ? qsTr("Backing up …") : qsTr("Back up now")
                    enabled: page.pendingAction.length === 0 && !core.backupRunning
                    onClicked: page.start("backup")
                }
                // (93) Local and Nextcloud backups
                ActionPill {
                    kind: "secondary"
                    text: qsTr("Restore …")
                    enabled: page.pendingAction.length === 0 && !core.backupRunning
                    onClicked: page.start("restore")
                }
            }

            Item { width: 1; height: Theme.paddingMedium }    // (412) Silica Label has no topPadding (see 304)
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: (page.needsPassword ? qsTr("\"Back up now\" saves to the phone and the Nextcloud.")
                                          : qsTr("\"Back up now\" saves to the phone."))
                      + " " + qsTr("\"Restore …\" reads from the phone and, if set up, the Nextcloud.")
            }
        }

        VerticalScrollDecorator {}
    }
}
