// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (480) "Unsubscribe?": the ways to stop on one page (366: what unsubscribing deletes is said
// before; 466: the ways side by side). "Unsubscribe" comes preselected from the podcast menu,
// "Keep it" from the podcast settings and "Not updated". One button below acts without a second
// question. A folder of the user (478) has only "Remove from Sailcast". Back = nothing happens.
Page {
    id: page
    objectName: "unsubscribeDialog"
    readonly property bool hidesPlayerBar: true

    property string podcastTitle: ""
    property int podcastId: 0
    // "unsubscribe", "keep" or "save"
    property string way: "unsubscribe"

    property int rev: 0
    Connections {
        target: core
        onDataSettled: page.rev++
    }
    readonly property var podcast: rev >= 0 ? core.podcast(podcastId) : ({})
    readonly property bool local: rev >= 0 && core.isLocalPodcast(podcastId)
    readonly property bool ended: podcast.archived === true
    readonly property int episodes: podcast.mediaCount || 0
    readonly property bool copying: core.archivingPodcastId !== 0
    // (392) What is deleted, by place; with the episode in the player, which is closed first
    readonly property var info: rev >= 0 ? core.deletableDownloads(podcastId, true) : ({})
    readonly property int count: info.count || 0
    readonly property int deleted: info.deleted || 0
    readonly property int cardAway: info.cardAway || 0
    readonly property int onCard: info.onCard || 0
    // (481) Kept episodes stay: said under "Unsubscribe"
    readonly property int kept: info.kept || 0
    readonly property int keptCard: info.keptCard || 0
    // (368) Already where "Keep" would put them: no move
    readonly property int inPlace: info.inPlace || 0
    readonly property string keepFolder: info.folder || ""
    // Files that "Keep" moves: not in place and not on a card
    readonly property int moving: Math.max(0, count - inPlace - onCard - cardAway)
    // (445) (466) Its favorites and bookmarks go with it
    readonly property int favorites: rev >= 0 ? core.favoriteCountOf(podcastId) : 0
    readonly property int bookmarks: rev >= 0 ? core.bookmarkCountOf(podcastId) : 0
    // (398) A move of its downloads runs: it stops
    readonly property bool movingDownloads: rev >= 0 && core.podcastMoving(podcastId)
    readonly property bool unsubscribing: local || way === "unsubscribe"
    // Where the detail lines start: below the text of the switches
    readonly property real indent: local ? Theme.horizontalPageMargin
                                         : Theme.horizontalPageMargin - Theme.paddingLarge + Theme.itemSizeExtraSmall

    onCopyingChanged: {
        if (copying && way === "save") {
            way = "keep"
        }
    }

    function sizeText(b) {
        return TimeFormat.size(b, qsTr("%1 MB"), qsTr("%1 GB"))
    }

    // choice: "delete" or "keep" (the downloads)
    function unsubscribe(choice) {
        var inPlayer = core.podcastInPlayer(podcastId)
        if (!inPlayer && count === 0 && favorites === 0 && bookmarks === 0) {
            appWindow.askUnsubscribe(podcastId, podcastTitle)    // nothing to lose: the countdown
            pageStack.pop()
            return
        }
        // With the episode in the player the app window asks to close it, on top of this page
        appWindow.unsubscribeChosen(podcastId, choice === "keep")
        if (!inPlayer) {
            pageStack.pop()
        }
    }

    // "Keep it, no new episodes" or "Keep it and save all episodes"
    function keep() {
        appWindow.cancelUnsubscribeCountdown(podcastId)
        if (way === "save") {
            // Size, folder and mobile data are said there; accepted, both pages go
            var id = podcastId
            var endAfter = !ended
            var dialog = pageStack.push(Qt.resolvedUrl("ArchiveDialog.qml"),
                                        { podcast: podcast, acceptDestination: pageStack.previousPage(page),
                                          acceptDestinationAction: PageStackAction.Pop })
            dialog.accepted.connect(function() { core.archivePodcast(id, endAfter) })
            return
        }
        if (!ended) {
            core.setArchived(podcastId, true)
            appWindow.showMessage(qsTr("%1: no new episodes any more").arg(podcastTitle))
        }
        pageStack.pop()
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: page.local ? qsTr("Remove from Sailcast?") : qsTr("Unsubscribe?")
                description: page.podcastTitle
            }

            TextSwitch {
                visible: !page.local
                automaticCheck: false
                checked: page.way === "unsubscribe"
                text: qsTr("Unsubscribe")
                description: qsTr("Removes the podcast with its episodes and listening state from Sailcast.")
                onClicked: page.way = "unsubscribe"
            }

            // What unsubscribing takes with it
            Column {
                x: page.indent
                width: parent.width - x - Theme.horizontalPageMargin
                spacing: Theme.paddingSmall

                Label {
                    width: parent.width
                    visible: page.deleted > 0
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    // (392) Only what really is deleted
                    text: qsTr("%n downloaded episodes (%1) will be deleted.", "", page.deleted)
                          .arg(page.sizeText(page.info.bytes || 0))
                }
                // (392) Where they are: one line per place with files
                Repeater {
                    model: [
                        { n: page.info.phoneCount || 0, b: page.info.phoneBytes || 0,
                          t: qsTr("On the phone: %1 (%2)") },
                        { n: page.info.musicCount || 0, b: page.info.musicBytes || 0,
                          t: qsTr("In the Music folder: %1 (%2)") },
                        { n: page.info.videosCount || 0, b: page.info.videosBytes || 0,
                          t: qsTr("In the Videos folder: %1 (%2)") },
                        { n: page.info.cardCount || 0, b: page.info.cardBytes || 0,
                          t: qsTr("On the memory card: %1 (%2)") }
                    ]
                    Label {
                        width: parent.width
                        visible: modelData.n > 0
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryHighlightColor
                        text: modelData.t.arg(modelData.n).arg(page.sizeText(modelData.b))
                    }
                }
                Label {
                    width: parent.width
                    visible: page.onCard > 0
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                    text: qsTr("Files on the memory card are deleted in the background.")
                }
                Label {
                    width: parent.width
                    visible: page.cardAway > 0
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                    text: qsTr("The memory card is not inserted. Its %n files stay on the card; Sailcast only removes them from its list.", "", page.cardAway)
                }
                Label {
                    width: parent.width
                    visible: page.kept > 0
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                    text: page.keptCard === page.kept
                          ? qsTr("%n kept episodes stay on the memory card and can be imported again later.", "", page.kept)
                          : page.keptCard === 0
                            ? qsTr("%n kept episodes stay on the phone and can be imported again later.", "", page.kept)
                            : qsTr("%n kept episodes stay and can be imported again later.", "", page.kept)
                }
                Label {
                    width: parent.width
                    visible: page.local
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.secondaryHighlightColor
                    text: qsTr("The files stay where they are. The listening progress is lost.")
                }
                Label {
                    width: parent.width
                    visible: page.favorites > 0
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("%n favorites will be lost.", "", page.favorites)
                }
                Label {
                    width: parent.width
                    visible: page.bookmarks > 0
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("%n bookmarks will be lost.", "", page.bookmarks)
                }
                Label {
                    width: parent.width
                    visible: page.movingDownloads
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.highlightColor
                    text: qsTr("Moving its downloads will stop.")
                }
            }

            Item { width: 1; height: Theme.paddingMedium }

            TextSwitch {
                visible: !page.local
                automaticCheck: false
                checked: page.way === "keep"
                text: qsTr("Keep it, no new episodes")
                description: (page.ended ? qsTr("This is how it is now.") + " " : "")
                             + qsTr("Episodes, downloads, bookmarks and listening state stay. Nothing is loaded by itself any more. Can be undone in the podcast settings (\"Podcast has ended\").")
                onClicked: page.way = "keep"
            }
            TextSwitch {
                visible: !page.local
                automaticCheck: false
                enabled: !page.copying && page.episodes > 0
                checked: page.way === "save"
                text: qsTr("Keep it and save all episodes")
                description: page.copying
                             ? qsTr("A podcast is being copied to the archive folder – wait until it is done")
                             : ((page.podcast.declaredBytes || 0) > 0
                                ? qsTr("Also loads all %n episodes (about %1) into the archive folder, in case the podcast disappears from the internet.", "", page.episodes)
                                  .arg(TimeFormat.size(page.podcast.declaredBytes, qsTr("%1 MB"), qsTr("%1 GB")))
                                : qsTr("Also loads all %n episodes into the archive folder, in case the podcast disappears from the internet.", "", page.episodes)) + " " + qsTr("Sailcast has to stay open until this is done.")
                onClicked: page.way = "save"
            }

            Item { width: 1; height: Theme.paddingLarge }

            ActionPill {
                visible: page.unsubscribing
                x: Theme.horizontalPageMargin
                kind: "destructive"
                filled: true
                text: page.count > 0 ? qsTr("Delete downloads and unsubscribe") : page.local ? qsTr("Remove from Sailcast") : qsTr("Unsubscribe")
                onClicked: page.unsubscribe("delete")
            }
            Item { width: 1; height: Theme.paddingLarge; visible: keepButton.visible }
            ActionPill {
                id: keepButton
                visible: page.unsubscribing && page.count > 0
                x: Theme.horizontalPageMargin
                kind: "secondary"
                text: qsTr("Keep downloads and unsubscribe")
                onClicked: page.unsubscribe("keep")
            }
            Item { width: 1; height: Theme.paddingLarge; visible: keepButton.visible }
            Label {
                visible: keepButton.visible
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: page.moving === 0
                      ? (page.onCard + page.cardAway > 0
                         ? (page.inPlace === 0
                            ? qsTr("Memory card files stay on the card.")
                            : qsTr("The files are already in %1 and stay there. Memory card files stay on the card.").arg(page.keepFolder))
                         : qsTr("The files are already in %1 and stay there.").arg(page.keepFolder))
                      : (page.onCard + page.cardAway > 0
                         ? qsTr("Phone files move to %1. Memory card files stay on the card.").arg(page.keepFolder)
                         // (412, review 368) Some files already there, the others move
                         : (page.inPlace > 0
                            ? qsTr("Files already in %1 stay there; the others are moved there.").arg(page.keepFolder)
                            : qsTr("The files are moved to %1.").arg(page.keepFolder)))
                      + ((page.info.videosCount || 0) > 0 ? " " + qsTr("Videos stay in the Videos folder.") : "")
            }

            ActionPill {
                visible: !page.unsubscribing
                x: Theme.horizontalPageMargin
                kind: "primary"
                text: page.way !== "keep" ? qsTr("Continue") : page.ended ? qsTr("Close") : qsTr("Keep podcast")
                onClicked: page.keep()
            }
        }
        VerticalScrollDecorator {}
    }
}
