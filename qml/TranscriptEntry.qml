// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (470) The way to the transcript (episode page, open player): at the right with the arrow at the
// word, like the other links of the app; the bubble is the one of the episode rows. The whole row
// can be tapped.
BackgroundItem {
    id: entry

    property real sideMargin: Theme.horizontalPageMargin

    height: Theme.itemSizeExtraSmall

    Row {
        anchors.right: parent.right
        anchors.rightMargin: entry.sideMargin
        height: parent.height
        spacing: Theme.paddingMedium

        TranscriptIcon {
            y: (entry.height - height) / 2
            width: Theme.iconSizeSmall
            color: word.color
        }
        Label {
            id: word
            y: (entry.height - height) / 2
            font.pixelSize: Theme.fontSizeSmall
            color: entry.highlighted ? Theme.primaryColor : Theme.highlightColor
            text: qsTr("Transcript") + " ›"
        }
    }
}
