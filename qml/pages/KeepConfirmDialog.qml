// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (398b, Thomas 25 Nov: "Keep" is not self-explaining) The confirmation of
// "Keep" and of its new counterpart "Stop keeping", for one episode
// (episodeId) or all downloads of a podcast (episodeId 0). It says what
// keeping means (never deleted or moved by Sailcast), where the files go
// (only files on the phone move, into the Music folder - 416: into the
// archive folder when there is an own one), and for "Stop
// keeping" that the clean-up may take played ones. The caller acts on
// accepted. info = core.keepInfo(podcastId, episodeId, stop).
// (398c) "Keep" asks only when files move (one episode) or for a whole
// podcast; "Stop keeping" warns about archive copies.
Dialog {
    id: dialog
    objectName: "keepConfirmDialog"
    readonly property bool hidesPlayerBar: true

    property int podcastId: 0
    property int episodeId: 0
    property var episodeIds: []                 // (489) several (Downloads page)
    property bool stop: false
    // (489) "Stop keeping": the downloads go as well (the caller runs a countdown)
    property alias alsoDelete: deleteSwitch.checked
    readonly property int deleteCount: count - (info.playing || 0) - (info.cardAway || 0)
    readonly property var info: episodeIds.length > 0 ? core.keepInfoFor(episodeIds, stop)
                                                      : core.keepInfo(podcastId, episodeId, stop)
    readonly property int count: info.count || 0
    readonly property int moveCount: info.move || 0
    readonly property bool single: episodeId > 0
    readonly property int archiveCount: info.archive || 0       // (398c) stop: from a podcast archive
    readonly property int unsureCount: info.unsure || 0         // (398c) of those, not checked yet
    readonly property int handPlayed: (info.played || 0) - (info.archivePlayed || 0)
    // (416) An own archive folder: "Keep" puts the files there, not into Music
    readonly property bool toArchive: core.archiveSeparate()

    canAccept: count > 0

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            DialogHeader {
                title: !dialog.stop ? qsTr("Keep %n downloads?", "", dialog.count)
                       : dialog.alsoDelete ? qsTr("Stop keeping and delete %n downloads?", "", dialog.count)
                                           : qsTr("Stop keeping %n downloads?", "", dialog.count)
                acceptText: !dialog.stop ? qsTr("Keep") : dialog.alsoDelete ? qsTr("Delete") : qsTr("Stop keeping")
            }
            // What it means
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                visible: !dialog.alsoDelete
                text: dialog.stop
                      ? (dialog.single
                         ? qsTr("Afterwards it is a normal download again: it can be moved, and the clean-up can delete it after listening.")
                         : qsTr("Afterwards they are normal downloads again: they can be moved, and the clean-up can delete them after listening."))
                      : qsTr("Kept downloads are never deleted automatically – neither by “Delete played downloads” nor by the clean-up – and Sailcast does not move or delete them until you stop keeping them.")
            }
            // Where the files are afterwards
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                visible: !dialog.alsoDelete
                text: {
                    if (dialog.stop || dialog.moveCount === 0) {
                        return dialog.single || dialog.count === 1 ? qsTr("The file stays where it is.")
                                                                   : qsTr("The files stay where they are.")
                    }
                    if (dialog.single || dialog.count === 1) {
                        return (dialog.info.moveVideos || 0) > 0
                               ? qsTr("The file goes from the phone to the Videos folder, visible to other apps.")
                               : dialog.toArchive ? qsTr("The file goes to the archive folder.")
                               : qsTr("The file goes from the phone to the Music folder, visible to other apps.")
                    }
                    var text = dialog.toArchive
                               ? (dialog.moveCount < dialog.count
                                  ? qsTr("%n downloads go to the archive folder; the others stay where they are.", "", dialog.moveCount)
                                  : qsTr("They go to the archive folder."))
                               : dialog.moveCount < dialog.count
                               ? qsTr("%n downloads on the phone go to the Music folder, visible to other apps; the others stay where they are.",
                                      "", dialog.moveCount)
                               : qsTr("They go from the phone to the Music folder, visible to other apps.")
                    if ((dialog.info.moveVideos || 0) > 0) {
                        text += " " + qsTr("Videos go to the Videos folder.")
                    }
                    return text
                }
            }
            // Stop keeping: played ones may go at the next clean-up
            // (398c: those kept by hand; archive copies have their own text)
            Label {
                visible: dialog.stop && !dialog.alsoDelete && dialog.info.cleanup === true && dialog.handPlayed > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: dialog.single || dialog.count === 1
                      ? qsTr("It has been played and may be deleted at the next clean-up.")
                      : qsTr("%n of them are played and may be deleted at the next clean-up.", "", dialog.handPlayed)
            }
            // (398c, Thomas 26 Nov) A file of a podcast archive: the clean-up
            // would take it like any download, and a backup that mirrors the
            // archive folder (rclone sync) loses it then, too
            Label {
                visible: dialog.stop && dialog.archiveCount > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.errorColor
                text: dialog.single || dialog.count === 1
                      ? (dialog.unsureCount > 0 ? qsTr("This file may come from a podcast archive.")
                                                : qsTr("This file comes from a podcast archive."))
                      : (dialog.unsureCount > 0 ? qsTr("%n of them may come from a podcast archive.", "", dialog.archiveCount)
                                                : qsTr("%n of them come from a podcast archive.", "", dialog.archiveCount))
            }
            Label {
                visible: dialog.stop && !dialog.alsoDelete && dialog.archiveCount > 0 && dialog.info.cleanup === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: {
                    var played = dialog.info.archivePlayed || 0
                    if (dialog.single || dialog.count === 1) {
                        return played > 0 ? qsTr("It has been played, so the clean-up can delete it right away.")
                                          : qsTr("Sailcast may delete it automatically after you have listened to it.")
                    }
                    if (played === 0) {
                        return qsTr("Sailcast may delete them automatically after you have listened to them.")
                    }
                    if (played === dialog.archiveCount) {
                        return qsTr("They are played, so the clean-up can delete them right away.")
                    }
                    return qsTr("%n of them are played, so the clean-up can delete those right away; the others after you have listened to them.",
                                "", played)
                }
            }
            // (489) Deleted, not only unprotected: an archive copy may be the last one
            Label {
                visible: dialog.alsoDelete && dialog.archiveCount > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.errorColor
                text: dialog.single || dialog.archiveCount === 1
                      ? qsTr("Deleting removes it from the archive as well. It may not be available to download again.")
                      : qsTr("Deleting removes those from the archive as well. They may not be available to download again.")
            }
            Label {
                visible: dialog.alsoDelete && (dialog.info.playing || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("The episode in the player is no longer kept, but its file stays.")
            }
            Label {
                visible: dialog.alsoDelete && (dialog.info.cardAway || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("%n files on a memory card that is not there stay.", "", dialog.info.cardAway || 0)
            }
            TextSwitch {
                id: deleteSwitch
                visible: dialog.stop
                text: qsTr("Also delete the downloads")
                checked: false
            }
            Label {
                visible: dialog.stop && !dialog.alsoDelete && dialog.archiveCount > 0 && dialog.info.cleanup === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("A backup that mirrors this folder (for example rclone sync) then loses the file as well.")
            }
        }
        VerticalScrollDecorator {}
    }
}
