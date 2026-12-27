// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (475) Where an episode goes: the playlist, one of the own lists or a new one; an episode in
// one of them can also be taken out. A tap chooses and closes the page.
Page {
    readonly property bool hidesPlayerBar: true
    id: page
    objectName: "listChoicePage"

    property int episodeId: 0
    property string episodeTitle: ""
    // (490) Several episodes (selection in a list): where they are now; the page that asked
    // moves them when chosen() comes
    property var episodeIds: []
    property int fromList: -1
    signal chosen(int target)
    readonly property bool several: episodeIds.length > 0
    // -1 = in none
    property int current: several ? fromList : core.queueList(episodeId)
    // The page closes when it is shown again after the name dialog ("New list …")
    property bool closeWhenBack: false

    onStatusChanged: {
        if (status === PageStatus.Active && closeWhenBack) {
            pageStack.pop()
        }
    }

    function rows() {
        var rows = [{ key: "0", name: qsTr("Playlist"), hint: "" }]
        var all = core.lists()
        for (var i = 0; i < all.length; i++) {
            rows.push({ key: "" + all[i].listId, name: all[i].name,
                        hint: qsTr("%n episodes", "", all[i].count) })
        }
        rows.push({ key: "new", name: qsTr("New list …"), hint: "" })
        if (current >= 0 && !several) {
            rows.push({ key: "remove", name: current === 0 ? qsTr("Remove from playlist") : qsTr("Remove from list"),
                        hint: qsTr("A download stays") })
        }
        return rows
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        clip: true

        header: PageHeader {
            title: page.current >= 0 ? qsTr("Move to list") : qsTr("Add to list")
            description: page.several ? qsTr("%n episodes", "", page.episodeIds.length) : page.episodeTitle
        }

        model: page.rows()

        delegate: BackgroundItem {
            id: row
            width: list.width
            height: modelData.hint.length > 0 ? Theme.itemSizeMedium : Theme.itemSizeSmall
            readonly property bool isCurrent: modelData.key === "" + page.current
            highlighted: down || isCurrent
            onClicked: {
                if (modelData.key === "new") {
                    var dialog = pageStack.push(Qt.resolvedUrl("ListNameDialog.qml"))
                    dialog.accepted.connect(function() {
                        var listId = core.createList(dialog.listName)
                        if (listId > 0) {
                            if (page.several) {
                                page.chosen(listId)
                            } else {
                                core.moveToList(page.episodeId, listId)
                            }
                        }
                        page.closeWhenBack = true      // cancelled: back to this page
                    })
                    return
                }
                if (modelData.key === "remove") {
                    core.queueRemove(page.episodeId)
                } else if (!isCurrent) {
                    if (page.several) {
                        page.chosen(parseInt(modelData.key))
                    } else {
                        core.moveToList(page.episodeId, parseInt(modelData.key))
                    }
                }
                pageStack.pop()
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
