// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (452) "Empty memory card" (task on Settings -> Downloads and storage): everything
// Sailcast keeps on a memory card comes to the phone, in one job - the normal
// downloads to the place chosen here, kept files into the archive folder (and stay
// kept), videos into the Videos folder, the files of ended podcasts like the
// others. The podcasts that used the card follow the general place afterwards; what
// was on the card is remembered (way back). The card is not touched when something
// is in the way: the reasons stand here and "Move" stays off.
Dialog {
    id: dialog
    objectName: "cardClearDialog"
    readonly property bool hidesPlayerBar: true

    // The place for what used the card (only a choice while the general place is the card)
    // (453) The card is forgotten afterwards; "Change memory card" always does (478, ChangeCardPage)
    property bool forget: false
    // (473) The way to "Move to a new phone": whoever changes the phone wants the opposite, everything
    // on the card. Off when the dialog was opened from there. The pages replace each other.
    property bool offerMovePhone: true
    property string place: core.locationOf(0) === "card" ? "music" : core.locationOf(0)
    readonly property bool placeFixed: core.locationOf(0) !== "card"
    readonly property var info: dialog.rev >= 0 ? core.cardClearInfo(dialog.place) : ({})
    readonly property var blocked: info.blocked || []

    canAccept: info.canStart === true

    // (452, review) Read again when something changes while the dialog is open
    property int rev: 0
    Connections {
        target: core
        onDataSettled: dialog.rev++
        onSettingsChanged: dialog.rev++
        onRemovableCardsChanged: dialog.rev++
        onMoveStatusChanged: dialog.rev++
    }

    // The reasons are told by startCardClear itself
    onAccepted: appWindow.startMoveJob("clear", dialog.place, dialog.forget)

    function sizeText(bytes) {
        return TimeFormat.size(bytes, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    function placeName(value) {
        return value === "phone" ? qsTr("Phone (hidden)") : qsTr("Music folder")
    }
    function reasonText(code) {
        return code === "otherMove" || code === "moving" ? qsTr("Another move is running")
             : code === "downloading" ? qsTr("Downloads are running – wait until they are finished")
             : code === "cardReadOnly" ? qsTr("The memory card is read-only – files cannot be taken off it")
             : code === "cardMissing" ? qsTr("No memory card with Sailcast files is inserted")
             : code === "cardOther" ? qsTr("A different memory card is inserted") : ""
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
                text: qsTr("Bring everything from the memory card to the phone")
            }
            // (475) A quiet question and a pill: the link in the accent color was not seen
            Label {
                visible: dialog.offerMovePhone
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                height: implicitHeight + Theme.paddingLarge     // (475) apart from the text above
                verticalAlignment: Text.AlignBottom
                text: qsTr("Changing the phone?")
            }
            ActionPill {
                visible: dialog.offerMovePhone
                x: Theme.horizontalPageMargin
                text: qsTr("Move to a new phone")
                onClicked: pageStack.replace(Qt.resolvedUrl("MovePhonePage.qml"))
            }
            Item { width: 1; height: Theme.paddingMedium }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                text: qsTr("Files on the card: %1 (%2)").arg(dialog.info.count || 0).arg(dialog.sizeText(dialog.info.bytes || 0))
            }
            Label {
                visible: (dialog.info.kept || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Kept files (%1) go to the archive folder and stay kept.").arg(dialog.info.kept || 0)
            }
            Label {
                visible: (dialog.info.videos || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: dialog.place === "music" ? qsTr("Videos (%1) go to the Videos folder.").arg(dialog.info.videos || 0)
                                               : qsTr("Videos (%1) go with the others.").arg(dialog.info.videos || 0)
            }
            Label {
                visible: (dialog.info.inPlace || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Files of other apps left where they lay (%1) are moved too; the other app does not find them there any more.").arg(dialog.info.inPlace || 0)
            }
            Label {
                visible: (dialog.info.ended || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Files of ended podcasts (%1) go with the others and stay protected.").arg(dialog.info.ended || 0)
            }

            Item { width: 1; height: Theme.paddingMedium }
            ComboBox {
                visible: !dialog.placeFixed
                label: qsTr("Place for the other downloads")
                currentIndex: dialog.place === "music" ? 1 : 0
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Phone (hidden)")
                        onClicked: dialog.place = "phone"
                    }
                    MenuItem {
                        text: qsTr("Music folder")
                        onClicked: dialog.place = "music"
                    }
                }
            }
            Label {
                visible: dialog.placeFixed
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                text: qsTr("Place for the other downloads: %1").arg(dialog.placeName(dialog.place))
            }
            Label {
                visible: (dialog.info.ownCard || 0) > 0 || dialog.info.globalCard === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: (dialog.info.globalCard === true ? qsTr("The general download place and the podcasts set to the memory card go to this place. ")
                                                       : qsTr("The podcasts set to the memory card go to this place. "))
                      + qsTr("Sailcast remembers what was on the card.")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Played episodes count their days for the clean-up anew from now on.")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Copying can take a while. Files of other apps and folders you made yourself stay on the card.")
            }

            TextSwitch {
                id: forgetSwitch
                text: qsTr("Forget the card afterwards")
                description: qsTr("For a card you format or replace: the next card you insert becomes the memory card for the downloads. Only when nothing is left on the card.")
                checked: dialog.forget
                automaticCheck: false
                onClicked: dialog.forget = !dialog.forget
            }

            // What is in the way (the card stays untouched)
            Item { width: 1; height: Theme.paddingMedium }
            Label {
                visible: dialog.info.archiveOnCard === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("The archive folder is on the memory card. Change it first (Downloads and storage → Archive folder).")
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
                text: qsTr("Not enough space on the phone: %1 needed, %2 free")
                      .arg(dialog.sizeText(dialog.info.copyBytes || 0))
                      .arg(dialog.sizeText(Math.max(0, (dialog.info.free || 0) - (dialog.info.reserve || 0))))
            }
            Label {
                visible: (dialog.info.playing || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.highlightColor
                text: (dialog.info.playingTitle || "") !== ""
                      ? qsTr("\"%1\" is loaded in the player and stays on the card. Stop playing and run this again to take that episode along.").arg(dialog.info.playingTitle)
                      : qsTr("Playing or downloading, they stay on the card: %1").arg(dialog.info.playing || 0)
            }
            Label {
                visible: (dialog.info.missingCard || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.highlightColor
                text: qsTr("Files on a card that is not inserted stay there: %1").arg(dialog.info.missingCard || 0)
            }
        }

        VerticalScrollDecorator {}
    }
}
