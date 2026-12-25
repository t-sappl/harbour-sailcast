// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (451) "Move all downloads" (task on Settings -> Downloads and storage):
// one place for every download. Until now the way led through the setting
// "Download location", which opens the move dialog by itself - and left the
// podcasts with a place of their own where they were. Here: choose the place,
// say whether the podcasts with their own place follow, then the usual move
// dialog (MoveDownloadsDialog) shows what can be moved. The caller offers it
// once this dialog is accepted.
Dialog {
    id: dialog
    objectName: "moveAllDownloadsDialog"
    readonly property bool hidesPlayerBar: true      // (457) a dialog: no player bar

    // "phone", "music" or "card"
    property string place: core.locationOf(0)
    readonly property int ownCount: core.podcastsWithOwnLocation()
    readonly property bool moving: core.moveStatus.running === true
    // The card as a choice: one inserted, or chosen before
    readonly property bool cardShown: core.removableCards().length > 0 || core.cardChoice().used === true
                                      || core.locationOf(0) === "card"

    // (465) Another card than the chosen one is in (formatted, replaced): this choice takes it
    property int rev: 0
    Connections {
        target: core
        onRemovableCardsChanged: dialog.rev++
        onSettingsChanged: dialog.rev++
    }
    readonly property var card: rev >= 0 ? core.cardChoice() : ({})
    readonly property bool newCard: place === "card" && card.state === "other"

    readonly property bool sameName: newCard && card.sameName === true

    canAccept: !moving && !sameName

    onAccepted: {
        if ((newCard && !core.useNewCard()) || !core.setLocationForAll(place, ownSwitch.checked)) {
            appWindow.showMessage(qsTr("The place could not be changed – try again"))
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            DialogHeader {
                acceptText: qsTr("Continue")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("Bring all downloads to one place")
            }
            Item { width: 1; height: Theme.paddingMedium }

            ComboBox {
                label: qsTr("New place")
                currentIndex: dialog.place === "music" ? 1 : (dialog.place === "card" ? 2 : 0)
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Phone (hidden)")
                        onClicked: dialog.place = "phone"
                    }
                    MenuItem {
                        text: qsTr("Music folder")
                        onClicked: dialog.place = "music"
                    }
                    MenuItem {
                        visible: dialog.cardShown
                        text: qsTr("Memory card")
                        onClicked: dialog.place = "card"
                    }
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("This is also the place for new downloads. Next you see what can be moved and choose the podcasts.")
            }

            // (451, review) The card is chosen but not there: new downloads would wait
            Label {
                visible: dialog.place === "card" && core.removableCards().length === 0
                         && core.cardChoice().state !== "ok"
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.highlightColor
                text: qsTr("The memory card is not inserted – nothing can be moved to it now, and new downloads wait.")
            }

            Label {
                visible: dialog.sameName
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("The inserted card has the same name as the previous one, which still has downloads. Decide about this card first.")
            }
            Item { visible: dialog.sameName; width: 1; height: Theme.paddingMedium }
            ActionPill {
                visible: dialog.sameName
                x: Theme.horizontalPageMargin
                text: qsTr("Decide about this card …")
                onClicked: appWindow.openNewCardDialog()
            }
            Label {
                visible: dialog.newCard && !dialog.sameName
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("The inserted card %1 will be used for the downloads.").arg(dialog.card.newName || "")
                      + ((dialog.card.chosenEntries || 0) > 0
                         ? " " + qsTr("%n downloads on the previous card stay there.", "", dialog.card.chosenEntries) : "")
            }

            Item { visible: dialog.ownCount > 0; width: 1; height: Theme.paddingMedium }
            TextSwitch {
                id: ownSwitch
                visible: dialog.ownCount > 0
                checked: true
                text: qsTr("Podcasts with a place of their own (%1)").arg(dialog.ownCount)
                description: qsTr("Switched on, they follow this choice. Switched off, they stay where their settings say.")
            }

            Item { width: 1; height: Theme.paddingMedium }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Kept files, ended podcasts and the episode in the player stay where they are.")
            }

            Item { visible: dialog.moving; width: 1; height: Theme.paddingMedium }
            Label {
                visible: dialog.moving
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("Not while downloads are being moved")
            }
        }

        VerticalScrollDecorator {}
    }
}
