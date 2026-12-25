// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (474) The running task "Load missing transcripts": what it does, bar and "Stop". On its page
// and under its row in the settings. Nothing is shown while no task runs.
Column {
    id: progress

    property var task: core.transcriptTask()
    // Only when the task is about this podcast (0 = whatever runs)
    property int podcastId: 0
    readonly property bool running: task.running === true && (podcastId === 0 || task.podcastId === podcastId)

    Connections {
        target: core
        onTranscriptTaskChanged: progress.task = core.transcriptTask()
    }

    visible: running
    width: parent ? parent.width : 0
    spacing: Theme.paddingSmall

    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.highlightColor
        text: qsTr("Loading transcript %1 of %2 …")
              .arg(Math.min((progress.task.done || 0) + 1, progress.task.total || 0)).arg(progress.task.total || 0)
              + (progress.podcastId === 0 && (progress.task.title || "") !== "" ? " · " + progress.task.title : "")
    }
    ProgressBar {
        width: parent.width
        minimumValue: 0
        maximumValue: 1
        value: (progress.task.total || 0) > 0 ? (progress.task.done || 0) / progress.task.total : 0
    }
    ActionPill {
        x: Theme.horizontalPageMargin
        text: qsTr("Stop")
        onClicked: core.stopTranscriptTask()
    }
    Item { width: 1; height: Theme.paddingMedium }
}
