// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import harbour.sailcast 1.0

// One folder on the Podcasts page (45, after the favourite groups of
// Sailwave): a right-aligned header (chevron, name, ⏸ for manual update,
// unplayed count) that collapses/expands the folder (stored as
// "ui.folderCollapsed.<id>"), then its podcasts as a 3-column grid or as
// list rows. Folder 0 is "Other podcasts" (podcasts without a folder);
// without any folder the header is hidden. Context menu on the header of a
// real folder: rename, move up/down, include in "Update", mark all as
// played, delete (podcasts stay / with podcasts).
Column {
    id: section

    property int folderId: 0
    property string name: ""
    property bool manualUpdate: false
    property int unplayed: 0
    property int podcastCount: 0
    property bool showHeader: true
    // (254) false: nothing built (the "all podcasts" section while the
    // folders are shown)
    property bool active: true
    property bool gridMode: true
    property bool canMoveUp: false
    property bool canMoveDown: false
    // (256) The legend line under this header (the first open folder)
    property bool showLegend: false
    // (256) Folded or unfolded by a tap (the page scrolls an unfolded
    // folder near the bottom edge into view)
    signal folded(bool collapsed)

    property bool collapsed: showHeader && core.setting("ui.folderCollapsed." + folderId, "0") === "1"

    function toggle() {
        collapsed = !collapsed
        core.setSetting("ui.folderCollapsed." + folderId, collapsed ? "1" : "0")
        folded(collapsed)
    }

    width: parent ? parent.width : 0

    // First folder header: how folders work (52)
    function _hint() {
        if (showHeader && folderId > 0) {
            appWindow.showHint("folder", qsTr("Tap a folder name to fold it, press and hold for its options"), section)
        }
    }
    Component.onCompleted: _hint()
    onShowHeaderChanged: _hint()

    PodcastListModel {
        id: podcasts
        folderId: section.folderId
        // (246) In the order chosen on the Podcasts page
        sorted: true
    }

    ListItem {
        id: header
        visible: section.showHeader
        width: parent.width
        contentHeight: Math.max(Theme.itemSizeExtraSmall, folderName.height + 2 * Theme.paddingSmall)
        onClicked: section.toggle()
        menu: section.folderId > 0 ? folderMenu : null

        Row {
            id: headerRow
            // (480) What stands beside the name; the rest of the row is for it
            readonly property real besideName: chevron.width + spacing
                    + (freshMark.visible ? freshMark.width + spacing : 0)
                    + (manualMark.visible ? manualMark.width + spacing : 0)
                    + (failedCircle.visible ? failedCircle.width + spacing : 0)
                    + (countBadge.visible ? countBadge.width + spacing : 0)
            // (480) A wrapped name is narrower than its box: the marks left
            // of it move up to the text
            readonly property real slack: Math.max(0, folderName.width - folderName.contentWidth)
            anchors {
                right: parent.right
                rightMargin: Theme.horizontalPageMargin
                verticalCenter: parent.verticalCenter
            }
            spacing: Theme.paddingSmall

            // New episodes in this folder (70): the glowing ball, small and
            // dim, left of the folder name
            NewDot {
                id: freshMark
                visible: podcasts.freshCount > 0
                anchors.verticalCenter: parent.verticalCenter
                size: Theme.iconSizeSmall
                opacity: 0.8
                transform: Translate { x: headerRow.slack }
            }

            Image {
                id: chevron
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.iconSizeExtraSmall
                height: width
                sourceSize.width: width
                sourceSize.height: height
                source: "image://theme/icon-m-right?" + Theme.highlightColor
                rotation: section.collapsed ? 0 : 90
                transform: Translate { x: headerRow.slack }
                Behavior on rotation { NumberAnimation { duration: 150 } }
            }
            // (480) A long name goes on in a second line instead of being cut
            Label {
                id: folderName
                anchors.verticalCenter: parent.verticalCenter
                text: section.name
                color: header.highlighted ? Theme.primaryColor : Theme.highlightColor
                horizontalAlignment: Text.AlignRight
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                width: Math.min(implicitWidth, header.width - 2 * Theme.horizontalPageMargin - headerRow.besideName)
            }
            Label {
                id: manualMark
                visible: section.manualUpdate
                anchors.verticalCenter: parent.verticalCenter
                text: "⏸"
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
            }
            // (355, Thomas 18 Nov) A podcast in this folder could not be
            // updated: "!" in the error colour, also when unfolded
            Rectangle {
                id: failedCircle
                visible: podcasts.failedCount > 0 && !section.manualUpdate
                anchors.verticalCenter: parent.verticalCenter
                width: failedMark.height + Theme.paddingSmall / 2
                height: width
                radius: width / 2
                color: Theme.errorColor
                Label {
                    id: failedMark
                    anchors.centerIn: parent
                    text: "!"
                    font.pixelSize: Theme.fontSizeExtraSmall
                    font.bold: true
                    color: Theme.highlightDimmerColor
                }
            }
            Rectangle {
                id: countBadge
                visible: section.unplayed > 0
                anchors.verticalCenter: parent.verticalCenter
                height: countLabel.height + Theme.paddingSmall / 2
                width: Math.max(height, countLabel.width + Theme.paddingMedium)
                radius: height / 2
                color: "transparent"
                border.color: Theme.rgba(Theme.secondaryHighlightColor, 0.6)
                border.width: 1
                Label {
                    id: countLabel
                    anchors.centerIn: parent
                    text: section.unplayed > 9999 ? "9999+" : section.unplayed
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                }
            }
        }

        Component {
            id: folderMenu
            ContextMenu {
                // (329) From the pulley of the Podcasts page (only there while
                // there is no folder yet): name, then its podcasts
                MenuItem {
                    text: qsTr("New folder …")
                    onClicked: appWindow.newFolder()
                }
                MenuItem {
                    text: qsTr("Choose podcasts …")
                    onClicked: pageStack.push(Qt.resolvedUrl("pages/FolderPodcastsPage.qml"),
                                              { folderId: section.folderId, folderName: section.name })
                }
                MenuItem {
                    text: qsTr("Rename")
                    onClicked: appWindow.renameFolder(section.folderId, section.name)
                }
                MenuItem {
                    // (436, Thomas 14 Dec) Web page and OPML of this folder
                    visible: section.folderId > 0 && section.podcastCount > 0
                    text: qsTr("Share …")
                    onClicked: pageStack.push(Qt.resolvedUrl("pages/SharePodcastPage.qml"),
                                              { folderId: section.folderId, folderName: section.name })
                }
                MenuItem {
                    visible: section.canMoveUp
                    text: qsTr("Move up")
                    onClicked: core.moveFolder(section.folderId, -1)
                }
                MenuItem {
                    visible: section.canMoveDown
                    text: qsTr("Move down")
                    onClicked: core.moveFolder(section.folderId, 1)
                }
                MenuItem {
                    text: section.manualUpdate ? qsTr("Include in \"Update\"") : qsTr("Update only by hand")
                    onClicked: core.setFolderManualUpdate(section.folderId, !section.manualUpdate)
                }
                MenuItem {
                    visible: section.unplayed > 0
                    text: qsTr("Mark all in folder as played")
                    onClicked: appWindow.remorseMarkFolderPlayed(section.folderId, section.name)
                }
                MenuItem {
                    text: qsTr("Delete folder …")
                    // Dialog and countdown live in the app window (not in
                    // this menu); the dialog asks about the podcasts (50)
                    onClicked: appWindow.askDeleteFolder(section.folderId, section.name, section.podcastCount)
                }
            }
        }
    }

    // (256) The two explanations under the first open folder header
    // (Thomas 6 Nov: "seen once, understood"); which folder that is, the
    // page decides (showLegend)
    FolderLegend {
        visible: section.showHeader && section.showLegend && !section.collapsed && section.active
        height: visible ? implicitHeight : 0
        gridStyle: section.gridMode
    }

    // Grid: 3 covers per row in portrait; in landscape (54) as many as fit
    // with about the portrait tile size
    readonly property int gridColumns: Math.max(3, Math.round(width / (Math.min(Screen.width, Screen.height) / 3)))

    // A Flow (65, as Sailwave's tiles): an open context menu makes its tile
    // taller and the others move down
    Flow {
        visible: section.gridMode && !section.collapsed
        width: parent.width
        Repeater {
            model: section.active && section.gridMode && !section.collapsed ? podcasts : null
            PodcastTile {
                width: section.width / section.gridColumns
                contentHeight: width
                podcastId: model.podcastId
                title: model.title
                coverUrl: model.coverUrl
                unplayed: model.unplayed
                manualUpdate: model.manualUpdate || section.manualUpdate
                lastError: model.lastError
                fresh: model.fresh
                video: model.video === true
                local: model.local === true
                book: model.book === true
                away: model.away === true
                listenedSeconds: model.listenedSeconds
                totalSeconds: model.totalSeconds || 0
            }
        }
    }

    // List rows
    Column {
        visible: !section.gridMode && !section.collapsed
        width: parent.width
        Repeater {
            model: section.active && !section.gridMode && !section.collapsed ? podcasts : null
            PodcastRowItem {
                width: section.width
                podcastId: model.podcastId
                title: model.title
                coverUrl: model.coverUrl
                unplayed: model.unplayed
                started: model.started || 0
                episodeCount: model.episodeCount
                listenedSeconds: model.listenedSeconds
                downloadedCount: model.downloadedCount
                archived: model.archived
                manualUpdate: model.manualUpdate || section.manualUpdate
                lastError: model.lastError
                fresh: model.fresh
                video: model.video === true
                local: model.local === true
                book: model.book === true
                away: model.away === true
                totalSeconds: model.totalSeconds || 0
            }
        }
    }
}
