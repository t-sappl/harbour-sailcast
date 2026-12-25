// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "."

// (447) "What would you like to do?" at the top of a settings page: a few rows for things one
// needs rarely (change the memory card, restore a backup ...). tasks: [{key, title, text,
// shown}]: a tap emits taskClicked(key); shown: false hides a row (its condition does not
// hold); a row without shown is shown.
// (466) Unfolded until folded by hand; that is kept per page (ui.tasksFolded.<pageKey>). The
// head is there with one row, too.
Column {
    id: block

    // Settings key part, one per page ("downloads", "backup", ...)
    property string pageKey: ""
    property var tasks: []
    // (450) Only the rows whose condition holds
    readonly property var possibleTasks: {
        var list = []
        for (var i = 0; i < tasks.length; ++i) {
            if (tasks[i].shown !== false) {
                list.push(tasks[i])
            }
        }
        return list
    }
    // (466) While a task runs the rows stay as they were at its start (its conditions change
    // on the way: rows came and went), gray and not to be tapped
    property var _atStart: null
    readonly property var shownTasks: _atStart !== null ? _atStart : possibleTasks
    // Why the rows cannot be tapped now, "" = they can
    property string lockedText: running ? qsTr("The other tasks are available again when this one has finished.") : ""
    readonly property bool locked: lockedText !== ""
    signal taskClicked(string key)
    // (459) A running task shows its progress right under the head, also when the block is folded
    // (a task that runs for a while must not hide its progress at the foot of the page):
    // progressText "" = nothing runs, progressValue 0..1 (-1 = no bar), stop shown when stoppable
    property string progressText: ""
    property real progressValue: -1
    property bool stoppable: false
    signal stopClicked()
    readonly property bool running: progressText !== ""
    onRunningChanged: _atStart = running ? possibleTasks : null
    property bool open: true
    readonly property string _foldKey: "ui.tasksFolded." + pageKey

    width: parent ? parent.width : Screen.width
    visible: shownTasks.length > 0 || running

    Component.onCompleted: block.open = core.setting(block._foldKey, "0") !== "1"

    FoldHeader {
        visible: block.shownTasks.length > 0
        title: qsTr("What would you like to do?")
        open: block.open
        onClicked: {
            block.open = !block.open
            core.setSetting(block._foldKey, block.open ? "0" : "1")
        }
    }

    Column {
        width: parent.width
        visible: block.running
        spacing: Theme.paddingSmall
        Label {
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * Theme.horizontalPageMargin
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontSizeSmall
            color: Theme.highlightColor
            text: block.progressText
        }
        ProgressBar {
            visible: block.progressValue >= 0
            width: parent.width
            minimumValue: 0
            maximumValue: 1
            value: Math.max(0, block.progressValue)
        }
        ActionPill {
            visible: block.stoppable
            x: Theme.horizontalPageMargin
            text: qsTr("Stop")
            onClicked: block.stopClicked()
        }
        Item { width: 1; height: Theme.paddingMedium }
    }

    Column {
        width: parent.width
        visible: block.open && block.shownTasks.length > 0

        Label {
            visible: block.locked
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * Theme.horizontalPageMargin
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontSizeExtraSmall
            color: Theme.secondaryHighlightColor
            text: block.lockedText
        }

        Repeater {
            model: block.shownTasks
            // (447b) A plain Item with its own height: the BackgroundItem's
            // contentHeight did not follow the wrapped lines (rows overlapped)
            Item {
                id: row
                width: block.width
                height: rowCol.height + 2 * Theme.paddingMedium
                enabled: !block.locked
                opacity: enabled ? 1.0 : 0.4

                BackgroundItem {
                    id: bg
                    anchors.fill: parent
                    onClicked: block.taskClicked(modelData.key)
                }

                Column {
                    id: rowCol
                    anchors {
                        left: parent.left
                        right: parent.right
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2
                        verticalCenter: parent.verticalCenter
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        color: bg.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: modelData.title
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: bg.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                        text: modelData.text
                    }
                }
                PageArrow {}
            }
        }

        // The line that separates the block from the normal settings
        Item { width: 1; height: Theme.paddingLarge }
        Rectangle {
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * Theme.horizontalPageMargin
            height: Math.max(1, Math.round(Theme.pixelRatio))
            color: Theme.highlightColor
            opacity: 0.45
        }
        Item { width: 1; height: Theme.paddingMedium }
    }
}
