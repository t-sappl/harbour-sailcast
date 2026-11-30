// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import QtMultimedia 5.6

// (381, VIDEO-PLAN.md sections 8 and 12) The one video output of the app.
// Created once by the window and never destroyed: it moves between the
// hosts the pages offer (picture area, full screen) and the parking spot
// in the overlay layer (appWindow.moveVideoTo). The PlayerController
// attaches the media player to it only while the player is stopped
// (_attachOutput in its loads) - attaching or detaching while it plays
// hangs the Sailfish backend (241/242). Moving the same output within the
// window is not a change for the backend (full screen since 242).
Rectangle {
    id: view

    property alias output: videoOutput

    // (review 381) No black dot over the pages while parked (1x1 pixel)
    color: parent === appWindow.videoParking ? "transparent" : "black"

    // (381) A host destroyed before it let the output go would leave it
    // without a parent (QQuickItem unparents its children): back to the
    // parking spot at once, never without a parent
    onParentChanged: {
        if (!parent) {
            console.warn("Video: the host went away without letting the output go - parking it")
            appWindow._applyVideoHost()
            return
        }
        appWindow.vt("view parent " + (parent === appWindow.videoParking ? "park"
                     : (parent.objectName ? parent.objectName : "?")))
    }
    onVisibleChanged: appWindow.vt("view visible " + visible)
    onWidthChanged: appWindow.vt("view size " + Math.round(width) + "x" + Math.round(height))

    VideoOutput {
        id: videoOutput
        anchors.fill: parent
        // Set by the PlayerController only (not a binding, VIDEO-PLAN 10.3)
        source: null
        fillMode: VideoOutput.PreserveAspectFit
        onSourceChanged: appWindow.vt("output source " + (source ? "player" : "none"))
        onSourceRectChanged: appWindow.vt("output sourceRect " + sourceRect.width + "x" + sourceRect.height)
        // (382, 4.326/12) Only when the window goes: a host cannot destroy
        // it (a destroyed item unparents its children, onParentChanged)
        Component.onDestruction: console.warn("Video: the output goes with the window (app closing)")
    }
}
