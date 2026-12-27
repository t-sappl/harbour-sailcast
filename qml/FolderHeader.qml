// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (458) The header of a folder on the page Saved (favorites and bookmarks). (478) A tap folds the
// folder, press and hold opens its menu: add the folder's episodes to the playlist, a new folder, and for a folder
// for saved items alone rename / move / delete (a folder of the Podcasts page is renamed and
// deleted there).
ListItem {
    id: item

    property string folderKey: ""       // "p:<id>", "f:<id>", empty = no folder
    property string folderName: ""      // empty = no folder
    property int scope: 0               // 0 the favorites, 1 the bookmarks

    readonly property bool own: folderKey.indexOf("f:") === 0
    readonly property bool podcastFolder: folderKey.indexOf("p:") === 0

    // (478) Folded or not is kept by the list (closedFolders)
    property bool closed: false
    property int count: 0
    signal toggled()
    property bool menuEnabled: true     // (490) no menu in a selection

    contentHeight: Theme.itemSizeExtraSmall
    onClicked: toggled()

    // The folders for saved items alone, in their order (index of this one, count of the episodes)
    function ownFolders() {
        var all = core.savedFolders(true, 2)
        var own = []
        for (var i = 0; i < all.length; i++) {
            if (all[i].own) {
                own.push(all[i])
            }
        }
        return own
    }

    Label {
        anchors {
            left: parent.left
            right: parent.right
            leftMargin: Theme.horizontalPageMargin
            rightMargin: Theme.horizontalPageMargin
            verticalCenter: parent.verticalCenter
        }
        horizontalAlignment: Text.AlignRight
        truncationMode: TruncationMode.Fade
        text: (item.closed ? "▸ " : "▾ ") + (item.folderKey === "" ? qsTr("No folder") : item.folderName)
              + (item.count > 0 ? " · " + item.count : "")
        font.pixelSize: Theme.fontSizeSmall
        color: item.highlighted ? Theme.primaryColor : Theme.highlightColor
    }

    menu: menuEnabled ? folderMenu : null

    property Component folderMenu: Component {
        ContextMenu {
            property int notQueued: core.folderNotQueued(item.folderKey === "" ? "none" : item.folderKey, item.scope)
            property var ownList: item.own ? item.ownFolders() : []
            property int ownIndex: {
                for (var i = 0; i < ownList.length; i++) {
                    if (ownList[i].key === item.folderKey) {
                        return i
                    }
                }
                return -1
            }
            MenuItem {
                visible: notQueued > 0
                text: qsTr("Add all to playlist")
                onClicked: appWindow.addFolderToPlaylist(item.folderKey === "" ? "none" : item.folderKey, item.scope, notQueued)
            }
            MenuItem {
                text: qsTr("New folder …")
                onClicked: appWindow.newSavedFolder()
            }
            MenuItem {
                text: qsTr("Export …")
                onClicked: pageStack.push(Qt.resolvedUrl("pages/SavedExportPage.qml"),
                                          { folderKey: item.folderKey === "" ? "none" : item.folderKey })
            }
            MenuItem {
                visible: item.own
                text: qsTr("Rename")
                onClicked: appWindow.renameSavedFolder(parseInt(item.folderKey.substring(2)), item.folderName)
            }
            MenuItem {
                visible: item.own && ownIndex > 0
                text: qsTr("Move up")
                onClicked: core.moveFavoriteFolder(parseInt(item.folderKey.substring(2)), -1)
            }
            MenuItem {
                visible: item.own && ownIndex >= 0 && ownIndex < ownList.length - 1
                text: qsTr("Move down")
                onClicked: core.moveFavoriteFolder(parseInt(item.folderKey.substring(2)), 1)
            }
            MenuItem {
                visible: item.own
                text: qsTr("Delete")
                onClicked: pageStack.push(Qt.resolvedUrl("pages/FavoriteFolderDeleteDialog.qml"), {
                    folderId: parseInt(item.folderKey.substring(2)),
                    folderName: item.folderName,
                    count: ownIndex >= 0 ? ownList[ownIndex].count : 0
                })
            }
            MenuLabel {
                visible: item.podcastFolder
                text: qsTr("Rename or delete this folder on the Podcasts page")
            }
        }
    }
}
