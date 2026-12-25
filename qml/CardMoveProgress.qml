// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (478) How far the running move is, and "Stop" (steps of the page "Change memory card")
Column {
    id: progress
    property bool shown: false

    visible: shown
    width: parent ? parent.width : Screen.width
    spacing: Theme.paddingSmall

    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        color: Theme.highlightColor
        text: (core.moveStatus.total || 0) > 0
              ? qsTr("Moving: %1 of %2").arg(core.moveStatus.done || 0).arg(core.moveStatus.total)
              : qsTr("Starting the move …")
    }
    ProgressBar {
        visible: (core.moveStatus.total || 0) > 0
        width: parent.width
        minimumValue: 0
        maximumValue: Math.max(1, core.moveStatus.total || 0)
        value: (core.moveStatus.done || 0) + (core.moveStatus.percent || 0) / 100
    }
    ActionPill {
        visible: core.moveStatus.running === true
        x: Theme.horizontalPageMargin
        text: qsTr("Stop")
        onClicked: core.stopMove()
    }
}
