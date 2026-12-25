// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "TimeFormat.js" as TimeFormat

// One row of the podcast list (45, taken from PodcastsPage): cover, title,
// counts, listening time, "manual update", feed problem; context menu.
// The menu only calls appWindow/core (no callbacks created in the menu,
// see DESIGN "Countdowns from context menus").
ListItem {
    id: row

    property int podcastId: 0
    property string title: ""
    property string coverUrl: ""
    property int unplayed: 0
    property int started: 0     // (362) of the unplayed ones: started
    property int episodeCount: 0
    property real listenedSeconds: 0
    property int downloadedCount: 0
    property bool archived: false
    property bool manualUpdate: false
    property bool fresh: false      // new episodes since last opened (50)
    property bool video: false      // (247) video podcast: camera after the counts
    property string lastError: ""
    // (478) A folder of the user (audiobook): progress and time left instead of the counts
    property bool local: false
    property bool book: false       // ... of a book; else its files are episodes
    property bool away: false       // ... that is not reachable now
    property real totalSeconds: 0
    // (286) Auto-Add is on for this podcast: the symbol of the playlist handle
    property bool autoAdd: core.setting("podcast." + podcastId + ".autoAdd", "") !== ""

    Connections {
        target: core
        onSettingsChanged: row.autoAdd = core.setting("podcast." + row.podcastId + ".autoAdd", "") !== ""
    }

    contentHeight: Math.max(Theme.itemSizeLarge, textColumn.height + 2 * Theme.paddingMedium)
    onClicked: pageStack.push(appWindow.podcastPage(row.podcastId), { podcastId: row.podcastId })

    menu: Component {
        PodcastMenu {
            podcastId: row.podcastId
            title: row.title
            unplayed: row.unplayed
            local: row.local
            book: row.book
        }
    }

    // New episodes since the podcast was last opened (59): in the left
    // margin, as the unread dot in Sailfeed
    NewDot {
        visible: row.fresh
        size: Theme.itemSizeExtraSmall
        // 69: closer to the cover (it stuck to the screen edge)
        x: cover.x - width + Math.round(width * 0.3)
        z: 1
        anchors.verticalCenter: parent.verticalCenter
    }

    CoverImage {
        id: cover
        x: Theme.horizontalPageMargin
        anchors.verticalCenter: parent.verticalCenter
        width: Theme.itemSizeMedium
        height: width
        source: row.coverUrl
        fallbackText: row.title
        opacity: row.away ? 0.4 : 1.0

        // (293) Number of unplayed episodes as in the grid (was only in the text)
        Rectangle {
            visible: row.unplayed > 0 && !row.book
            anchors {
                top: parent.top
                right: parent.right
                margins: Theme.paddingSmall / 2
            }
            height: unplayedLabel.height + Theme.paddingSmall
            width: Math.max(height, unplayedLabel.width + Theme.paddingMedium)
            radius: height / 2
            color: Theme.highlightBackgroundColor
            Label {
                id: unplayedLabel
                anchors.centerIn: parent
                text: row.unplayed > 999 ? "999+" : row.unplayed
                font.pixelSize: Theme.fontSizeExtraSmall
                font.bold: true
                color: Theme.primaryColor
            }
        }

        // (248) Video podcast: camera bottom left on a dark spot, as in the
        // grid (the symbol after the counts was hardly visible)
        Rectangle {
            visible: row.video
            anchors {
                left: parent.left
                bottom: parent.bottom
                margins: Theme.paddingSmall / 2
            }
            width: Math.round(parent.width * 0.38)
            height: width
            radius: width / 2
            color: Qt.rgba(0, 0, 0, 0.55)
            VideoIcon {
                anchors.centerIn: parent
                width: Math.round(parent.width * 0.62)
                color: "white"
            }
        }

        // (478) A local folder: a folder on a dark spot, at the place of the camera
        Rectangle {
            visible: row.local
            anchors {
                left: parent.left
                bottom: parent.bottom
                margins: Theme.paddingSmall / 2
            }
            width: Math.round(parent.width * 0.38)
            height: width
            radius: width / 2
            color: Qt.rgba(0, 0, 0, 0.55)
            Image {
                anchors.centerIn: parent
                width: Math.round(parent.width * 0.72)
                height: width
                sourceSize.width: width
                sourceSize.height: height
                source: Qt.resolvedUrl("images/icon-folder.svg")     // (479) heavy lines
            }
        }
    }

    Column {
        id: textColumn
        anchors {
            left: cover.right
            leftMargin: Theme.paddingMedium
            right: parent.right
            rightMargin: Theme.horizontalPageMargin
            verticalCenter: parent.verticalCenter
        }
        Item {
            width: parent.width
            height: titleLabel.height
            Label {
                id: titleLabel
                width: parent.width - (autoMark.visible ? autoMark.width + Theme.paddingSmall : 0)
                text: row.title
                truncationMode: TruncationMode.Fade
                // (293) Nothing unplayed: weaker
                opacity: row.unplayed > 0 || row.highlighted ? 1.0 : 0.6
                color: row.highlighted ? Theme.highlightColor : Theme.primaryColor
            }
            // (286) Auto-Add on: the playlist symbol with the circle arrow,
            // quiet (the colour of the second line), after the title
            HighlightImage {
                id: autoMark
                visible: row.autoAdd
                source: Qt.resolvedUrl("images/icon-autoadd.svg")
                color: row.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                width: Math.max(Math.round(Theme.iconSizeSmall * 0.8 * 0.95), 36)
                height: Math.round(width * 34 / 40)
                sourceSize.width: width
                sourceSize.height: height
                fillMode: Image.PreserveAspectFit
                anchors.verticalCenter: titleLabel.verticalCenter
                x: Math.min(titleLabel.contentWidth + Theme.paddingSmall, parent.width - width)
            }
        }
        Label {
            id: countsLabel
            width: parent.width
            // (383) Measures the parts to break the line between them
            FontMetrics {
                id: countsMetrics
                font: countsLabel.font
            }
            text: {
                if (row.book) {
                    var left = Math.max(0, row.totalSeconds - row.listenedSeconds)
                    var state = row.episodeCount > 0 && row.unplayed === 0 ? qsTr("finished")
                              : row.totalSeconds > 0
                                ? qsTr("%1 left").arg(TimeFormat.length(left, qsTr("%1 h %2 min"), qsTr("%1 min"))) : ""
                    if (row.away) {
                        state = qsTr("Folder not reachable")
                    }
                    return qsTr("Local folder") + " \u00b7 " + qsTr("%n files", "", row.episodeCount) + (state !== "" ? " \u00b7 " + state : "")
                }
                // (362, Thomas 19 Nov) "unplayed" = not finished; how many of
                // them are started is said with it
                var unplayedText = qsTr("%n unplayed", "", row.unplayed)
                if (row.started > 0) {
                    unplayedText += " " + qsTr("(%n started)", "", row.started)
                }
                var parts = [unplayedText, qsTr("%n episodes", "", row.episodeCount)]
                if (row.local) {
                    parts.unshift(row.away ? qsTr("Folder not reachable") : qsTr("Local folder"))
                }
                if (row.listenedSeconds >= 60) {
                    parts.push(qsTr("%1 listened").arg(TimeFormat.length(row.listenedSeconds, qsTr("%1 h %2 min"), qsTr("%1 min"))))
                }
                // (194) A line breaks only between the parts, not inside
                // one ("166 h 42 min listened" stays together)
                for (var i = 0; i < parts.length; i++) {
                    parts[i] = parts[i].replace(/ /g, "\u00a0")
                }
                // (191) An arrow instead of "downloaded": the line fits more
                // often in one row; (255, usability check 254: "↓ 4" was
                // not understood) the word again, "4 downloaded"; (194)
                // kept with the part before it, so it never stands alone on
                // the second line
                if (row.downloadedCount > 0) {
                    parts[parts.length - 1] += "\u00a0·\u00a0" + qsTr("%1 downloaded").arg(row.downloadedCount).replace(/ /g, "\u00a0")
                }
                if (row.archived) {
                    parts.push(qsTr("ended").replace(/ /g, "\u00a0"))
                } else if (row.manualUpdate) {
                    parts.push(("⏸ " + qsTr("manual update")).replace(/ /g, "\u00a0"))
                }
                // (383, Thomas 19 Nov "226 episodes ·") The lines are broken
                // here, between two parts: the dot only stands between parts
                // on the same line, never at the end or start of a line
                // (review 383) the font is read here, so the line is measured
                // again once it is set; no normal space anywhere, the line
                // breaks only where it is broken here
                var unused = countsLabel.font.pixelSize
                var lines = []
                var line = ""
                for (var j = 0; j < parts.length; j++) {
                    var joined = line === "" ? parts[j] : line + "\u00a0·\u00a0" + parts[j]
                    if (line !== "" && countsMetrics.advanceWidth(joined) > countsLabel.width) {
                        lines.push(line)
                        line = parts[j]
                    } else {
                        line = joined
                    }
                }
                lines.push(line)
                // (review 383) A third line goes on the second, which then
                // fades out with "…" (elide works within a line)
                return lines.length > 2 ? lines[0] + "\n" + lines.slice(1).join("\u00a0·\u00a0")
                                        : lines.join("\n")
            }
            // Two lines at most (71): the statistics were cut off
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSizeExtraSmall
            color: row.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
        }
        Item {
            visible: row.book && row.totalSeconds > 0
            width: parent.width
            height: Theme.paddingSmall + bar.height
            Rectangle {
                id: bar
                anchors.bottom: parent.bottom
                width: parent.width
                height: Math.max(2, Theme.paddingSmall / 2)
                radius: height / 2
                color: Theme.rgba(Theme.highlightColor, 0.2)
                Rectangle {
                    width: row.totalSeconds > 0 ? parent.width * Math.min(1, row.listenedSeconds / row.totalSeconds) : 0
                    height: parent.height
                    radius: height / 2
                    color: Theme.highlightColor
                }
            }
        }
        Label {
            visible: row.lastError.length > 0
            width: parent.width
            text: core.shownError(row.lastError)    // (482)
            truncationMode: TruncationMode.Fade
            font.pixelSize: Theme.fontSizeExtraSmall
            color: Theme.errorColor
        }
    }
}
