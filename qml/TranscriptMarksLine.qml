// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (478) "3 bookmarks ›" on the page of a transcript: a tap leads to the next one
BackgroundItem {
    id: line
    property int count: 0
    property bool floating: false       // over the text: with a background

    width: parent ? parent.width : Screen.width
    height: Theme.itemSizeExtraSmall

    Rectangle {
        visible: line.floating
        anchors.fill: parent
        z: -1
        color: Theme.highlightDimmerColor
        Rectangle {
            anchors.fill: parent
            color: Theme.rgba(Theme.highlightBackgroundColor, 0.25)
        }
    }
    BookmarkIcon {
        id: ribbon
        anchors {
            right: label.left
            rightMargin: Theme.paddingSmall
            verticalCenter: parent.verticalCenter
        }
        width: Theme.iconSizeExtraSmall * 0.8
        filled: true
        color: Theme.highlightColor
    }
    Label {
        id: label
        anchors {
            right: parent.right
            rightMargin: Theme.horizontalPageMargin
            verticalCenter: parent.verticalCenter
        }
        font.pixelSize: Theme.fontSizeSmall
        color: line.highlighted ? Theme.primaryColor : Theme.highlightColor
        text: qsTr("%n bookmarks", "", line.count) + " ›"
    }
}
