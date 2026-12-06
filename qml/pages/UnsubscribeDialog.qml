// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (366, forum 19 Nov) Unsubscribing a podcast that has downloads: they
// would be deleted without a word. This page says so and offers to keep
// them first ("Save in Music" of all its downloads: moved to the archive
// folder, or - when already there - only marked; they stay after
// unsubscribing). Back = nothing happens. The page is the confirmation - no
// countdown after it (appWindow.askUnsubscribe).
Page {
    id: page
    objectName: "unsubscribeDialog"
    readonly property bool hidesPlayerBar: true

    property string podcastTitle: ""
    property int count: 0
    property real bytes: 0
    // (368, Thomas 19 Nov) With "Downloads in Music" = archive folder most
    // files are already where they would be kept: no "move"
    property int inPlace: 0
    property string keepFolder: ""
    // (398) A move of its downloads runs: it stops
    property bool movingDownloads: false
    // (392) deletableDownloads(): what is deleted, by place (phone, Music
    // folder, Videos folder, memory card) and the entries on a card that is
    // not inserted (they stay on the card and are not in the first line)
    property var info: ({})
    readonly property int deleted: info.deleted !== undefined ? info.deleted : count
    readonly property int cardAway: info.cardAway || 0
    readonly property int onCard: info.onCard || 0
    // Files that "Keep" moves: not in place and not on a card
    readonly property int moving: Math.max(0, count - inPlace - onCard - cardAway)

    function sizeText(b) {
        return TimeFormat.size(b, qsTr("%1 MB"), qsTr("%1 GB"))
    }

    // "delete" or "keep"; the app window acts once the page is gone
    signal chosen(string choice)

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingLarge

            PageHeader {
                title: qsTr("Unsubscribe?")
                description: page.podcastTitle
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                visible: page.deleted > 0
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                // (392) Only what really is deleted
                text: qsTr("%n downloaded episodes (%1) will be deleted.", "", page.deleted)
                      .arg(page.sizeText(page.info.bytes !== undefined ? page.info.bytes : page.bytes))
            }

            // (392) Where they are: one line per place with files
            Column {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                visible: page.deleted > 0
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
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: modelData.t.arg(modelData.n).arg(page.sizeText(modelData.b))
                    }
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                visible: page.onCard > 0
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Files on the memory card are deleted in the background.")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                visible: page.cardAway > 0
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("The memory card is not inserted. Its %n files stay on the card; Sailcast only removes them from its list.", "", page.cardAway)
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Kept episodes stay and can be imported again later.")
            }
            Label {
                visible: page.movingDownloads
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("Moving its downloads will stop.")
            }

            ActionPill {
                x: Theme.horizontalPageMargin
                kind: "destructive"
                text: qsTr("Delete downloads and unsubscribe")
                onClicked: {
                    page.chosen("delete")
                    pageStack.pop()
                }
            }

            ActionPill {
                x: Theme.horizontalPageMargin
                kind: "secondary"
                text: qsTr("Keep downloads and unsubscribe")
                onClicked: {
                    page.chosen("keep")
                    pageStack.pop()
                }
            }

            Label {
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
        }
        VerticalScrollDecorator {}
    }
}
