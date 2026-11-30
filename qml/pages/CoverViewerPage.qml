// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (395) The cover of an episode, large: black background, the picture edge to
// edge (full width, in landscape full height). A tap or the back gesture
// closes it. The same picture the episode page shows, from the image cache
// (no download of its own); the cached copy is at most 600 pixels.
Page {
    id: page
    objectName: "coverViewerPage"
    readonly property bool hidesPlayerBar: true
    allowedOrientations: Orientation.All

    property string source: ""
    property string fallbackText: ""

    Rectangle {
        anchors.fill: parent
        color: "black"
    }
    CoverImage {
        anchors.centerIn: parent
        width: Math.min(page.width, page.height)
        height: width
        radius: 0
        source: page.source
        fallbackText: page.fallbackText
    }
    MouseArea {
        anchors.fill: parent
        onClicked: pageStack.pop()
    }
}
