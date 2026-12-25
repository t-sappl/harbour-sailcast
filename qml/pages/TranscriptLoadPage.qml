// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (474) "Load missing transcripts": for one podcast or for all (podcastId 0). How many of the
// newest episodes of each podcast, how many transcripts that are and about how much, then the
// progress with "Stop" and what came of it. It can be left while the task runs.
Page {
    id: page
    objectName: "transcriptLoadPage"
    readonly property bool hidesPlayerBar: true
    allowedOrientations: Orientation.All

    property int podcastId: 0
    property string podcastTitle: ""

    readonly property var choices: [10, 25, 50, 100, 0]     // 0 = all episodes
    property int newest: 25
    property var missing: ({ count: -1 })       // -1 = not counted yet
    property var task: core.transcriptTask()
    readonly property bool running: task.running === true
    // It ran while this page was open: its result is shown
    property bool ranHere: false

    // Counted a moment after the page is there: with many episodes it takes a while
    function countSoon() {
        countTimer.restart()
    }
    Timer {
        id: countTimer
        interval: 50
        onTriggered: if (!page.running) page.missing = core.missingTranscripts(page.podcastId, page.newest)
    }
    onStatusChanged: if (status === PageStatus.Active) countSoon()
    onNewestChanged: { ranHere = false; countSoon() }

    Connections {
        target: core
        onTranscriptTaskChanged: {
            var before = page.running
            page.task = core.transcriptTask()
            if (page.running) {
                page.ranHere = true
            } else if (before) {
                page.countSoon()
            }
        }
        onTranscriptsChanged: if (!page.running && page.status === PageStatus.Active) page.countSoon()
    }
    Component.onCompleted: if (running) ranHere = true

    function run(mobile) {
        if (!core.startTranscriptTask(podcastId, newest, mobile) && !running) {
            appWindow.showMessage(qsTr("Not possible right now. Try again later."))
        }
    }
    function start() {
        if (core.onWifi()) {
            run(false)
            return
        }
        if (!core.hasNetwork()) {
            appWindow.showMessage(qsTr("No connection"))
            return
        }
        var dialog = pageStack.push(Qt.resolvedUrl("MobileDataDialog.qml"), {
            acceptLabel: qsTr("Load"),
            message: page.sizeText() + "\n\n" + qsTr("Load the transcripts over mobile data anyway?")
        })
        dialog.accepted.connect(function() { page.run(true) })
    }

    function sizeText() {
        var text = qsTr("%n transcripts", "", missing.count)
        return missing.bytes >= 0
                ? text + " · " + qsTr("about %1").arg(TimeFormat.size(missing.bytes, qsTr("%1 MB"), qsTr("%1 GB"))) : text
    }

    function resultText() {
        var parts = [qsTr("%n transcripts loaded", "", task.loaded || 0)]
        if (task.notAvailable > 0) {
            parts.push(qsTr("%n not available", "", task.notAvailable))
        }
        var text = parts.join(", ")
        var why = task.end === "stopped" ? qsTr("Stopped.")
                : task.end === "wifi" ? qsTr("Stopped: no Wi-Fi.")
                : task.end === "connection" ? qsTr("Stopped: no connection.")
                : task.end === "space" ? qsTr("Stopped: not enough space.") : ""
        return why !== "" ? why + " " + text : text
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            PageHeader {
                title: qsTr("Load transcripts")
                description: page.podcastId > 0 ? page.podcastTitle : qsTr("All podcasts")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Loads the transcripts the podcasts offer and that are not on the phone yet. You can then read them without a network and search all of them at once.")
            }

            ComboBox {
                visible: !page.running
                label: qsTr("Episodes")
                description: page.podcastId > 0 ? "" : qsTr("Of each podcast")
                currentIndex: page.choices.indexOf(page.newest)
                menu: ContextMenu {
                    Repeater {
                        model: page.choices
                        MenuItem {
                            text: modelData === 0 ? qsTr("All episodes") : qsTr("The last %1").arg(modelData)
                            onClicked: page.newest = modelData
                        }
                    }
                }
            }

            Label {
                visible: !page.running && page.missing.count >= 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: page.missing.count > 0 ? Theme.highlightColor : Theme.secondaryColor
                text: page.missing.count > 0 ? page.sizeText() : qsTr("No transcripts are missing here.")
            }

            ActionPill {
                visible: !page.running
                enabled: page.missing.count > 0
                x: Theme.horizontalPageMargin
                kind: "primary"
                text: qsTr("Load")
                onClicked: page.start()
            }

            TranscriptTaskProgress {
                id: progress
            }

            Label {
                visible: page.ranHere && !page.running && (page.task.total || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: page.resultText()
            }

            // What the count leaves out, and what a stop means
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: {
                    var lines = [page.running ? qsTr("You can leave this page. If the app is closed, start again: what is loaded stays.")
                                              : qsTr("Transcripts are often on a different server than the podcast. That server sees your IP address, as with a download.")]
                    if (!page.running && page.missing.removed > 0) {
                        lines.push(qsTr("%n transcripts you deleted yourself are left out; load them on the page of the episode.", "", page.missing.removed))
                    }
                    if (!page.running && page.missing.notThere > 0) {
                        lines.push(qsTr("%n transcripts were not there at the last try; they are tried again after a week.", "", page.missing.notThere))
                    }
                    return lines.join("\n\n")
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
