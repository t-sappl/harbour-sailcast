// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (457, 458, 459) "Manage folders" of the page Saved: the own folders (create, rename, order,
// delete) and, to look at, the folders of the Podcasts page that saved episodes sit in by default
// (they are managed on the Podcasts page).
Page {
    readonly property bool hidesPlayerBar: true
    id: page
    objectName: "favoriteFoldersPage"

    property var folders: ownFolders()
    property int ownCount: 0
    // Own folders first, then the folders of the Podcasts page; firstOfKind starts a section
    function ownFolders() {
        var all = core.savedFolders(true, 2)
        var own = []
        var other = []
        for (var i = 0; i < all.length; i++) {
            if (all[i].key === "") {
                continue
            }
            (all[i].own ? own : other).push(all[i])
        }
        ownCount = own.length
        var list = own.concat(other)
        for (var j = 0; j < list.length; j++) {
            list[j].firstOfKind = (j === 0 || (j === own.length && other.length > 0))
        }
        return list
    }
    Connections {
        target: core
        onFavoritesChanged: page.folders = page.ownFolders()
        onSavedFoldersChanged: page.folders = page.ownFolders()
        onBookmarksChanged: page.folders = page.ownFolders()
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        clip: true
        model: page.folders

        header: Column {
            width: list.width
            PageHeader {
                title: qsTr("Manage folders")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Saved episodes (favorites and bookmarks) sit in the folder of their podcast. Move one with its menu, or make folders of your own here: they show on the page Saved only.")
            }
            Item { width: 1; height: Theme.paddingMedium }
            Label {
                visible: page.ownCount === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("No folders of your own yet – pull down to add one.")
            }
        }

        PullDownMenu {
            MenuItem {
                text: qsTr("New folder …")
                onClicked: {
                    var dialog = pageStack.push(Qt.resolvedUrl("FolderNameDialog.qml"), {
                        favoriteScope: true,
                        title: qsTr("New folder for saved items"),
                        info: qsTr("This folder is for saved items (favorites and bookmarks) alone; the Podcasts page does not show it. It stays on this phone and is part of the database backup.")
                    })
                    dialog.accepted.connect(function() { core.createFavoriteFolder(dialog.folderName) })
                }
            }
        }

        delegate: Column {
            width: list.width
            SectionHeader {
                visible: modelData.firstOfKind
                text: modelData.own ? qsTr("Your folders") : qsTr("Folders of the Podcasts page")
            }
            ListItem {
                id: row
                width: parent.width
                contentHeight: Theme.itemSizeMedium
                // The folders of the Podcasts page are managed there: no menu
                menu: modelData.own ? ownMenu : null
                Component {
                    id: ownMenu
                    ContextMenu {
                        MenuItem {
                            text: qsTr("Rename")
                            onClicked: appWindow.renameSavedFolder(parseInt(modelData.key.substring(2)), modelData.name)
                        }
                        MenuItem {
                            visible: index > 0
                            text: qsTr("Move up")
                            onClicked: core.moveFavoriteFolder(parseInt(modelData.key.substring(2)), -1)
                        }
                        MenuItem {
                            visible: index < page.ownCount - 1
                            text: qsTr("Move down")
                            onClicked: core.moveFavoriteFolder(parseInt(modelData.key.substring(2)), 1)
                        }
                        MenuItem {
                            text: qsTr("Delete")
                            onClicked: pageStack.push(Qt.resolvedUrl("FavoriteFolderDeleteDialog.qml"), {
                                folderId: parseInt(modelData.key.substring(2)),
                                folderName: modelData.name,
                                count: modelData.count
                            })
                        }
                    }
                }
                Column {
                    anchors {
                        left: parent.left
                        right: parent.right
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    Label {
                        width: parent.width
                        text: modelData.name
                        truncationMode: TruncationMode.Fade
                        color: row.highlighted ? Theme.highlightColor : Theme.primaryColor
                    }
                    Label {
                        width: parent.width
                        text: qsTr("%n episodes", "", modelData.count)
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: row.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                    }
                }
            }
        }

        VerticalScrollDecorator {}
    }
}
