// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "TimeFormat.js" as TimeFormat

// (398) "Move downloads" in the podcast settings, under the download
// location: a line with what is not in place, the button (or why it cannot
// start), notes (videos, the missing card, files over 4 GB), and while the
// move runs a progress bar with "Stop" (Stop only here and in Settings ->
// Downloads, not in the banner). info = core.moveInfo(podcastId),
// move = core.moveStatus.
Column {
    id: section
    property int podcastId: 0
    property var info: ({})
    property var move: ({})
    readonly property bool moving: move.running === true && (move.podcasts || []).indexOf(podcastId) >= 0
    readonly property int count: info.count || 0
    readonly property string blocked: info.blocked || ""

    width: parent ? parent.width : 0
    // (398b) Also for what stays only (the episode playing, kept ones): the
    // page said nothing about them and the button seemed to be missing
    visible: moving || count > 0 || (info.missingCard || 0) > 0 || (info.tooBig || 0) > 0
             || (info.playing || 0) > 0 || (info.kept || 0) > 0
    spacing: Theme.paddingSmall

    function size(b) {
        return TimeFormat.size(b || 0, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    function reasonText(code) {
        return code === "otherMove" ? qsTr("Another move is running")
             : code === "downloading" ? qsTr("A download of this podcast is running")
             : code === "cardMissing" ? qsTr("Memory card not inserted")
             : code === "cardReadOnly" ? qsTr("Memory card is read-only")
             : code === "cardOther" ? qsTr("Different memory card inserted") : ""
    }

    Item { width: 1; height: Theme.paddingSmall }

    // "12 of 52 downloads are not on the memory card (1.4 GB)"
    Label {
        visible: !section.moving && section.count > 0
        x: Theme.horizontalPageMargin
        width: section.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.highlightColor
        text: {
            var t = section.info.target
            // (401b) From an earlier folder on the same card
            if (section.info.withinCard === true) {
                return qsTr("%n downloads are in an earlier folder (%1)", "", section.count)
                       .arg(section.size(section.info.bytes))
            }
            var pattern = t === "card" ? qsTr("%1 of %n downloads are not on the memory card (%2)", "", section.info.total || 0)
                        : t === "music" ? qsTr("%1 of %n downloads are not in the Music folder (%2)", "", section.info.total || 0)
                                        : qsTr("%1 of %n downloads are not on the phone (%2)", "", section.info.total || 0)
            return pattern.arg(section.count).arg(section.size(section.info.bytes))
        }
    }
    ActionPill {
        visible: !section.moving && section.count > 0
        enabled: section.blocked === ""
        kind: "secondary"
        x: Theme.horizontalPageMargin
        text: {
            var t = section.info.target
            if (section.info.withinCard === true) {
                return qsTr("Move %n downloads to %1", "", section.count).arg(section.info.cardFolder || "")
            }
            return t === "card" ? qsTr("Move %n downloads to the memory card", "", section.count)
                 : t === "music" ? qsTr("Move %n downloads to the Music folder", "", section.count)
                                 : qsTr("Move %n downloads to the phone", "", section.count)
        }
        onClicked: appWindow.askMove(section.podcastId)
    }
    // Why it cannot start; "Different memory card inserted" opens the card dialog
    BackgroundItem {
        visible: !section.moving && section.blocked !== "" && section.blocked !== "moving"
        width: section.width
        height: reasonLabel.height + 2 * Theme.paddingSmall
        enabled: section.blocked === "cardOther"
        onClicked: appWindow.openNewCardDialog()
        Label {
            id: reasonLabel
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * Theme.horizontalPageMargin
            anchors.verticalCenter: parent.verticalCenter
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontSizeExtraSmall
            color: Theme.errorColor
            text: section.reasonText(section.blocked) + (section.blocked === "cardOther" ? " ›" : "")
        }
    }
    // Notes: what stays
    Label {
        visible: text !== ""
        x: Theme.horizontalPageMargin
        width: section.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: {
            var parts = []
            if ((section.info.videosLeft || 0) > 0) {
                parts.push(qsTr("Videos are not moved."))
            }
            if ((section.info.missingCard || 0) > 0) {
                parts.push(qsTr("%n on the missing card skipped.", "", section.info.missingCard))
            }
            if ((section.info.tooBig || 0) > 0) {
                parts.push(qsTr("%n files are over 4 GB and stay where they are.", "", section.info.tooBig))
            }
            // (398b, Thomas 25 Nov) "4 of 5" with the fifth in the player
            if ((section.info.playing || 0) > 0) {
                // (401c, Thomas 27 Nov) The one in the player by name
                parts.push((section.info.playing === 1 && (section.info.playingTitle || "") !== "")
                           ? qsTr("\"%1\" is loaded in the player and cannot be moved right now.").arg(section.info.playingTitle)
                           : qsTr("%n playing or downloading stay where they are.", "", section.info.playing))
            }
            // (398b, Thomas 25 Nov) Kept downloads are never moved
            if ((section.info.kept || 0) > 0) {
                parts.push(qsTr("%n kept downloads stay where they are.", "", section.info.kept))
            }
            return parts.join(" ")
        }
    }

    // While it runs
    Label {
        visible: section.moving
        x: Theme.horizontalPageMargin
        width: section.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.highlightColor
        text: qsTr("Moving %1 of %2 …").arg(Math.min((section.move.done || 0) + 1, section.move.total || 0))
                                       .arg(section.move.total || 0)
              + ((section.move.cardFolder || "") !== "" ? " → " + section.move.cardFolder : "")   // (401b)
              + ((section.move.podcastCount || 0) > 1
                 ? " · " + qsTr("podcast %1 of %2").arg(section.move.podcastIndex || 1).arg(section.move.podcastCount)
                 : "")
    }
    ProgressBar {
        visible: section.moving
        width: section.width
        minimumValue: 0
        maximumValue: Math.max(1, section.move.total || 0)
        value: (section.move.done || 0) + (section.move.percent || 0) / 100
        label: (section.move.title || "") + " · " + (section.move.percent || 0) + " %"
    }
    ActionPill {
        visible: section.moving
        kind: "secondary"
        x: Theme.horizontalPageMargin
        text: qsTr("Stop")
        onClicked: core.stopMove()
    }
    // (405, Thomas 30 Nov) Swiping back is not "stop"
    Label {
        visible: section.moving
        x: Theme.horizontalPageMargin
        width: section.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: qsTr("The move continues in the background when you leave this page.")
    }

    Item { width: 1; height: Theme.paddingSmall }
}
