// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import harbour.sailcast 1.0
import "../"

// (476) From which podcasts the rule of a list takes episodes: folders and single podcasts on
// one page, because one of them is enough. Nothing chosen = all podcasts. The page only hands
// the choice to the dialog of the rule (signal chosen), which saves it.
Page {
    id: page
    objectName: "listRuleSourcesPage"
    readonly property bool hidesPlayerBar: true

    property var podcasts: []       // ids
    property var folders: []        // ids, 0 = the podcasts without a folder
    // The sources of the rule were deleted: "All podcasts" is not lit before it is tapped
    property bool undecided: false
    signal chosen()

    readonly property var folderList: core.folders()
    // Chosen before the page opened: on top. The rows keep their places while it is open
    property var firstPodcasts: []
    Component.onCompleted: firstPodcasts = podcasts

    function toggled(ids, id) {
        var list = ids.slice(0)
        var i = list.indexOf(id)
        if (i >= 0) {
            list.splice(i, 1)
        } else {
            list.push(id)
        }
        return list
    }
    function choose(newPodcasts, newFolders) {
        podcasts = newPodcasts
        folders = newFolders
        undecided = false
        chosen()
    }

    PodcastListModel {
        id: podcastModel
        firstIds: page.firstPodcasts
        noBooks: true       // (482) lists are never filled from audiobooks
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        clip: true
        // Opens at the top (as PodcastChoiceDialog)
        currentIndex: -1
        property bool _keepTop: true
        onMovementStarted: _keepTop = false
        onContentHeightChanged: if (_keepTop) positionViewAtBeginning()
        onOriginYChanged: if (_keepTop) positionViewAtBeginning()
        Component.onCompleted: positionViewAtBeginning()
        model: podcastModel

        header: Column {
            width: list.width

            PageHeader { title: qsTr("Episodes from") }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Folders and podcasts together. A folder counts with every podcast in it, also with those you put there later.")
            }
            Item { width: 1; height: Theme.paddingMedium }
            Flow {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                Chip {
                    text: qsTr("All podcasts")
                    on: !page.undecided && page.podcasts.length === 0 && page.folders.length === 0
                    onClicked: page.choose([], [])
                }
            }
            Item { width: 1; height: Theme.paddingMedium }

            SectionHeader {
                visible: page.folderList.length > 0
                text: qsTr("Folders")
            }
            Repeater {
                model: page.folderList
                delegate: TextSwitch {
                    text: modelData.name
                    description: qsTr("%n podcasts", "", modelData.podcastCount)
                    checked: page.folders.indexOf(modelData.folderId) >= 0
                    automaticCheck: false
                    onClicked: page.choose(page.podcasts, page.toggled(page.folders, modelData.folderId))
                }
            }
            TextSwitch {
                visible: page.folderList.length > 0
                text: qsTr("Other podcasts")
                description: qsTr("Podcasts without a folder")
                checked: page.folders.indexOf(0) >= 0
                automaticCheck: false
                onClicked: page.choose(page.podcasts, page.toggled(page.folders, 0))
            }
            SectionHeader {
                visible: page.folderList.length > 0 && page.firstPodcasts.length === 0
                text: qsTr("Podcasts")
            }
        }

        section.property: page.firstPodcasts.length > 0 ? "first" : ""
        section.delegate: SectionHeader {
            text: section === "true" ? qsTr("Podcasts chosen so far") : qsTr("Podcasts")
        }

        delegate: TextSwitch {
            readonly property bool inFolder: page.folders.indexOf(model.folderId) >= 0
            width: list.width
            text: model.title
            description: model.archived ? qsTr("ended – brings no new episodes")
                                        : (inFolder ? qsTr("already in through its folder") : "")
            checked: page.podcasts.indexOf(model.podcastId) >= 0
            automaticCheck: false
            onClicked: page.choose(page.toggled(page.podcasts, model.podcastId), page.folders)
        }

        VerticalScrollDecorator {}
    }
}
