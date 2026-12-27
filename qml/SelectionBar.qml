// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (489) The bar below a list in the selection mode (SelectionState): what is marked, "Cancel"
// and the actions. Fixed below the list so they stay in reach while scrolling. (490) With a
// second action the buttons get the whole width, below what is marked.
Rectangle {
    id: bar

    property int count: 0
    property string info                // after "n selected", e.g. the size; empty = none
    property string actionText
    property bool actionEnabled: count > 0
    property bool destructive: false
    property string secondText          // empty = one action
    property bool secondEnabled: count > 0
    signal triggered()
    signal secondTriggered()
    signal cancelled()

    readonly property bool _stacked: secondText.length > 0

    // (425) The bar grows when its buttons wrap (French, largest font)
    height: !visible ? 0 : _stacked ? marked.height + buttons.height + 3 * Theme.paddingSmall
                                    : Math.max(Theme.itemSizeLarge, buttons.height + 2 * Theme.paddingSmall)
    color: Theme.rgba(Theme.highlightBackgroundColor, 0.2)
    z: 2

    Label {
        id: marked
        anchors {
            left: parent.left
            leftMargin: Theme.horizontalPageMargin
            right: bar._stacked ? parent.right : buttons.left
            rightMargin: bar._stacked ? Theme.horizontalPageMargin : Theme.paddingMedium
        }
        y: bar._stacked ? Theme.paddingSmall : (bar.height - height) / 2
        truncationMode: TruncationMode.Fade
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.highlightColor
        text: qsTr("%n selected", "", bar.count) + (bar.info.length > 0 ? " · " + bar.info : "")
    }
    // A Flow (ActionPill measures itself against it), filled from the right
    Flow {
        id: buttons
        anchors {
            right: parent.right
            rightMargin: Theme.horizontalPageMargin
        }
        y: bar._stacked ? marked.y + marked.height + Theme.paddingSmall : (bar.height - height) / 2
        width: bar._stacked ? parent.width - 2 * Theme.horizontalPageMargin : Math.round(parent.width * 0.5)
        layoutDirection: Qt.RightToLeft
        spacing: Theme.paddingMedium
        // From the right: the second action, the first, "Cancel" - read "Cancel, first, second"
        ActionPill {
            visible: bar._stacked
            enabled: bar.secondEnabled
            text: bar.secondText
            onClicked: bar.secondTriggered()
        }
        ActionPill {
            kind: bar.destructive ? "destructive" : "secondary"
            enabled: bar.actionEnabled
            text: bar.actionText
            onClicked: bar.triggered()
        }
        ActionPill {
            text: qsTr("Cancel")
            onClicked: bar.cancelled()
        }
    }
}
