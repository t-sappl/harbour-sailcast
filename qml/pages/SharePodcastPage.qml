// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (434) "Share …" of one podcast, from the podcast page and the row menu of the
// Podcasts page: a web page, an OPML file or just the feed address.
// (436) Also of a folder (folderId > 0, from the folder's menu): its web page
// (only this folder, open) and an OPML file of its podcasts; feeds with a
// login or a key stay out. After saving the page shows the file with "Open in
// browser" and "Share …" (ExportResult); a file of the same name asks first
// (ExportFileDialog).
Page {
    // No player bar here (choice page)
    readonly property bool hidesPlayerBar: true
    id: page
    objectName: "sharePodcastPage"

    property int podcastId: 0
    property string podcastTitle: ""
    property int folderId: 0
    property string folderName: ""
    readonly property bool isFolder: folderId > 0
    property var podcast: isFolder ? ({}) : core.podcast(podcastId)
    readonly property var folderInfo: isFolder ? core.folderShareInfo(folderId) : ({})
    readonly property int folderPrivate: folderInfo.private || 0
    readonly property int folderShareable: (folderInfo.podcasts || 0) - folderPrivate
    readonly property bool isPrivate: isFolder ? folderShareable <= 0 : core.podcastIsPrivate(podcastId)
    property bool building: false
    // The file made last on this page
    property string resultPath: ""
    property string resultMime: "text/html"
    property string resultTitle: ""
    // (466) The files made earlier of this podcast or folder, still in Downloads. Not for a
    // private feed: an old file could carry its address
    property int filesRev: 0       // read again after every file made here
    readonly property var lastHtml: isPrivate || filesRev < 0 ? ({}) : core.lastExport(isFolder ? "folderHtml" : "podcastHtml", isFolder ? folderId : podcastId)
    readonly property var lastOpml: isPrivate || filesRev < 0 ? ({}) : core.lastExport(isFolder ? "folderOpml" : "podcastOpml", isFolder ? folderId : podcastId)
    function lastDetail(name, file) {
        return name + " · " + TimeFormat.dateTime(file.modified || 0, qsTr("today"), qsTr("yesterday"), "") + " · " + qsTr("in Downloads")
    }

    // Asks first when the file of today is already there, then calls go(replace)
    function withFile(kind, go) {
        var info = core.exportFileInfo(kind, page.isFolder ? page.folderId : page.podcastId)
        if (!info.exists) {
            go(false)
            return
        }
        var dialog = pageStack.push(Qt.resolvedUrl("ExportFileDialog.qml"), { info: info })
        dialog.accepted.connect(function() { go(dialog.replace) })
    }

    function makeWebsite() {
        page.withFile(page.isFolder ? "folderHtml" : "podcastHtml", function(replace) {
            page.building = page.isFolder ? core.startHtmlExportFolder(page.folderId, replace, langBox.lang)
                                          : core.startHtmlExportPodcast(page.podcastId, replace, langBox.lang)
        })
    }

    function makeOpml() {
        page.withFile(page.isFolder ? "folderOpml" : "podcastOpml", function(replace) {
            var path = page.isFolder ? core.exportFolderOpml(page.folderId, replace)
                                     : core.exportPodcastOpml(page.podcastId, replace)
            if (path.length > 0) {
                page.resultMime = "text/x-opml"
                page.resultTitle = qsTr("Share as OPML")
                page.resultPath = path
                page.filesRev++
            }
        })
    }

    Connections {
        target: core
        onHtmlExportFinished: {
            if (!page.building) {
                return
            }
            page.building = false
            if (path.length > 0) {
                page.resultMime = "text/html"
                page.resultTitle = qsTr("Share as web page")
                page.resultPath = path
                page.filesRev++
            }
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Share")
                description: page.isFolder ? page.folderName : page.podcastTitle
            }

            // (446) As text: title, web page and feed address for mail and
            // messages (a folder: titles and web pages); started from the app
            // window after this page has closed, like the episode link
            BackgroundItem {
                id: textRow
                width: parent.width
                height: Math.max(Theme.itemSizeMedium, textRowCol.height + 2 * Theme.paddingMedium)
                enabled: !page.isPrivate
                opacity: enabled ? 1.0 : 0.4
                onClicked: {
                    var lang = langBox.lang      // before the page goes
                    pageStack.pop()
                    if (page.isFolder) {
                        appWindow.shareFolderText(page.folderId, lang)
                    } else {
                        appWindow.sharePodcastText(page.podcastId, lang)
                    }
                }
                Column {
                    id: textRowCol
                    anchors {
                        left: parent.left
                        right: parent.right
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    Label {
                        width: parent.width
                        text: qsTr("Share as text")
                        color: textRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                    }
                    Label {
                        width: parent.width
                        text: page.isPrivate ? (page.isFolder ? qsTr("Not possible: only feeds with a login or a personal link")
                                                              : qsTr("Not possible: the feed has a login or a personal link"))
                                             : page.isFolder ? qsTr("The podcasts of this folder with their web pages, for a message or an e-mail")
                                                             : qsTr("Name, web page and feed address, for a message or an e-mail")
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                    }
                }
            }

            BackgroundItem {
                id: websiteRow
                width: parent.width
                // (437) grows with a wrapped second line
                height: Math.max(Theme.itemSizeMedium, websiteRowCol.height + 2 * Theme.paddingMedium)
                enabled: !page.isPrivate && !page.building
                opacity: enabled ? 1.0 : 0.4
                onClicked: page.makeWebsite()
                Column {
                    id: websiteRowCol
                    anchors {
                        left: parent.left
                        right: parent.right
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    Label {
                        width: parent.width
                        text: qsTr("Share as web page")
                        color: websiteRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                    }
                    Label {
                        width: parent.width
                        text: page.building ? qsTr("Making the page …")
                                            : page.isFolder
                                              ? (page.isPrivate ? qsTr("Not possible: only feeds with a login or a personal link")
                                                                : qsTr("A web page with the podcasts of this folder, their latest episodes and links"))
                                              : (page.isPrivate ? qsTr("Not possible: the feed has a login or a personal link")
                                                                : qsTr("A web page with the description, the latest episodes and links"))
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                    }
                }
            }

            BackgroundItem {
                id: opmlRow
                width: parent.width
                // (437) grows with a wrapped second line
                height: Math.max(Theme.itemSizeMedium, opmlRowCol.height + 2 * Theme.paddingMedium)
                // (436, review) Not for a private feed either: the file would carry its key
                enabled: !page.isPrivate
                opacity: enabled ? 1.0 : 0.4
                onClicked: page.makeOpml()
                Column {
                    id: opmlRowCol
                    anchors {
                        left: parent.left
                        right: parent.right
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    Label {
                        width: parent.width
                        text: qsTr("Share as OPML")
                        color: opmlRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                    }
                    Label {
                        width: parent.width
                        text: page.isPrivate && !page.isFolder ? qsTr("Not possible: the feed has a login or a personal link")
                                                               : qsTr("A file that almost every podcast app can import")
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                    }
                }
            }

            // (436) A folder: feeds with a login or a key are left out of both
            Label {
                visible: page.isFolder && page.folderPrivate > 0 && !page.isPrivate
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("%n private feeds (with a password or a personal link) are left out.", "", page.folderPrivate)
            }

            BackgroundItem {
                id: copyRow
                visible: !page.isFolder
                width: parent.width
                height: Theme.itemSizeMedium
                onClicked: {
                    Clipboard.text = core.maskUrl(page.podcast.url || "")
                    appWindow.showMessage(qsTr("Feed address copied"))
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
                        text: qsTr("Copy feed address")
                        color: copyRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                    }
                    Label {
                        width: parent.width
                        text: core.maskUrl(page.podcast.url || "")
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                    }
                }
            }

            // (454) Settings of the three ways above: the language of the text and of the
            // web page (the OPML file has none)
            Separator {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                color: Theme.highlightColor
                horizontalAlignment: Qt.AlignHCenter
            }

            ExportLanguageBox {
                id: langBox
                enabled: !page.building
                hint: qsTr("Of the text and the web page")
            }

            Item { width: 1; height: Theme.paddingLarge; visible: page.resultPath.length > 0 }

            ExportResult {
                path: page.resultPath
                mimeType: page.resultMime
                shareTitle: page.resultTitle
            }

            // (466) The one of the kind just made is replaced by the result above
            SectionHeader {
                visible: lastHtmlResult.visible || lastOpmlResult.visible
                text: qsTr("Last file")
            }
            ExportResult {
                id: lastHtmlResult
                visible: path.length > 0 && !(page.resultPath.length > 0 && page.resultMime === mimeType)
                earlier: true
                path: page.lastHtml.path || ""
                detail: page.lastDetail(qsTr("Web page"), page.lastHtml)
                shareTitle: qsTr("Share as web page")
            }
            Item { visible: lastHtmlResult.visible && lastOpmlResult.visible; width: 1; height: Theme.paddingLarge }
            ExportResult {
                id: lastOpmlResult
                visible: path.length > 0 && !(page.resultPath.length > 0 && page.resultMime === mimeType)
                earlier: true
                mimeType: "text/x-opml"
                path: page.lastOpml.path || ""
                detail: page.lastDetail(qsTr("OPML file"), page.lastOpml)
                shareTitle: qsTr("Share as OPML")
            }
        }
        VerticalScrollDecorator {}
    }
}
