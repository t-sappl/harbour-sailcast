// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (398) Confirmation of "Move downloads" for one podcast (texts decided 25
// Nov, TODO "Downloads verschieben" 15): route and size, one safety line for
// a copy, the warnings (space, over 4 GB, playing ones). Accept starts the
// job (core.startMove); the move goes on when the page is left.
Dialog {
    id: dialog
    objectName: "moveConfirmDialog"
    readonly property bool hidesPlayerBar: true

    property int podcastId: 0
    readonly property var info: core.moveInfo(podcastId)
    readonly property int count: info.count || 0
    readonly property bool copy: info.copy === true

    function size(b) {
        return TimeFormat.size(b || 0, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    function placeName(place) {
        return place === "card" ? qsTr("Memory card") + (dialog.info.cardName && place === dialog.info.target
                                                         ? " (" + dialog.info.cardName + ")" : "")
             : place === "music" ? qsTr("Music folder") : qsTr("Phone")
    }
    // "Phone → Memory card (SDCARD) · 1.4 GB (6.2 GB free)"
    readonly property string route: {
        // (401b) Within the card: "Earlier folder → Audio/Podcasts · 1.1 GB" (no free space: nothing is copied)
        if (info.withinCard === true) {
            return qsTr("Earlier folder") + " → " + (info.cardFolder || "") + " · " + size(info.bytes)
        }
        var from = []
        var sources = info.sources || []
        for (var i = 0; i < sources.length; i++) {
            from.push(placeName(sources[i]))
        }
        var text = from.join(", ") + " → " + placeName(info.target) + " · " + size(info.bytes)
        if (copy && (info.free || 0) >= 0) {
            text += " " + qsTr("(%1 free)").arg(size(info.free))
        }
        return text
    }
    readonly property bool enough: info.enough !== false

    canAccept: count > 0 && enough && (info.blocked || "") === ""
    onAccepted: appWindow.startMoveJob("move", [podcastId])

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            DialogHeader {
                title: qsTr("Move %n downloads?", "", dialog.count)
                acceptText: qsTr("Move")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: dialog.route
            }
            Label {
                visible: dialog.copy
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Each file is copied and checked before the old copy is removed.")
            }
            Label {
                visible: (dialog.info.cardRenames || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("The files are moved within the memory card, nothing is copied.")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Playing or downloading episodes are skipped. You can leave this page.")
            }
            // Warnings
            // (413) why "Move" is grey
            Label {
                readonly property string reason: {
                    var b = dialog.info.blocked || ""
                    if (b === "moving" || b === "otherMove") return qsTr("Another move is running.")
                    if (b === "downloading") return qsTr("Downloads are running – try again when they are finished.")
                    if (b === "cardMissing") return qsTr("The memory card is not available.")
                    if (b === "cardReadOnly") return qsTr("The memory card is read-only.")
                    if (b !== "") return qsTr("Moving is not possible right now.")
                    if (dialog.count <= 0) return qsTr("There is nothing to move.")
                    return ""
                }
                visible: reason !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.errorColor
                text: reason
            }
            Label {
                visible: !dialog.enough
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.errorColor
                text: (dialog.info.target === "card"
                       ? qsTr("Not enough space on the card: %1 needed, %2 free")
                       : qsTr("Not enough space on the phone: %1 needed, %2 free"))
                      .arg(dialog.size((dialog.info.copyBytes || 0) + (dialog.info.reserve || 0)))
                      .arg(dialog.size(dialog.info.free))
            }
            Label {
                visible: (dialog.info.tooBig || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("%n files are over 4 GB and stay where they are.", "", dialog.info.tooBig || 0)
            }
            Label {
                visible: (dialog.info.playing || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                // (401c, Thomas 27 Nov) The one in the player by name
                text: (dialog.info.playing === 1 && (dialog.info.playingTitle || "") !== "")
                      ? qsTr("\"%1\" is loaded in the player and cannot be moved right now.").arg(dialog.info.playingTitle)
                      : qsTr("%n playing or downloading stay where they are.", "", dialog.info.playing || 0)
            }
            Label {
                visible: (dialog.info.videosLeft || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Videos are not moved.")
            }
        }
        VerticalScrollDecorator {}
    }
}
