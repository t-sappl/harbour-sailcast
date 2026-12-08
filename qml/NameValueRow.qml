// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (398b, Thomas 25 Nov) A row "name ...... value" for plain facts: the name
// left at the page margin (like the podcast rows below it), the value right
// in the second colour (like their sizes). DetailItem put both around the
// middle of the page. When both do not fit in one line (large fonts, long
// card names) the value goes under the name.
Item {
    id: row
    property string label
    property string value
    // (427) Optional tap (the most listened podcast on the statistics page).
    // A BackgroundItem around the row left a gap above it and cut the value
    // at a large font
    property bool clickable: false
    signal clicked()

    width: parent ? parent.width : 0
    height: (stacked ? nameLabel.height + valueLabel.height : Math.max(nameLabel.height, valueLabel.height))
            + 2 * Theme.paddingSmall

    readonly property real usable: Math.max(0, width - 2 * Theme.horizontalPageMargin)
    // From the natural widths (not the shown ones: no binding loop)
    readonly property bool stacked: nameLabel.implicitWidth + Theme.paddingLarge + valueLabel.implicitWidth > usable

    Rectangle {
        anchors.fill: parent
        visible: tap.pressed
        color: Theme.highlightBackgroundColor
        opacity: Theme.highlightBackgroundOpacity
    }
    MouseArea {
        id: tap
        anchors.fill: parent
        enabled: row.clickable
        onClicked: row.clicked()
    }

    Label {
        id: nameLabel
        x: Theme.horizontalPageMargin
        y: Theme.paddingSmall
        width: row.stacked ? row.usable : implicitWidth
        wrapMode: Text.Wrap
        color: Theme.highlightColor
        text: row.label
    }
    Label {
        id: valueLabel
        x: row.stacked ? Theme.horizontalPageMargin : row.width - Theme.horizontalPageMargin - width
        y: row.stacked ? nameLabel.y + nameLabel.height
                       : nameLabel.y + nameLabel.baselineOffset - baselineOffset
        width: row.stacked ? row.usable : implicitWidth
        wrapMode: Text.Wrap
        horizontalAlignment: row.stacked ? Text.AlignLeft : Text.AlignRight
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.secondaryHighlightColor
        text: row.value
    }
}
