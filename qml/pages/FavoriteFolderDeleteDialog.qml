// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (457, 458) Delete a folder for saved items. The episodes in it stay saved (favorites and bookmarks): they go back
// to the folder of their podcast.
Dialog {
    readonly property bool hidesPlayerBar: true
    id: dialog
    objectName: "favoriteFolderDeleteDialog"

    property int folderId: 0
    property string folderName: ""
    property int count: 0

    onAccepted: core.deleteFavoriteFolder(folderId)

    Column {
        width: parent.width
        spacing: Theme.paddingLarge
        DialogHeader {
            title: qsTr("Delete folder %1?").arg(dialog.folderName)
            acceptText: qsTr("Delete")
        }
        Label {
            x: Theme.horizontalPageMargin
            width: parent.width - 2 * Theme.horizontalPageMargin
            wrapMode: Text.Wrap
            color: Theme.highlightColor
            text: dialog.count > 0
                  ? qsTr("The %n episodes in it stay saved and go back to the folder of their podcast.", "", dialog.count)
                  : qsTr("The folder is empty.")
        }
    }
}
