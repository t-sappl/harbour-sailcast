// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (445) The one pulley entry for the page "Saved": favorites (whole episodes,
// the heart) and bookmarks (places in an episode) - before "Bookmarks (n)"
// stood alone. Only there when something is saved.
// (452, Thomas 19 Dec: the long text looked odd) "Saved (", then the two symbols
// with their numbers, ")" - the heart and the bookmark ribbon, as everywhere else
// in the app (the star was dropped in 255: it was read as "favorite"). A symbol
// only when it has a number above 0.
MenuItem {
    id: item
    visible: core.favoriteCount + core.bookmarkCount > 0
    // The label is drawn by the row below
    text: ""
    onClicked: pageStack.push(Qt.resolvedUrl("pages/SavedPage.qml"))

    Row {
        id: line
        anchors.centerIn: parent
        spacing: Theme.paddingMedium
        readonly property color tint: (item.down || item.highlighted) ? Theme.highlightColor : Theme.primaryColor

        Label {
            anchors.verticalCenter: parent.verticalCenter
            color: line.tint
            text: qsTr("Saved")
        }
        // "(" right at the first symbol, ")" right at the last number
        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.paddingMedium

            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    color: line.tint
                    text: "("
                }
                Row {
                    visible: core.favoriteCount > 0
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.paddingSmall
                    HeartIcon {
                        filled: true
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.iconSizeSmall
                        color: line.tint
                    }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        color: line.tint
                        text: core.favoriteCount
                    }
                }
            }
            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0
                Row {
                    visible: core.bookmarkCount > 0
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.paddingSmall
                    BookmarkIcon {
                        filled: true
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.iconSizeSmall * 0.8
                        color: line.tint
                    }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        color: line.tint
                        text: core.bookmarkCount
                    }
                }
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    color: line.tint
                    text: ")"
                }
            }
        }
    }
}
