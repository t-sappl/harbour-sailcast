// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (490) The circle of a row in the selection mode, with a check mark when marked (was part
// of EpisodeDelegate). A plain drawn check: the theme icon is a box with a check (314).
Rectangle {
    id: mark

    property bool marked: false

    width: Theme.iconSizeSmallPlus
    height: width
    radius: width / 2
    color: marked ? Theme.highlightColor : "transparent"
    border.width: Math.max(2, Math.round(Theme.paddingSmall / 3))
    border.color: marked ? Theme.highlightColor : Theme.secondaryColor
    // The check: a short and a long stroke
    Item {
        visible: mark.marked
        anchors.centerIn: parent
        width: parent.width * 0.5
        height: width
        readonly property real stroke: Math.max(2, Math.round(Theme.paddingSmall / 2.5))
        Rectangle {
            width: parent.width * 0.42
            height: parent.stroke
            radius: height / 2
            color: Theme.highlightDimmerColor
            x: parent.width * 0.02
            y: parent.height * 0.55
            rotation: 45
            transformOrigin: Item.Left
        }
        Rectangle {
            width: parent.width * 0.78
            height: parent.stroke
            radius: height / 2
            color: Theme.highlightDimmerColor
            x: parent.width * 0.30
            y: parent.height * 0.84
            rotation: -50
            transformOrigin: Item.Left
        }
    }
}
