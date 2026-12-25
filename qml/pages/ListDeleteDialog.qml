// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (475) Delete a list: its episodes go to the playlist or only leave the list; downloads stay.
Dialog {
    readonly property bool hidesPlayerBar: true
    id: dialog
    objectName: "listDeleteDialog"

    property int listId: 0
    property string listName: ""
    property int count: 0

    onAccepted: core.deleteList(listId, count > 0 && toPlaylist.checked)

    Column {
        width: parent.width
        spacing: Theme.paddingLarge
        DialogHeader {
            title: qsTr("Delete list %1?").arg(dialog.listName)
            acceptText: qsTr("Delete")
        }
        TextSwitch {
            id: toPlaylist
            visible: dialog.count > 0
            checked: true
            text: qsTr("Move the %n episodes to the playlist", "", dialog.count)
            description: qsTr("Switched off, they only leave the list. Downloads stay either way.")
        }
        Label {
            visible: dialog.count === 0
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * Theme.horizontalPageMargin
            wrapMode: Text.Wrap
            color: Theme.highlightColor
            text: qsTr("The list is empty.")
        }
    }
}
