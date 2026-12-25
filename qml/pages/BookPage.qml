// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (478) An audiobook or a series of lectures: a folder of the user, its files in their order.
// "Continue" goes on where it was left; the files play one after the other.
Page {
    id: page
    objectName: "bookPage"

    property int podcastId: -1
    property var podcast: core.podcast(podcastId)
    property var book: ({})
    readonly property bool unreadable: podcast.away === true
    property bool _stale: false
    readonly property var player: appWindow.player
    readonly property bool playsHere: player.hasEpisode && player.podcastId === podcastId
    readonly property int fileCount: rows.count

    function lengthText(seconds) {
        return TimeFormat.length(seconds, qsTr("%1 h %2 min"), qsTr("%1 min"))
    }

    function refresh() {
        podcast = core.podcast(podcastId)
        var data = core.localBook(podcastId)
        var files = data.files || []
        var same = files.length === rows.count
        for (var i = 0; same && i < files.length; i++) {
            same = rows.get(i).episodeId === files[i].episodeId
        }
        if (!same) {
            rows.clear()
        }
        for (var j = 0; j < files.length; j++) {
            if (same) {
                rows.set(j, files[j])
            } else {
                rows.append(files[j])
            }
        }
        book = data
    }

    function refreshSoon() {
        if (status === PageStatus.Active || status === PageStatus.Activating) {
            refreshTimer.restart()
        } else {
            _stale = true
        }
    }

    // The folder is read again on request only ("Update", "Rescan folder")
    Component.onCompleted: {
        refresh()
        core.sortLocalBooks()
    }
    // Its files made episodes in the settings: the page of a podcast takes its place
    Timer {
        id: kindTimer
        interval: 50
        repeat: true
        onTriggered: {
            if (pageStack.busy) return
            stop()
            if (page.status === PageStatus.Active && !core.isLocalBook(page.podcastId)) {
                pageStack.replace(appWindow.podcastPage(page.podcastId), { podcastId: page.podcastId }, PageStackAction.Immediate)
            }
        }
    }
    onStatusChanged: {
        if (status === PageStatus.Active && !core.isLocalBook(podcastId)) {
            kindTimer.restart()
        }
        if (status === PageStatus.Active && _stale) {
            _stale = false
            refresh()
        }
    }

    Timer {
        id: refreshTimer
        interval: 100
        onTriggered: page.refresh()
    }
    Connections {
        target: core
        onDataSettled: page.refreshSoon()
        onEpisodeChanged: page.refreshSoon()
        onLocalBookScanned: if (podcastId === page.podcastId) page.refreshSoon()
    }
    Connections {
        target: page.player
        onEpisodeIdChanged: page.refreshSoon()
        onPlayingChanged: page.refreshSoon()
    }

    ListModel { id: rows }
    RemorsePopup { id: remorse }

    SilicaListView {
        id: list
        anchors.fill: parent
        anchors.bottomMargin: appWindow.playerBarHeight
        anchors.rightMargin: appWindow.playerPanelWidth
        clip: true
        model: rows

        PullDownMenu {
            MenuItem {
                text: qsTr("Remove from Sailcast")
                onClicked: appWindow.remorseUnsubscribe(page.podcastId, page.podcast.title || "")
            }
            MenuItem {
                text: qsTr("Settings of this book")
                onClicked: pageStack.push(Qt.resolvedUrl("BookSettingsPage.qml"),
                                          { podcastId: page.podcastId, podcastTitle: page.podcast.title || "" })
            }
            MenuItem {
                visible: (page.book.playedFiles || 0) > 0 || (page.book.currentPosition || 0) > 0
                text: qsTr("Start the book over")
                onClicked: remorse.execute(qsTr("Marking all files as unplayed"), function() {
                    if (page.playsHere) {
                        page.player.pause()
                        page.player.seek(0)
                    }
                    core.restartLocalBook(page.podcastId)
                })
            }
            MenuItem {
                visible: page.fileCount > 0 && page.book.current !== -1
                text: qsTr("Mark all as played")
                onClicked: appWindow.remorseMarkAllPlayed(page.podcastId, page.podcast.title || "")
            }
            MenuItem {
                text: qsTr("Rescan folder")
                onClicked: core.rescanLocal(page.podcastId)
            }
        }

        header: Column {
            width: list.width
            spacing: Theme.paddingMedium

            PageHeader {
                title: page.podcast.title || ""
                description: appWindow.localFolderText(page.podcast)
            }

            Item {
                width: parent.width
                height: Math.max(cover.height, facts.height)
                CoverImage {
                    id: cover
                    x: Theme.horizontalPageMargin
                    width: Theme.itemSizeHuge
                    height: width
                    source: page.podcast.coverUrl || ""
                    fallbackText: page.podcast.title || ""
                    opacity: page.unreadable ? 0.4 : 1.0
                    // (481) A tap shows the picture large, as on the episode page
                    MouseArea {
                        anchors.fill: parent
                        enabled: (page.podcast.coverUrl || "") !== ""
                        onClicked: if (!pageStack.busy) pageStack.push(Qt.resolvedUrl("CoverViewerPage.qml"), {
                            source: page.podcast.coverUrl || "",
                            fallbackText: page.podcast.title || ""
                        })
                    }
                    // (480) Opened without the card: once the folder is back, the picture is tried again
                    Connections {
                        target: page
                        onPodcastChanged: if (!page.unreadable) cover.retry()
                    }
                }
                Column {
                    id: facts
                    anchors {
                        left: cover.right
                        leftMargin: Theme.paddingLarge
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: cover.verticalCenter
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        color: Theme.highlightColor
                        text: qsTr("%n files", "", page.fileCount)
                              + ((page.book.seconds || 0) > 0 ? " \u00b7 " + page.lengthText(page.book.seconds) : "")
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.secondaryHighlightColor
                        text: page.fileCount > 0 && page.book.current === -1
                              ? qsTr("Finished")
                              : qsTr("%1 left").arg(page.lengthText(page.book.left || 0))
                    }
                    Item { width: 1; height: Theme.paddingSmall }
                    Rectangle {
                        width: parent.width
                        height: Math.max(2, Theme.paddingSmall / 2)
                        radius: height / 2
                        color: Theme.rgba(Theme.highlightColor, 0.2)
                        Rectangle {
                            readonly property real total: page.book.seconds || 0
                            width: total > 0 ? parent.width * Math.max(0, Math.min(1, 1 - (page.book.left || 0) / total)) : 0
                            height: parent.height
                            radius: height / 2
                            color: Theme.highlightColor
                        }
                    }
                }
            }

            Label {
                visible: page.unreadable
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.errorColor
                text: qsTr("The folder cannot be read at the moment (memory card out, or moved). Your progress stays.")
            }

            // (479) What "Continue" plays: the file, its place in the book and what is left of it
            BackgroundItem {
                id: goOn
                readonly property bool playing: page.playsHere && page.player.playing
                readonly property bool finished: page.fileCount > 0 && page.book.current === -1
                readonly property int fileIndex: {
                    var files = page.book.files || []
                    if (page.playsHere) {
                        for (var i = 0; i < files.length; i++) {
                            if (files[i].episodeId === page.player.episodeId) return i
                        }
                    }
                    return page.book.current >= 0 ? page.book.current : 0
                }
                readonly property var file: (page.book.files || [])[fileIndex] || ({})
                readonly property int at: page.playsHere ? page.player.position : finished ? 0 : (file.position || 0)
                readonly property int length: page.playsHere && page.player.duration > 0 ? page.player.duration : (file.duration || 0)
                visible: page.fileCount > 0
                enabled: !page.unreadable || page.playsHere
                opacity: enabled ? 1.0 : 0.4
                width: parent.width
                height: Math.max(goOnCircle.height, goOnText.height) + 2 * Theme.paddingMedium
                onClicked: {
                    if (playing) {
                        page.player.pause()
                    } else if (page.playsHere) {
                        page.player.playOrToggle(page.player.episodeId, false)
                    } else if (finished) {
                        // From the first file, so the progress starts over, too
                        var first = rows.get(0).episodeId
                        core.restartLocalBook(page.podcastId)
                        page.player.playFrom(first, 0, false)
                    } else {
                        page.player.playOrToggle(page.book.currentId, false)
                    }
                }

                Rectangle {
                    id: goOnCircle
                    x: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.itemSizeSmall
                    height: width
                    radius: width / 2
                    color: Theme.rgba(Theme.highlightColor, 0.15)
                    border.width: Math.max(1, Theme.paddingSmall / 4)
                    border.color: Theme.highlightColor
                    Image {
                        anchors.centerIn: parent
                        source: (goOn.playing ? "image://theme/icon-m-pause?" : "image://theme/icon-m-play?")
                                + (goOn.highlighted ? Theme.highlightColor : Theme.primaryColor)
                    }
                }
                Column {
                    id: goOnText
                    anchors {
                        left: goOnCircle.right
                        leftMargin: Theme.paddingLarge
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    Label {
                        width: parent.width
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: goOn.playing ? qsTr("Now playing")
                              : goOn.finished && !page.playsHere ? qsTr("Listen again")
                              : goOn.at > 0 || goOn.fileIndex > 0 ? qsTr("Continue listening")
                              : qsTr("Start")
                    }
                    Label {
                        width: parent.width
                        truncationMode: TruncationMode.Fade
                        color: goOn.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: goOn.file.title || ""
                    }
                    Label {
                        width: parent.width
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: goOn.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                        text: {
                            var parts = [qsTr("file %1 of %2").arg(goOn.fileIndex + 1).arg(page.fileCount)]
                            if (goOn.at > 0) {
                                parts.push(qsTr("at %1").arg(TimeFormat.clock(goOn.at)))
                                if (goOn.length > goOn.at) {
                                    parts.push(qsTr("%1 left").arg(TimeFormat.clock(goOn.length - goOn.at)))
                                }
                            } else if (goOn.length > 0) {
                                parts.push(TimeFormat.clock(goOn.length))
                            }
                            return parts.join(" \u00b7 ")
                        }
                    }
                }
            }
            Separator {
                visible: page.fileCount > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                color: Theme.highlightColor
                horizontalAlignment: Qt.AlignHCenter
            }
            Item { width: 1; height: Theme.paddingSmall }
        }

        delegate: ListItem {
            id: fileItem
            readonly property bool isCurrent: page.player.hasEpisode && page.player.episodeId === model.episodeId
            readonly property bool open: model.position > 0 && !model.played
            readonly property color lineColor: highlighted || isCurrent ? Theme.secondaryHighlightColor : Theme.secondaryColor
            contentHeight: Math.max(Theme.itemSizeSmall, lines.height + 2 * Theme.paddingMedium)
            opacity: model.missing ? 0.5 : 1.0
            onClicked: {
                if (model.missing) {
                    appWindow.showMessage(qsTr("This file is not in the folder any more"))
                } else {
                    page.player.playOrToggle(model.episodeId, false)
                }
            }

            menu: Component {
                ContextMenu {
                    MenuItem {
                        text: qsTr("Mark up to here as played")
                        onClicked: core.markPlayedUpTo(model.episodeId)
                    }
                    MenuItem {
                        visible: !model.played
                        text: qsTr("Mark as played")
                        onClicked: core.markPlayed(model.episodeId)
                    }
                    MenuItem {
                        visible: model.played || fileItem.open
                        text: qsTr("Mark as unplayed")
                        onClicked: core.markUnplayed(model.episodeId)
                    }
                    MenuItem {
                        visible: !model.missing
                        text: qsTr("Add to end of playlist")
                        onClicked: core.queueAddPlaced(model.episodeId, false)
                    }
                    MenuItem {
                        text: qsTr("Details")
                        onClicked: pageStack.push(Qt.resolvedUrl("EpisodePage.qml"), { episodeId: model.episodeId })
                    }
                }
            }

            Item {
                id: mark
                x: Theme.horizontalPageMargin
                width: Theme.itemSizeSmall      // (480) as the play circle above: the texts in one line
                height: parent.height
                Label {
                    visible: !model.played
                    anchors.centerIn: parent
                    font.pixelSize: Theme.fontSizeSmall
                    color: fileItem.isCurrent ? Theme.highlightColor : fileItem.lineColor
                    text: index + 1
                }
                Image {
                    visible: model.played
                    anchors.centerIn: parent
                    source: "image://theme/icon-s-accept?" + fileItem.lineColor
                }
            }
            Column {
                id: lines
                anchors {
                    left: mark.right
                    leftMargin: Theme.paddingLarge
                    right: parent.right
                    rightMargin: Theme.horizontalPageMargin
                    verticalCenter: parent.verticalCenter
                }
                Label {
                    width: parent.width
                    text: model.title
                    truncationMode: TruncationMode.Fade
                    color: fileItem.highlighted || fileItem.isCurrent ? Theme.highlightColor
                                                                      : (model.played ? Theme.secondaryColor : Theme.primaryColor)
                }
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: fileItem.lineColor
                    text: {
                        if (model.missing) {
                            return qsTr("not in the folder any more")
                        }
                        var length = model.duration > 0 ? TimeFormat.clock(model.duration) : ""
                        var at = fileItem.isCurrent ? page.player.positionMs / 1000 : (fileItem.open ? model.position : 0)
                        return at >= 1 && length !== "" ? qsTr("%1 of %2").arg(TimeFormat.clock(at)).arg(length) : length
                    }
                }
            }
        }

        ViewPlaceholder {
            enabled: rows.count === 0
            text: qsTr("No audio files")
        }
        VerticalScrollDecorator {}
    }
}
