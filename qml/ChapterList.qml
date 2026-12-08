// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "TimeFormat.js" as TimeFormat

// Chapters of the current episode for the expanded player bar (like the
// track preview there in Sailwave): visibleRows rows visible at once, more
// by scrolling inside the area. The current chapter is highlighted and
// scrolled into view when the bar opens; a tap jumps to the chapter.
SilicaListView {
    id: list

    property int visibleRows: 5
    // The bar is open: show the current chapter
    property bool expanded: false

    readonly property var player: appWindow.player
    readonly property real rowHeight: Theme.itemSizeSmall

    height: Math.min(count, visibleRows) * rowHeight
    clip: true
    model: player.chapters
    // (268) Downward drag from the top (see PlayerTabs): always
    // interactive, so a short list takes the drag from its rows
    signal swipedDown()
    interactive: true
    boundsBehavior: Flickable.DragOverBounds
    property bool _fromTop: false
    onDraggingVerticallyChanged: _fromTop = draggingVertically && atYBeginning
    onContentYChanged: {
        if (_fromTop && draggingVertically && contentY < originY - 2 * Theme.paddingLarge) {
            _fromTop = false
            swipedDown()
        }
    }

    function showCurrent() {
        if (player.chapterIndex >= 0 && player.chapterIndex < count) {
            positionViewAtIndex(player.chapterIndex, ListView.Center)
        }
    }

    onExpandedChanged: {
        if (expanded) {
            showCurrent()
        }
    }
    onCountChanged: {
        if (expanded) {
            showCurrent()
        }
    }

    delegate: BackgroundItem {
        id: row
        readonly property bool current: index === list.player.chapterIndex
        width: list.width
        // (428) A long title takes two lines, the row grows (was cut with a fade)
        height: Math.max(list.rowHeight, titleLabel.height + 2 * Theme.paddingSmall)
        highlighted: down || current
        onClicked: list.player.seek(modelData.start / 1000)
        // (348) Hold: bookmark this chapter (named after it); the panel
        // that opens shows what happened
        onPressAndHold: appWindow.addChapterBookmark(list.player.episodeId, modelData.start / 1000, modelData.title)

        Label {
            id: timeLabel
            x: Theme.horizontalPageMargin
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.itemSizeMedium
            text: TimeFormat.clock(modelData.start / 1000)
            font.pixelSize: Theme.fontSizeExtraSmall
            color: row.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
        }
        Label {
            id: titleLabel
            anchors {
                left: timeLabel.right
                leftMargin: Theme.paddingMedium
                right: parent.right
                rightMargin: Theme.horizontalPageMargin
                verticalCenter: parent.verticalCenter
            }
            text: modelData.title
            wrapMode: Text.Wrap
            maximumLineCount: 2
            truncationMode: TruncationMode.Fade
            font.pixelSize: Theme.fontSizeSmall
            font.bold: row.current
            color: row.highlighted ? Theme.highlightColor : Theme.primaryColor
        }
    }

    VerticalScrollDecorator {}
}
