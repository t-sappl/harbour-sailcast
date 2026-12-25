// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (471) "Move to a new phone" (task on Backup and restore): what to do on this phone, in order,
// and what then follows on the new one. Every step looks at the real state, so the page can be
// left and opened again. Nothing is deleted here.
Page {
    id: page
    objectName: "settingsMovePhonePage"
    readonly property bool hidesPlayerBar: true

    // Read again when something changed: once for several changes in a row and only while the page
    // is shown (all downloads are looked at)
    property int rev: 0                 // the cheap ones: settings and the backup
    property bool stale: true
    property bool known: false          // read at least once
    property var files: ({})
    property var card: ({})
    property var info: ({})
    readonly property bool moving: core.moveStatus.running === true || appWindow.moveStarting
    onMovingChanged: changed()
    onStatusChanged: {
        if (status === PageStatus.Active && stale) {
            lookTimer.restart()
        }
    }
    Component.onCompleted: look()
    function changed() {
        stale = true
        if (status === PageStatus.Active) {
            lookTimer.restart()
        }
    }
    function look() {
        stale = false
        files = core.movePhoneFiles()
        card = core.cardChoice()
        info = moving || way === "none" ? ({}) : (way === "card" ? core.cardTakeInfo() : core.gatherInfo())
        known = true
    }
    Timer {
        id: lookTimer
        interval: 300
        onTriggered: page.look()
    }
    Connections {
        target: core
        onDataSettled: page.changed()
        onSettingsChanged: {
            page.rev++
            page.changed()
        }
        onRemovableCardsChanged: page.changed()
        onMoveBackupChanged: page.rev++
    }

    readonly property bool cardThere: card.state === "ok"
    readonly property bool noFiles: (files.count || 0) === 0

    // "card", "none" or "computer"; the one that fits is chosen until one is tapped
    readonly property string chosenWay: rev >= 0 ? core.setting("move.way", "") : ""
    readonly property string way: chosenWay !== "" ? chosenWay
                                : (cardThere || (files.card || 0) > 0 ? "card" : "none")

    readonly property bool hasFileStep: way !== "none" && !noFiles
    readonly property bool filesReady: !hasFileStep
                                       || (!moving && (info.count || 0) === 0 && (info.playing || 0) === 0
                                           && (way !== "card" || cardThere || (files.card || 0) > 0))
    // The episode in the player and files too large for the card must not hold up the rest
    readonly property bool canBackUp: known && !moving && (!hasFileStep || (info.count || 0) === 0)

    readonly property var backup: rev >= 0 ? core.moveBackupState() : ({})
    readonly property bool backupDone: (backup.at || 0) > 0 && backup.cardRunning !== true
                                       && (way !== "card" || (backup.card || "") !== "")
    readonly property bool resting: rev >= 0 && core.phoneResting()

    // Nextcloud: the password first, as on the backup page
    readonly property bool cloud: rev >= 0 && core.nextcloudBackupPossible()
    property string syncPassword: ""
    property bool passwordAsked: false
    property bool pendingBackup: false

    function backUp() {
        if (cloud && syncPassword.length === 0 && !passwordAsked && !core.syncPasswordStale()) {
            passwordAsked = true
            pendingBackup = true
            secretStore.load("sync-password")
            return
        }
        core.makeMoveBackup(way === "card", syncPassword)
    }
    Connections {
        target: secretStore
        onLoaded: {
            if (name !== "sync-password" || !page.pendingBackup) {
                return
            }
            page.pendingBackup = false
            if (ok) {
                page.syncPassword = value
            }
            page.backUp()
        }
    }

    function sizeText(bytes) {
        return TimeFormat.size(bytes, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    function choose(value) {
        core.setSetting("move.way", value)
        look()
    }
    function reasonText(code) {
        return code === "otherMove" || code === "moving" ? qsTr("Another move is running")
             : code === "downloading" ? qsTr("Downloads are running – wait until they are finished")
             : code === "cardReadOnly" ? qsTr("The memory card is read-only")
             : code === "cardOther" ? qsTr("A different memory card is inserted")
             : code === "cardMissing" ? qsTr("The memory card is not inserted") : ""
    }
    readonly property string filesText: {
        if (noFiles) {
            return qsTr("There are no downloaded files on this phone.")
        }
        var places = []
        if (files.card > 0) {
            places.push(qsTr("%1 on the memory card").arg(files.card))
        }
        if (files.music > 0) {
            places.push(qsTr("%1 in the Music and Videos folders").arg(files.music))
        }
        if (files.hidden > 0) {
            places.push(qsTr("%1 on the phone (hidden)").arg(files.hidden))
        }
        return qsTr("%n downloads", "", files.count) + " (" + sizeText(files.bytes) + "): " + places.join(", ")
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Move to a new phone")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Podcasts, listening state, playlist and own lists, favorites, bookmarks and settings come along with a backup. Nothing is deleted on this phone. You can leave this page and go on later.")
            }
            // (482) Folders of the user are only read, so nothing moves them
            Label {
                visible: core.hasLocalFolders()
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: implicitHeight + Theme.paddingMedium
                verticalAlignment: Text.AlignBottom
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Your own folders (audiobooks, local podcasts) are not moved: copy them to the same place on the new phone yourself. Those on the memory card come with the card.")
            }
            Label {
                visible: page.known && !page.moving && page.card.entries > 0
                         && (page.card.state === "ok" || core.archiveOnCard())
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                height: implicitHeight + Theme.paddingLarge     // (475) apart from the text above
                verticalAlignment: Text.AlignBottom
                text: qsTr("Same phone, only a new card?")
            }
            ActionPill {
                visible: page.known && !page.moving && page.card.entries > 0
                         && (page.card.state === "ok" || core.archiveOnCard())
                x: Theme.horizontalPageMargin
                text: qsTr("Change memory card")
                onClicked: pageStack.replace(Qt.resolvedUrl("ChangeCardPage.qml"))
            }
            Item { width: 1; height: Theme.paddingMedium }

            MoveStep {
                number: 1
                title: qsTr("Take your files along?")
                done: page.chosenWay !== "" || page.noFiles

                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: page.filesText
                }
                TextSwitch {
                    automaticCheck: false
                    enabled: !page.moving
                    checked: page.way === "card"
                    text: qsTr("With the memory card")
                    description: page.cardThere || page.card.used === true
                                 ? qsTr("Everything goes onto the card, and the card goes into the new phone. Nothing has to be loaded again.")
                                 : qsTr("Everything goes onto a card, and the card goes into the new phone. Insert a memory card for this.")
                    onClicked: page.choose("card")
                }
                TextSwitch {
                    automaticCheck: false
                    enabled: !page.moving
                    checked: page.way === "none"
                    text: qsTr("Without the files")
                    description: qsTr("Only the backup moves. The new phone can load the downloads again.")
                                 + ((page.files.protected || 0) > 0
                                    ? " " + qsTr("%n kept files or files of ended podcasts may not be on the internet any more.", "", page.files.protected) : "")
                    onClicked: page.choose("none")
                }
                TextSwitch {
                    automaticCheck: false
                    enabled: !page.moving
                    checked: page.way === "computer"
                    text: qsTr("With a computer")
                    description: qsTr("The files go into the Music and Videos folders. You copy these folders to the new phone yourself.")
                    onClicked: page.choose("computer")
                }
            }

            MoveStep {
                visible: page.hasFileStep
                number: 2
                title: qsTr("Move the files")
                done: page.filesReady

                Label {
                    visible: page.moving
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.highlightColor
                    text: (core.moveStatus.total || 0) > 0
                          ? qsTr("Moving: %1 of %2").arg(core.moveStatus.done || 0).arg(core.moveStatus.total)
                          : qsTr("Starting the move …")
                }
                ProgressBar {
                    visible: page.moving && (core.moveStatus.total || 0) > 0
                    width: parent.width
                    minimumValue: 0
                    maximumValue: Math.max(1, core.moveStatus.total || 0)
                    value: (core.moveStatus.done || 0) + (core.moveStatus.percent || 0) / 100
                }
                ActionPill {
                    visible: core.moveStatus.running === true
                    x: Theme.horizontalPageMargin
                    text: qsTr("Stop")
                    onClicked: core.stopMove()
                }

                Label {
                    visible: !page.moving && text !== ""
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    text: {
                        if ((page.info.count || 0) > 0) {
                            var size = page.sizeText(page.info.bytes || 0)
                            return page.way === "card"
                                   ? qsTr("%n files go onto the memory card.", "", page.info.count) + (page.info.bytes > 0 ? " " + qsTr("%1 are copied.").arg(size) : "")
                                   : qsTr("%n files go into the Music and Videos folders.", "", page.info.count)
                        }
                        if ((page.info.playing || 0) > 0 || (page.info.tooBig || 0) > 0) {
                            return ""       // said below
                        }
                        if (page.way === "card") {
                            return page.filesReady ? qsTr("All files are on the memory card.")
                                                  : page.reasonText(page.card.state === "other" ? "cardOther" : page.card.state === "readOnly" ? "cardReadOnly" : "cardMissing")
                        }
                        return qsTr("No downloads are left in the hidden folder.")
                    }
                }
                Label {
                    visible: !page.moving && ((page.info.kept || 0) > 0 || (page.info.ended || 0) > 0)
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("Kept files stay kept, ended podcasts stay ended.")
                }
                Label {
                    visible: !page.moving && (page.info.inPlace || 0) > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("Files of other apps left where they lay (%1) are moved too; the other app does not find them there any more.").arg(page.info.inPlace || 0)
                }
                Repeater {
                    model: page.moving ? [] : (page.info.blocked || [])
                    Label {
                        x: Theme.horizontalPageMargin
                        width: column.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: page.reasonText(modelData)
                    }
                }
                Label {
                    visible: !page.moving && page.info.enough === false
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("Not enough space: %1 needed, %2 free")
                          .arg(page.sizeText(page.info.bytes || 0))
                          .arg(page.sizeText(Math.max(0, (page.info.free || 0) - (page.info.reserve || 0))))
                }
                Label {
                    visible: !page.moving && (page.info.tooBig || 0) > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.highlightColor
                    text: qsTr("%n files are larger than 4 GB, too large for this card. They stay on the phone.", "", page.info.tooBig || 0)
                }
                Label {
                    visible: !page.moving && (page.info.playing || 0) > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.highlightColor
                    text: (page.info.playingTitle || "") !== ""
                          ? qsTr("\"%1\" is loaded in the player and stays where it is. Close the player to take this episode along.").arg(page.info.playingTitle)
                          : qsTr("Playing or downloading, they stay where they are: %1").arg(page.info.playing || 0)
                }
                // (473) The settings come along with the backup: new downloads would go to the phone again
                Column {
                    id: placeOffer
                    readonly property bool onCard: page.rev >= 0 && core.setting("downloads.location", "") === "card"
                    property bool done: false       // chosen here: said instead of the offer
                    visible: !page.moving && page.way === "card" && page.filesReady && page.cardThere
                             && (page.files.card || 0) > 0 && (!onCard || done)
                    width: parent.width
                    spacing: Theme.paddingSmall
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        text: placeOffer.onCard ? qsTr("New downloads go to the memory card, on the new phone too.")
                              : qsTr("New downloads still go to the phone. Should they go to the memory card from now on, on the new phone too? Do this before the backup.")
                    }
                    Label {
                        readonly property int own: page.rev >= 0 ? core.podcastsWithOwnLocation() : 0
                        visible: own > 0
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                        text: qsTr("%n podcasts have a place of their own, it stays.", "", own)
                    }
                    ActionPill {
                        visible: !placeOffer.onCard
                        x: Theme.horizontalPageMargin
                        text: qsTr("Use the memory card")
                        onClicked: {
                            placeOffer.done = true
                            core.setDownloadLocation("card")
                        }
                    }
                }
                ActionPill {
                    visible: !page.moving && page.way === "card" && page.card.state === "other"
                    x: Theme.horizontalPageMargin
                    text: qsTr("Decide about this card …")
                    onClicked: appWindow.openNewCardDialog()
                }
                ActionPill {
                    visible: !page.moving && (page.info.count || 0) > 0
                    x: Theme.horizontalPageMargin
                    kind: "primary"
                    enabled: page.info.canStart === true
                    text: qsTr("Move the files")
                    onClicked: appWindow.startMoveJob(page.way === "card" ? "take" : "gather")
                }

                Label {
                    visible: !page.moving && page.way === "computer" && (page.files.card || 0) > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.highlightColor
                    text: qsTr("%n files are on the memory card. Put the card into the new phone, or bring them to this phone first.", "", page.files.card || 0)
                }
                ActionPill {
                    visible: !page.moving && page.way === "computer" && (page.files.card || 0) > 0
                    x: Theme.horizontalPageMargin
                    text: qsTr("Bring to this phone …")
                    onClicked: pageStack.push(Qt.resolvedUrl("CardClearDialog.qml"), { offerMovePhone: false })
                }
            }

            MoveStep {
                id: backupStep
                number: page.hasFileStep ? 3 : 2
                title: qsTr("Back up")
                done: page.backupDone
                waitText: page.canBackUp ? "" : qsTr("When the files are moved: the backup remembers where they are.")

                TextSwitch {
                    readonly property var loaded: page.rev >= 0 ? core.loadedTranscripts() : ({})
                    visible: (loaded.count || 0) > 0
                    automaticCheck: false
                    checked: page.rev >= 0 && core.setting("backup.transcripts", "0") === "1"
                    text: qsTr("Include loaded transcripts")
                    description: qsTr("%n transcripts", "", loaded.count || 0) + " · " + page.sizeText(loaded.bytes || 0) + ". "
                                 + qsTr("Without this they can be loaded again from the podcast. Your own ones are always included.")
                    onClicked: core.setSetting("backup.transcripts", checked ? "0" : "1")
                }

                Label {
                    visible: (page.backup.at || 0) === 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    text: (page.way === "card" ? qsTr("Saves a backup on this phone and on the memory card.")
                                               : qsTr("Saves a backup on this phone."))
                          + (page.cloud ? " " + qsTr("It is also copied to the Nextcloud.") : "")
                }
                Label {
                    visible: (page.backup.at || 0) > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    text: qsTr("Backed up: %1").arg(TimeFormat.dateTime(page.backup.at || 0, qsTr("today"), qsTr("yesterday"), ""))
                          + "\n" + (page.backup.name || "") + " · " + page.sizeText(page.backup.size || 0)
                }
                Label {
                    visible: (page.backup.at || 0) > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: {
                        var lines = [qsTr("On this phone: %1").arg("Downloads/Sailcast-Backups")]
                        if (page.backup.cardRunning === true) {
                            lines.push(qsTr("Is being copied to the memory card …"))
                        } else if ((page.backup.card || "") !== "") {
                            lines.push(qsTr("On the memory card: %1").arg("Sailcast-Backups"))
                        }
                        if (!core.backupUploading && page.cloud && core.lastNextcloudBackup() >= page.backup.at) {
                            lines.push(qsTr("In the Nextcloud: %1").arg("Sailcast-Backups"))
                        }
                        return lines.join("\n")
                    }
                }
                NextcloudTransfer {}        // (472) how far it is, and "Stop"
                Label {
                    visible: page.backup.cardRunning !== true && (page.backup.cardError || "") !== ""
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("Backup to the memory card failed: %1").arg(page.backup.cardError || "")
                }
                Label {
                    visible: (page.backup.at || 0) > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("What you do in Sailcast from now on is not in this backup. Back up again right before you change the phone.")
                }
                ActionPill {
                    x: Theme.horizontalPageMargin
                    kind: page.backupDone ? "secondary" : "primary"
                    enabled: !page.pendingBackup && !core.backupRunning && page.backup.cardRunning !== true && !core.backupUploading
                             && (page.way !== "card" || page.cardThere)
                    text: core.backupRunning ? qsTr("Backing up …")
                        : (page.backup.at || 0) > 0 ? qsTr("Back up again") : qsTr("Back up now")
                    onClicked: page.backUp()
                }
                Label {
                    visible: page.way === "card" && !page.cardThere && !page.backupDone
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("Insert the memory card first")
                }
            }

            MoveStep {
                number: page.hasFileStep ? 4 : 3
                title: qsTr("On the new phone")

                Repeater {
                    model: {
                        var list = [qsTr("Install Sailcast, version %1 or newer. Do not add podcasts yet.").arg(core.version.split(" ")[0])]
                        if (page.way === "card") {
                            list.push(qsTr("Put the memory card into the new phone."))
                        } else if (page.way === "computer") {
                            list.push(qsTr("Copy the folders Music, Videos and Downloads/Sailcast-Backups to the same places on the new phone. Do this before you restore."))
                        } else {
                            list.push(qsTr("Copy the backup into the folder Downloads/Sailcast-Backups on the new phone, for example with a computer.")
                                      + (page.cloud ? " " + qsTr("Or set up the sync with your Nextcloud there: the backup is then in the list.") : ""))
                        }
                        list.push(qsTr("Open Sailcast and tap \"Restore from a backup\"."))
                        list.push(qsTr("Enter your passwords again (sync, podcasts with a login). They are not part of a backup."))
                        return list
                    }
                    Item {
                        width: column.width
                        height: line.height
                        Label {
                            id: bullet
                            x: Theme.horizontalPageMargin
                            font.pixelSize: Theme.fontSizeSmall
                            color: Theme.secondaryColor
                            text: "•"
                        }
                        Label {
                            id: line
                            anchors {
                                left: bullet.right
                                leftMargin: Theme.paddingMedium
                                right: parent.right
                                rightMargin: Theme.horizontalPageMargin
                            }
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeSmall
                            text: modelData
                        }
                    }
                }
            }

            MoveStep {
                number: page.hasFileStep ? 5 : 4
                title: qsTr("This phone afterwards")
                done: page.resting

                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    text: page.resting
                          ? qsTr("Sailcast on this phone does not update, sync or back up by itself any more. Podcasts and files are still here.")
                          : qsTr("When everything is on the new phone: stop updates, sync and automatic backups here, so that the two phones do not get in each other's way. Nothing is deleted, and you can switch it on again.")
                }
                ActionPill {
                    x: Theme.horizontalPageMargin
                    text: page.resting ? qsTr("Switch on again") : qsTr("Stop sync and automatic backup")
                    onClicked: {
                        core.setPhoneResting(!page.resting)
                        appWindow.syncWithUpdate = core.setting("sync.withUpdate", "1") === "1"
                    }
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
