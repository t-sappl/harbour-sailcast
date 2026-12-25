// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (453) The way back after "Empty the memory card" / "Change memory card": the podcasts (and the
// general place) that used the card go back to the card that is inserted now. All their normal
// downloads move, also those loaded after the card was emptied. "Not now" keeps the offer;
// "Don't bring them back" ends it. (465) The inserted card is taken over with "Move", also when
// another one was chosen before (formatted, replaced); the long explanation is folded.
Dialog {
    id: dialog
    objectName: "cardBackDialog"
    readonly property bool hidesPlayerBar: true

    property int rev: 0
    property bool details: false
    readonly property var info: dialog.rev >= 0 ? core.cardBackInfo() : ({})
    readonly property var blocked: info.blocked || []
    canAccept: info.canStart === true

    Connections {
        target: core
        onDataSettled: dialog.rev++
        onSettingsChanged: dialog.rev++
        onRemovableCardsChanged: dialog.rev++
        onMoveStatusChanged: dialog.rev++
    }

    onAccepted: appWindow.startMoveJob("back")

    function sizeText(bytes) {
        return TimeFormat.size(bytes, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    function reasonText(code) {
        return code === "otherMove" || code === "moving" ? qsTr("Another move is running")
             : code === "downloading" ? qsTr("Downloads are running – wait until they are finished")
             : code === "cardReadOnly" ? qsTr("The memory card is read-only")
             : code === "cardMissing" ? qsTr("The memory card is not inserted") : ""
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            DialogHeader {
                acceptText: qsTr("Move")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("Bring the downloads back to the memory card")
            }
            Item { width: 1; height: Theme.paddingLarge }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                text: (dialog.info.count || 0) > 0
                      ? qsTr("Downloads to move: %1 (%2) of %3 podcasts").arg(dialog.info.count || 0)
                            .arg(dialog.sizeText(dialog.info.bytes || 0)).arg(dialog.info.podcasts || 0)
                      : qsTr("No downloads to move: the places are set to the memory card again.")
            }
            Item { width: 1; height: Theme.paddingMedium }
            Label {
                visible: dialog.info.state === "ok"
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                text: qsTr("To the card %1 (%2 free)").arg(dialog.info.cardName || "")
                      .arg(dialog.sizeText(Math.max(0, dialog.info.cardFree || 0)))
            }
            Item { width: 1; height: Theme.paddingMedium }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: dialog.info.global === true ? qsTr("New downloads go to the memory card again, too.")
                                                  : qsTr("New downloads of these podcasts go to the memory card again, too.")
            }
            Label {
                visible: (dialog.info.leftOnOld || 0) > 0 && dialog.info.sameName !== true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("%n downloads on the previous card stay there.", "", dialog.info.leftOnOld || 0)
            }
            BackgroundItem {
                id: detailsRow
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: dialog.details = !dialog.details
                Label {
                    x: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: Theme.fontSizeSmall
                    color: detailsRow.highlighted ? Theme.highlightColor : Theme.secondaryHighlightColor
                    text: qsTr("Details") + "\u00a0" + (dialog.details ? "▴" : "▾")
                }
            }
            Label {
                visible: dialog.details
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("All their downloads move, also those loaded after the card was emptied. A place you set for one of them since then is set to the card again.")
                      + "\n\n" + qsTr("Kept files stay in the archive folder, videos in the Videos folder.")
            }
            Item { width: 1; height: Theme.paddingMedium }

            Label {
                visible: dialog.info.state === "notReady"
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("The memory card is not ready yet")
            }
            Label {
                visible: dialog.info.sameName === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("The inserted card has the same name as the previous one, which still has downloads. Decide about this card first.")
            }
            Item { visible: dialog.info.sameName === true; width: 1; height: Theme.paddingMedium }
            ActionPill {
                visible: dialog.info.sameName === true
                x: Theme.horizontalPageMargin
                text: qsTr("Decide about this card …")
                onClicked: appWindow.openNewCardDialog()
            }
            Repeater {
                model: dialog.blocked
                Label {
                    x: Theme.horizontalPageMargin
                    width: column.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.highlightColor
                    text: dialog.reasonText(modelData)
                }
            }
            Label {
                visible: dialog.info.enough === false
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("Not enough space on the card: %1 needed, %2 free")
                      .arg(dialog.sizeText(dialog.info.copyBytes || 0))
                      .arg(dialog.sizeText(Math.max(0, (dialog.info.free || 0) - (dialog.info.reserve || 0))))
            }

            Item { width: 1; height: Theme.paddingLarge }
            ActionPill {
                x: Theme.horizontalPageMargin
                kind: "secondary"
                subtle: true
                text: qsTr("Don't bring them back")
                onClicked: {
                    core.dropCardRestore()
                    dialog.reject()
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("The downloads stay where they are and this offer goes away; nothing is deleted.")
            }
        }

        VerticalScrollDecorator {}
    }
}
