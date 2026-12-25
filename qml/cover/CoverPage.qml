// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// App cover: podcast name (fixed, one line), image (episode image with the
// podcast cover as a badge), the chapter ("▸ chapter") or else the episode
// title in up to 3 lines - no scrolling, covers are read at a glance (24) -
// and the remaining time, with play/pause and
// a second button as set (87, PlayerController.coverButton): next (chapter,
// then the next playlist episode, else the latest one in progress), skip
// back, skip forward or the sleep timer; without an episode the app name,
// the number of new episodes and an "Update" button (406).
CoverBackground {
    readonly property var player: appWindow.player

    Column {
        anchors.centerIn: parent
        width: parent.width - 2 * Theme.paddingLarge
        spacing: Theme.paddingSmall
        visible: player.hasEpisode

        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: feedbackTimer.running ? feedbackText : player.podcastTitle
            truncationMode: TruncationMode.Fade
            font.pixelSize: Theme.fontSizeExtraSmall
            color: feedbackTimer.running ? Theme.highlightColor : Theme.secondaryColor
        }

        EpisodeArt {
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width * 0.6
            height: width
            episodeImageUrl: player.episodeImageUrl
            coverUrl: player.coverUrl
            fallbackText: player.podcastTitle
            badgeFactor: 0.38
        }

        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: player.chapterTitle.length > 0 ? "\u25B8 " + player.chapterTitle : player.title
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSizeSmall
        }

        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: player.duration > 0 ? "-" + Math.ceil(Math.max(0, player.duration - player.position) / 60) + " min" : ""
            font.pixelSize: Theme.fontSizeExtraSmall
            color: Theme.secondaryColor
        }
    }

    // Short confirmation of a bookmark set from the cover (93): shown for
    // a moment instead of the podcast name
    property string feedbackText: ""
    Timer {
        id: feedbackTimer
        interval: 2500
    }

    // (406, Thomas 1 Dec) Without an episode: the app name, the number of
    // new episodes (only this one) and a button "Update" (as the pulley:
    // sync and feeds as set). Counted when the cover comes up and when the
    // data settle - not while it is out of sight.
    property int newCount: 0
    property int playId: -1     // (479) what the play button would start
    function countNew() {
        if (!player.hasEpisode && status === Cover.Active) {
            newCount = core.homeNewCount()
            playId = core.coverEpisode()
        }
    }
    onStatusChanged: countNew()
    Connections {
        target: player
        onHasEpisodeChanged: countNew()
    }
    Connections {
        target: core
        onDataSettled: countNew()
        onUpdatingChanged: if (!core.updating) countNew()    // not at every progress step
    }
    readonly property bool busyUpdating: core.updating || core.syncing

    Column {
        anchors.centerIn: parent
        width: parent.width - 2 * Theme.paddingLarge
        spacing: Theme.paddingMedium
        visible: !player.hasEpisode

        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: "Sailcast"
            font.pixelSize: Theme.fontSizeLarge
        }

        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontSizeSmall
            color: busyUpdating ? Theme.highlightColor : Theme.secondaryColor
            text: core.updating && core.updateProgress > 0
                  ? qsTr("Updating %1 %").arg(Math.round(core.updateProgress * 100))
                  : busyUpdating ? qsTr("Updating …")
                  : newCount > 0 ? qsTr("%n new episodes", "", newCount)
                  : qsTr("No new episodes")
        }
    }

    // (479) Something to go on with: play beside "Update"
    CoverActionList {
        enabled: !player.hasEpisode && playId > 0
        CoverAction {
            iconSource: "image://theme/icon-cover-play"
            onTriggered: {
                var id = core.coverEpisode()
                if (id > 0) {
                    player.playOrToggle(id, core.isQueued(id))
                }
            }
        }
        CoverAction {
            iconSource: "image://theme/icon-cover-sync"
            onTriggered: {
                if (!busyUpdating) {
                    appWindow.updateFromPulley()
                }
            }
        }
    }

    CoverActionList {
        enabled: !player.hasEpisode && playId <= 0
        CoverAction {
            iconSource: "image://theme/icon-cover-sync"
            onTriggered: {
                // Nothing twice: the pulley's function ignores a second tap
                // while the update runs
                if (!busyUpdating) {
                    appWindow.updateFromPulley()
                }
            }
        }
    }

    CoverActionList {
        enabled: player.hasEpisode
        CoverAction {
            iconSource: player.playing ? "image://theme/icon-cover-pause" : "image://theme/icon-cover-play"
            onTriggered: player.toggle()
        }
        // Second button as set (87): next / skip back / skip forward /
        // sleep timer (15 minutes, a second tap ends it)
        CoverAction {
            iconSource: player.coverButton === "back" ? "image://theme/icon-cover-previous"
                      : player.coverButton === "sleep" ? Qt.resolvedUrl("../images/cover-sleep.png")
                      : player.coverButton === "bookmark" ? Qt.resolvedUrl("../images/cover-bookmark.png")
                      // (205) The media player's symbol (as pause): the
                      // general "next" is an arrow in a circle
                      : "image://theme/icon-cover-next-song"
            onTriggered: {
                if (player.coverButton === "bookmark") {
                    // (93) An unnamed bookmark at the current position;
                    // the cover shows it for a moment
                    var seconds = player.position
                    if (core.addBookmark(player.episodeId, seconds) > 0) {
                        feedbackText = qsTr("Bookmark") + " " + TimeFormat.clock(seconds)
                        feedbackTimer.restart()
                    }
                } else if (player.coverButton === "sleep") {
                    if (appWindow.sleepTimer.active) {
                        appWindow.sleepTimer.cancel()
                        appWindow.sleepTimer.noteDismissed(true)    // (409)
                    } else {
                        // (320) Timer and "End of the episode" exclude each other
                        player.stopAtEnd = false
                        appWindow.sleepTimer.start(15)
                    }
                } else {
                    player.coverAction()
                }
            }
        }
    }
}
