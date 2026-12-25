// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// Restore a database backup (93, after Sailfeed's restore page): the copies
// on this phone (Downloads/Sailcast-Backups, newest first; the state before
// the last restore on top) and those in the folder "Sailcast-Backups" of the
// Nextcloud of the sync account. A tap asks first (RestoreBackupDialog);
// a Nextcloud backup is downloaded, then restored.
Page {
    id: page
    objectName: "restoreBackupPage"

    // Sync password (from the backup page) for the Nextcloud
    property string password: ""
    readonly property bool nextcloud: core.syncConfigured
                                      && core.setting("sync.backend", "nextcloud") === "nextcloud"

    property var localList: core.localBackups()
    property var cloudList: []
    property var cardList: []       // (471)
    property bool cloudBusy: false
    property string cloudError: ""
    property string fetching: ""
    // (431, code review 412) A backup being loaded is restored by this page: it stays until then
    backNavigation: fetching.length === 0 && !core.restoring

    // (450) Opened without the password (first-start button): load it here
    property bool passwordAsked: false

    function refresh() {
        localList = core.localBackups()
        core.listCardBackups()
        if (nextcloud) {
            cloudBusy = true
            cloudError = ""
            if (password.length === 0 && !core.syncPasswordStale()) {
                // (450) Ask once; an update while the answer is pending waits for it
                if (!passwordAsked) {
                    passwordAsked = true
                    secretStore.load("sync-password")
                }
                return
            }
            core.listNextcloudBackups(password)
        }
    }

    // (472) dayOnly: a backup from before 472 that was copied later, only its day is known
    function madeText(entry) {
        return entry.dayOnly ? TimeFormat.day(entry.modified, qsTr("today"), qsTr("yesterday")) : page.dateText(entry.modified)
    }

    function dateText(ms) {
        return ms > 0 ? TimeFormat.dateTime(ms, qsTr("today"), qsTr("yesterday"), "") : ""
    }

    function sizeText(bytes) {
        return qsTr("%1 MB").arg((bytes / 1048576).toFixed(1))
    }

    function localTitle(entry) {
        return entry.merge ? qsTr("Before merging podcasts")        // (473)
             : entry.undo ? qsTr("Before the last restore") : page.madeText(entry)
    }

    // (464) The result page follows (files found, passwords missing) - after the dialog is gone
    property bool _showResult: false
    function restore(path) {
        core.restoreBackup(path)        // (472) onRestoreFinished follows
    }
    function _openResult() {
        if (page._showResult && page.status === PageStatus.Active && !pageStack.busy) {
            page._showResult = false
            resultTimer.start()
        }
    }
    // (471) Not from onStatusChanged itself: "Binding loop ... status"
    Timer {
        id: resultTimer
        interval: 1
        onTriggered: pageStack.push(Qt.resolvedUrl("RestoreResultPage.qml"))
    }
    onStatusChanged: _openResult()
    Connections {
        target: pageStack
        onBusyChanged: page._openResult()
    }

    // Asks, then restores (a Nextcloud backup is downloaded first)
    // or cardPath: brought from the memory card first (471)
    function ask(title, localPath, cloudName, other, cardPath) {
        var dialog = pageStack.push(Qt.resolvedUrl("RestoreBackupDialog.qml"), { sourceTitle: title, other: other === true })
        dialog.accepted.connect(function() {
            if (cloudName.length > 0) {
                page.fetching = cloudName
                core.fetchNextcloudBackup(cloudName, page.password)
            } else if (cardPath) {
                page.fetching = cardPath
                core.fetchCardBackup(cardPath)
            } else {
                page.restore(localPath)
            }
        })
    }

    Component.onCompleted: refresh()

    Connections {
        target: secretStore
        onLoaded: {
            if (name !== "sync-password" || page.password.length > 0 || !page.cloudBusy) {
                return
            }
            if (ok) {
                page.password = value
            }
            // Without a password the list says so (the sync may still have it)
            core.listNextcloudBackups(page.password)
        }
    }

    Connections {
        target: core
        onNextcloudBackupsListed: {
            page.cloudBusy = false
            page.cloudList = ok ? backups : []
            page.cloudError = ok ? "" : error
        }
        onLocalBackupsChanged: page.localList = core.localBackups()     // (473) made or packed meanwhile
        onCardBackupsListed: page.cardList = backups
        onRemovableCardsChanged: core.listCardBackups()
        onCardBackupFetched: {
            page.fetching = ""
            if (!ok) {
                appWindow.showMessage(qsTr("Could not load the backup: %1").arg(error))
            } else {
                page.restore(path)
            }
        }
        onRestoreFinished: {
            if (ok) {
                page.refresh()
                page._showResult = true
                page._openResult()
            }
        }
        onNextcloudBackupFetched: {
            page.fetching = ""
            if (!ok && error.length === 0) {
                return      // (472) stopped
            }
            if (!ok) {
                appWindow.showMessage(qsTr("Could not load the backup: %1").arg(error))
            } else {
                page.restore(path)
            }
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        PullDownMenu {
            busy: page.cloudBusy
            MenuItem {
                text: qsTr("Update")
                onClicked: page.refresh()
            }
        }

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Restore")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("A backup replaces all data of Sailcast on this phone. Tap one to see what happens.")
            }

            // (453) A backup from before the memory card was emptied points to the card again
            Label {
                visible: core.lastCardClear() > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.highlightColor
                text: qsTr("The memory card was emptied on %1. Backups from before that point to files on the card; the files are on the phone now.")
                      .arg(page.dateText(core.lastCardClear() * 1000))
            }

            SectionHeader { text: qsTr("On this phone") }

            Repeater {
                model: page.localList
                BackgroundItem {
                    id: localItem
                    width: column.width
                    height: Math.max(Theme.itemSizeMedium, localItemColumn.height + 2 * Theme.paddingSmall)    // (482)
                    enabled: page.fetching.length === 0   // (413) not a second restore while one loads
                    onClicked: page.ask(page.localTitle(modelData), modelData.path, "", modelData.other)
                    Column {
                        id: localItemColumn
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            text: page.localTitle(modelData)
                            color: localItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                        }
                        Label {
                            width: parent.width
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: localItem.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                            text: (modelData.undo ? page.dateText(modelData.modified) + " · " : "")
                                  + (modelData.other ? qsTr("from another phone") + " · " : "")
                                  + modelData.name + " · " + page.sizeText(modelData.size)
                        }
                    }
                }
            }

            Label {
                visible: page.localList.length === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                text: qsTr("No backups on this phone yet")
            }

            // (471) Brought along on a memory card (Sailcast-Backups on the card)
            SectionHeader {
                visible: page.cardList.length > 0
                text: qsTr("On the memory card")
            }

            Repeater {
                model: page.cardList
                BackgroundItem {
                    id: cardItem
                    width: column.width
                    height: Math.max(Theme.itemSizeMedium, cardItemColumn.height + 2 * Theme.paddingSmall)    // (482)
                    enabled: page.fetching.length === 0
                    onClicked: page.ask(page.madeText(modelData) + " · " + qsTr("Memory card"), "", "", modelData.other, modelData.path)
                    Column {
                        id: cardItemColumn
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin - Theme.iconSizeMedium
                        anchors.verticalCenter: parent.verticalCenter
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            text: page.madeText(modelData) || modelData.name
                            color: cardItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                        }
                        Label {
                            width: parent.width
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: cardItem.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                            text: (modelData.other ? qsTr("from another phone") + " · " : "")
                                  + modelData.name + " · " + page.sizeText(modelData.size)
                        }
                    }
                    BusyIndicator {
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        size: BusyIndicatorSize.ExtraSmall
                        running: page.fetching === modelData.path
                    }
                }
            }

            SectionHeader {
                visible: page.nextcloud
                text: qsTr("In the Nextcloud")
            }

            NextcloudTransfer { download: true }        // (472)

            BusyIndicator {
                visible: running
                running: page.nextcloud && page.cloudBusy
                anchors.horizontalCenter: parent.horizontalCenter
                size: BusyIndicatorSize.Medium
            }

            Repeater {
                model: page.nextcloud ? page.cloudList : []
                BackgroundItem {
                    id: cloudItem
                    width: column.width
                    height: Math.max(Theme.itemSizeMedium, cloudItemColumn.height + 2 * Theme.paddingSmall)    // (482)
                    enabled: page.fetching.length === 0
                    onClicked: page.ask(page.madeText(modelData) + " · Nextcloud", "", modelData.name, modelData.other)
                    Column {
                        id: cloudItemColumn
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin - Theme.iconSizeMedium
                        anchors.verticalCenter: parent.verticalCenter
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            text: page.madeText(modelData) || modelData.name
                            color: cloudItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                        }
                        Label {
                            width: parent.width
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: cloudItem.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                            text: (modelData.other ? qsTr("from another phone") + " · " : "")
                                  + modelData.name + " · " + page.sizeText(modelData.size)
                        }
                    }
                    BusyIndicator {
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        size: BusyIndicatorSize.ExtraSmall
                        running: page.fetching === modelData.name
                    }
                }
            }

            Label {
                visible: page.nextcloud && !page.cloudBusy && page.cloudList.length === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                text: page.cloudError.length > 0 ? qsTr("Could not read the backups: %1").arg(page.cloudError)
                                                 : qsTr("No backups in the Nextcloud yet")
            }
        }

        VerticalScrollDecorator {}
    }

    RestoreRunning {}       // (472)
}
