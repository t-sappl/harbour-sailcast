// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6

// (241/242) The episode image over the video area of the episode page.
// (381) The picture itself comes from the app's one output (MovingVideo),
// which moves into the page's host. (399, B4) The own VideoOutput of the
// 1.3 path (one output per page, reload on every page change) is gone.
Item {
    id: view

    // (245) The episode image over the area (paused, sound only, before the
    // first picture)
    property bool posterVisible: false
    property string episodeImageUrl: ""
    property string coverUrl: ""
    property string fallbackText: ""

    onParentChanged: appWindow.vt("view parent " + (parent && parent.objectName ? parent.objectName : "page/full"))

    Rectangle {
        anchors.fill: parent
        color: "black"
        visible: view.posterVisible

        EpisodeArt {
            anchors.centerIn: parent
            height: Math.round(parent.height * 0.85)
            width: height
            episodeImageUrl: view.episodeImageUrl
            coverUrl: view.coverUrl
            fallbackText: view.fallbackText
            showBadge: false
        }
    }
}
