// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (457, 458) Move a saved episode (favorite and bookmarks) to a folder: "like the podcast" (default), the folders of the
// Podcasts page, the folders for saved items alone, and "New folder …". A tap chooses
// and closes the page. No player bar here (choice page, see FolderChoicePage).
Page {
    readonly property bool hidesPlayerBar: true
    id: page
    objectName: "favoriteFolderChoicePage"

    property int episodeId: 0
    property string episodeTitle: ""
    // (490) Several episodes (selection on the page Saved); the page that asked moves them
    // when chosen() comes
    property var episodeIds: []
    signal chosen(string key)
    readonly property bool several: episodeIds.length > 0
    // The page closes when it is shown again after the name dialog ("New folder …")
    property bool closeWhenBack: false
    property string current: several ? "" : core.savedFolderOverridden(episodeId) ? core.savedFolderKey(episodeId) : "default"

    onStatusChanged: {
        if (status === PageStatus.Active && closeWhenBack) {
            pageStack.pop()
        }
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        clip: true

        header: PageHeader {
            title: qsTr("Move to folder")
            description: page.several ? qsTr("%n episodes", "", page.episodeIds.length) : page.episodeTitle
        }

        // "default", the folders of the Podcasts page, the own ones, last "New folder …"
        model: {
            var rows = [{ key: "default", name: qsTr("Like the podcast (default)"),
                          hint: qsTr("In the folder of its podcast, if it has one") }]
            var all = core.savedFolders(true, 2)
            for (var i = 0; i < all.length; i++) {
                rows.push({ key: all[i].key, name: all[i].name,
                            hint: all[i].own ? qsTr("Folder for saved items") : qsTr("Folder of the Podcasts page") })
            }
            rows.push({ key: "new", name: qsTr("New folder …"), hint: "" })
            return rows
        }

        delegate: BackgroundItem {
            id: row
            width: list.width
            height: modelData.hint.length > 0 ? Theme.itemSizeMedium : Theme.itemSizeSmall
            readonly property bool isCurrent: modelData.key === page.current
            highlighted: down || isCurrent
            onClicked: {
                if (modelData.key === "new") {
                    var dialog = pageStack.push(Qt.resolvedUrl("FolderNameDialog.qml"), {
                        favoriteScope: true,
                        title: qsTr("New folder for saved items"),
                        info: qsTr("This folder is for saved items (favorites and bookmarks) alone; the Podcasts page does not show it. It stays on this phone and is part of the database backup.")
                    })
                    var id = page.episodeId
                    dialog.accepted.connect(function() {
                        var folderId = core.createFavoriteFolder(dialog.folderName)
                        if (folderId > 0) {
                            if (page.several) {
                                page.chosen("f:" + folderId)
                            } else {
                                core.moveSaved(id, "f:" + folderId)
                            }
                        }
                        page.closeWhenBack = true      // cancelled: back to this page
                    })
                } else {
                    if (page.several) {
                        page.chosen(modelData.key)
                    } else {
                        core.moveSaved(page.episodeId, modelData.key)
                    }
                    pageStack.pop()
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
                    visible: modelData.hint.length > 0
                    width: parent.width
                    text: modelData.hint
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: row.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                }
            }
        }

        VerticalScrollDecorator {}
    }
}
