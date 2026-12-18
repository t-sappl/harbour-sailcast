// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// All bookmarks (47), newest first: image, episode, podcast, time and note.
// Tap plays the episode from there; menu: open the episode, edit the note,
// delete (countdown in the app window).
Page {
    id: page
    objectName: "bookmarksPage"

    property var bookmarkList: core.bookmarks(0)
    // (436) Bookmarks of one episode in the list ("Share all …" from two on)
    function countOf(episodeId) {
        var n = 0
        for (var i = 0; i < bookmarkList.length; i++) {
            if (bookmarkList[i].episodeId === episodeId) {
                n++
            }
        }
        return n
    }

    Connections {
        target: core
        onBookmarksChanged: page.bookmarkList = core.bookmarks(0)
    }

    SilicaListView {
        id: list
        // Opens at the top with the page header (66, 83): no current item
        // (ListView keeps item 0 in view while the header grows), and the
        // top is kept until the user moves the list
        currentIndex: -1
        property bool _keepTop: true
        onMovementStarted: _keepTop = false
        onContentHeightChanged: if (_keepTop) positionViewAtBeginning()
        onOriginYChanged: if (_keepTop) positionViewAtBeginning()
        Component.onCompleted: positionViewAtBeginning()
        anchors.fill: parent
        anchors.bottomMargin: appWindow.playerBarHeight
        anchors.rightMargin: appWindow.playerPanelWidth
        clip: true
        model: page.bookmarkList

        header: PageHeader {
            title: qsTr("Bookmarks")
        }

        delegate: ListItem {
            id: row
            onMenuOpenChanged: if (menuOpen) list._keepTop = false
            width: list.width
            contentHeight: Math.max(Theme.itemSizeLarge, textColumn.height + 2 * Theme.paddingMedium)
            onClicked: appWindow.player.playFrom(modelData.episodeId, modelData.position, false)

            menu: Component {
                ContextMenu {
                    MenuItem {
                        text: qsTr("Open episode")
                        onClicked: pageStack.push(Qt.resolvedUrl("EpisodePage.qml"), { episodeId: modelData.episodeId })
                    }
                    MenuItem {
                        text: qsTr("Rename / note")
                        onClicked: appWindow.editBookmark(modelData)
                    }
                    // (436, Thomas 14 Dec) As text: the place, its note and the link
                    // from there (only the text for a private feed)
                    MenuItem {
                        text: qsTr("Share …")
                        onClicked: appWindow.shareBookmark(modelData.bookmarkId)
                    }
                    MenuItem {
                        visible: page.countOf(modelData.episodeId) > 1
                        text: qsTr("Share all bookmarks of the episode …")
                        onClicked: appWindow.shareEpisodeBookmarks(modelData.episodeId)
                    }
                    MenuItem {
                        text: qsTr("Delete bookmark")
                        onClicked: appWindow.remorseDeleteBookmark(modelData.bookmarkId)
                    }
                }
            }

            CoverImage {
                id: cover
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.itemSizeMedium
                height: width
                source: modelData.imageUrl
                fallbackText: modelData.podcastTitle
            }

            Column {
                id: textColumn
                anchors {
                    left: cover.right
                    leftMargin: Theme.paddingMedium
                    right: parent.right
                    rightMargin: Theme.horizontalPageMargin
                    verticalCenter: parent.verticalCenter
                }
                // Same order in every row (73: named and unnamed bookmarks
                // used to look different): bookmark and time, episode,
                // podcast, note
                // (255) The bookmark ribbon instead of the star
                Row {
                    width: parent.width
                    spacing: Theme.paddingSmall
                    BookmarkIcon {
                        id: bookmarkMarkIcon
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.iconSizeExtraSmall * 0.8
                        filled: true
                        color: Theme.highlightColor
                    }
                    Label {
                        width: parent.width - bookmarkMarkIcon.width - parent.spacing
                        // (191) Unnamed: only the time ("Bookmark · …" repeated)
                        text: (modelData.title.length > 0 ? modelData.title + " · " : "")
                              + TimeFormat.clock(modelData.position)
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                    }
                }
                Label {
                    width: parent.width
                    text: modelData.episodeTitle
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontSizeSmall
                    color: row.highlighted ? Theme.highlightColor : Theme.primaryColor
                }
                Label {
                    width: parent.width
                    text: modelData.podcastTitle
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                }
                Label {
                    visible: modelData.note.length > 0
                    width: parent.width
                    text: modelData.note
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                }
            }
        }

        ViewPlaceholder {
            enabled: page.bookmarkList.length === 0
            text: qsTr("No bookmarks")
            hintText: qsTr("Set one with the bookmark button on the episode page")
        }

        VerticalScrollDecorator {}
    }
}
