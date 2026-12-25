// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// A small rounded label to tap (139, "Meine Interessen"): languages and
// keywords. "on" fills it with the highlight background.
Rectangle {
    id: chip
    property alias text: label.text
    property bool on: false
    property bool negative: false   // a "Nie" keyword: struck through
    signal clicked()
    // (477) Press and hold; only where holdable is set, else a long press is a tap as before
    property bool holdable: false
    signal held()

    // (425) Never wider than the row it lies in: a long keyword or label is cut at its end
    // (a fixed cap, not parent.width: a Row around the chip takes its width from the chip)
    width: Math.min(label.implicitWidth + 2 * Theme.paddingMedium, Screen.width - 2 * Theme.horizontalPageMargin)
    height: label.implicitHeight + Theme.paddingSmall * 2
    radius: height / 2
    color: mouse.pressed ? Theme.rgba(Theme.highlightBackgroundColor, 0.5)
                         : (on ? Theme.rgba(Theme.highlightBackgroundColor, 0.35) : "transparent")
    border.width: on ? 0 : 1
    border.color: Theme.rgba(Theme.primaryColor, 0.3)

    Label {
        id: label
        anchors.centerIn: parent
        width: Math.min(implicitWidth, chip.width - 2 * Theme.paddingMedium)
        truncationMode: TruncationMode.Fade
        font.pixelSize: Theme.fontSizeSmall
        font.strikeout: chip.negative
        color: chip.on || mouse.pressed ? Theme.highlightColor : Theme.primaryColor
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        onClicked: chip.clicked()
        onPressAndHold: {
            if (chip.holdable) {
                chip.held()
            } else {
                mouse.accepted = false
            }
        }
    }
}
