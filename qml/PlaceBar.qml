// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (395) One row of the storage page overview: name left, "n episodes · size"
// right (always in words, the bar is only a help), a thin bar below.
// fraction 0..1 = share of the bar that is filled.
Item {
    id: bar
    property string name
    property string detail
    property real fraction: 0
    property color barColor: Theme.highlightColor

    width: parent ? parent.width : Screen.width
    // Large fonts: name and detail do not fit side by side -> detail below the name
    readonly property real innerWidth: Math.max(0, bar.width - 2 * Theme.horizontalPageMargin)
    readonly property bool stacked: nameLabel.implicitWidth + detailLabel.implicitWidth + Theme.paddingMedium > innerWidth
    readonly property real labelsHeight: stacked ? nameLabel.height + detailLabel.height
                                                 : Math.max(nameLabel.height, detailLabel.height)
    height: labelsHeight + track.height + Theme.paddingSmall

    Label {
        id: nameLabel
        x: Theme.horizontalPageMargin
        width: bar.stacked ? bar.innerWidth
                           : Math.max(0, bar.innerWidth - detailLabel.implicitWidth - Theme.paddingMedium)
        truncationMode: TruncationMode.Fade
        text: bar.name
    }
    Label {
        id: detailLabel
        x: bar.stacked ? Theme.horizontalPageMargin : bar.width - Theme.horizontalPageMargin - width
        y: bar.stacked ? nameLabel.height : Math.max(0, nameLabel.baselineOffset - baselineOffset)
        width: Math.min(implicitWidth, bar.innerWidth)
        truncationMode: TruncationMode.Fade
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.secondaryColor
        text: bar.detail
    }
    Rectangle {
        id: track
        x: Theme.horizontalPageMargin
        y: bar.labelsHeight + Theme.paddingSmall
        width: bar.width - 2 * Theme.horizontalPageMargin
        height: Theme.paddingSmall
        radius: height / 2
        color: Theme.rgba(Theme.secondaryColor, 0.2)
        Rectangle {
            width: bar.fraction > 0 ? Math.max(height, track.width * Math.min(1, bar.fraction)) : 0
            height: parent.height
            radius: height / 2
            color: bar.barColor
        }
    }
}
