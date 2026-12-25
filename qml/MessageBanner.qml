// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// Short message above the player bar, disappears after a few seconds.
// Tap: hide at once.
Rectangle {
    id: banner

    // (289) A message that comes while another one is still shown is put
    // under it (up to three lines) instead of replacing it: a failure was
    // overwritten within seconds by "n new episodes" and not seen
    property var _lines: []
    // (385) A message with an action ("<title> subscribed" · "Open"): the
    // action is a line of its own under the text; a tap on it runs the
    // callback and hides the message. Only the last message's action counts.
    property string actionText: ""
    property var actionCallback: null

    // (385, Thomas 22 Nov 19:20) Whether a message is on screen, kept here: the
    // fade-in makes `opacity` read ~0 for a moment, so a second message within
    // milliseconds ("<title> subscribed", then "1 new episode") replaced the first
    property bool _on: false
    function hide() {
        _on = false
        opacity = 0
    }

    // (473) A message that does not hold any more; the others stay
    function drop(text) {
        if (!_on || _lines.indexOf(text) < 0) {
            return
        }
        if (_lines.length === 1) {
            hide()
            return
        }
        _lines = _lines.filter(function(line) { return line !== text })
        label.text = _lines.join("\n")
    }

    function show(text, action, callback) {
        // (385, review) A plain message that comes while one with an action is
        // shown ("1 new episode" right after "<title> subscribed") keeps the action
        if (action || !_on) {
            actionText = action || ""
            actionCallback = action ? callback : null
        }
        var lines = _on ? _lines.slice() : []
        if (lines.indexOf(text) < 0) {
            lines.push(text)
        }
        while (lines.length > 3) {
            lines.shift()
        }
        _lines = lines
        label.text = lines.join("\n")
        _on = true
        opacity = 1
        hideTimer.interval = (actionText.length > 0 ? 8000 : 4000) + (lines.length - 1) * 1500
        hideTimer.restart()
    }

    width: parent.width - 2 * Theme.horizontalPageMargin
    x: Theme.horizontalPageMargin
    height: label.height + (actionLabel.visible ? actionLabel.height + Theme.paddingSmall : 0) + 2 * Theme.paddingMedium
    radius: Theme.paddingMedium
    color: Theme.rgba(Theme.highlightDimmerColor, 0.95)
    border.color: Theme.rgba(Theme.highlightColor, 0.4)
    border.width: 1
    opacity: 0
    visible: _on || opacity > 0
    Behavior on opacity { FadeAnimation { duration: 250 } }

    Label {
        id: label
        anchors { top: parent.top; topMargin: Theme.paddingMedium; horizontalCenter: parent.horizontalCenter }
        width: parent.width - 2 * Theme.paddingLarge
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.highlightColor
    }

    Label {
        id: actionLabel
        visible: banner.actionText.length > 0
        anchors { top: label.bottom; topMargin: Theme.paddingSmall; horizontalCenter: parent.horizontalCenter }
        text: banner.actionText
        font.pixelSize: Theme.fontSizeSmall
        font.bold: true
        color: Theme.primaryColor
    }

    MouseArea {
        anchors.fill: parent
        onClicked: {
            var callback = banner.actionCallback
            // The action row and a little above it; elsewhere the tap only hides
            var onAction = actionLabel.visible && mouse.y >= actionLabel.y - Theme.paddingLarge
            banner.hide()
            if (onAction && callback) {
                callback()
            }
        }
    }

    Timer {
        id: hideTimer
        interval: 4000
        onTriggered: banner.hide()
    }
}
