// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (478) "Change memory card" (task on Downloads and storage), built like "Move to a new phone":
// the files to the phone, the new card, the files back. Every step looks at the real state, so the
// page can be left and opened again. The jobs are those of "Empty memory card" (the card is
// forgotten afterwards) and of "Bring the downloads back to the card".
Page {
    id: page
    objectName: "changeCardPage"
    readonly property bool hidesPlayerBar: true

    // Read again when something changed: once for several changes in a row and only while the page
    // is shown (all downloads are looked at)
    property bool stale: true
    property bool known: false          // read at least once
    property var card: ({})
    property var info: ({})             // step 1
    property var back: ({})             // step 3
    property bool broughtBack: false    // step 3 was started on this page
    readonly property bool moving: core.moveStatus.running === true || appWindow.moveStarting
    onMovingChanged: changed()
    onStatusChanged: {
        if (status === PageStatus.Active && stale) {
            lookTimer.restart()
        }
    }
    Component.onCompleted: look()
    function changed() {
        stale = true
        if (status === PageStatus.Active) {
            lookTimer.restart()
        }
    }
    function look() {
        stale = false
        card = core.cardChoice()
        if (!moving) {
            info = core.cardClearInfo(place)
            back = core.cardBackInfo()
            leftBehind = broughtBack && back.pending !== true ? core.leftForCard() : 0
        }
        known = true
    }
    Timer {
        id: lookTimer
        interval: 300
        onTriggered: page.look()
    }
    Connections {
        target: core
        onDataSettled: page.changed()
        onSettingsChanged: page.changed()
        onRemovableCardsChanged: page.changed()
    }

    // The place for what used the card (only a choice while the general place is the card)
    property string place: core.locationOf(0) === "card" ? "music" : core.locationOf(0)
    readonly property bool placeFixed: core.locationOf(0) !== "card"
    onPlaceChanged: if (known) look()

    property int leftBehind: 0                // after step 3: still not on the card (stopped, one in use)
    // Under way or done (a start that was refused leaves everything as it was)
    readonly property bool wentBack: broughtBack && (moving || back.pending !== true)
    property bool cleared: false        // step 1 was started on this page
    readonly property bool finished: known && broughtBack && !moving && back.pending !== true && leftBehind === 0
    // Nothing is left on the old card, also not on one that was taken out too early
    readonly property bool cardEmpty: (info.count || 0) === 0 && (info.playing || 0) === 0
    readonly property bool emptied: finished || wentBack
                                    || (known && !moving && cardEmpty && (info.missingCard || 0) === 0
                                        && (back.pending === true || cleared))
    // Only old files lay on the card, new ones go elsewhere anyway
    readonly property bool nothingBack: emptied && !wentBack && back.pending !== true
    readonly property bool cardReady: finished || wentBack
                                      || (known && !moving && cardEmpty && back.pending === true
                                          && back.state === "ok" && back.oldCard !== true)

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

            PageHeader {
                title: qsTr("Change memory card")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Nothing is lost: your downloads wait on the phone until the new card is in.")
            }
            Label {
                visible: !page.moving
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                height: implicitHeight + Theme.paddingLarge
                verticalAlignment: Text.AlignBottom
                text: qsTr("Changing the phone?")
            }
            ActionPill {
                visible: !page.moving
                x: Theme.horizontalPageMargin
                text: qsTr("Move to a new phone")
                onClicked: pageStack.replace(Qt.resolvedUrl("MovePhonePage.qml"))
            }
            Item { width: 1; height: Theme.paddingMedium }

            MoveStep {
                id: firstStep
                number: 1
                title: qsTr("Bring the files to the phone")
                done: page.emptied

                CardMoveProgress { shown: page.moving && !page.broughtBack }

                Column {
                    width: parent.width
                    visible: page.known && !page.moving && !page.emptied
                    spacing: Theme.paddingSmall

                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        text: (page.info.count || 0) > 0 || (page.info.playing || 0) > 0 || (page.info.missingCard || 0) > 0
                              ? qsTr("Files on the card: %1 (%2)").arg(page.info.count || 0).arg(page.sizeText(page.info.bytes || 0))
                              : qsTr("No downloads are on the memory card. You can simply insert the new one.")
                    }
                    Repeater {
                        model: {
                            var lines = []
                            if ((page.info.kept || 0) > 0) {
                                lines.push(qsTr("Kept files (%1) go to the archive folder and stay kept.").arg(page.info.kept))
                            }
                            if ((page.info.videos || 0) > 0) {
                                lines.push(page.place === "music" ? qsTr("Videos (%1) go to the Videos folder.").arg(page.info.videos)
                                                                  : qsTr("Videos (%1) go with the others.").arg(page.info.videos))
                            }
                            if ((page.info.inPlace || 0) > 0) {
                                lines.push(qsTr("Files of other apps left where they lay (%1) are moved too; the other app does not find them there any more.").arg(page.info.inPlace))
                            }
                            if ((page.info.ended || 0) > 0) {
                                lines.push(qsTr("Files of ended podcasts (%1) go with the others and stay protected.").arg(page.info.ended))
                            }
                            if ((page.info.count || 0) > 0) {
                                lines.push(qsTr("Played episodes count their days for the clean-up anew from now on."))
                                lines.push(qsTr("Copying can take a while. Files of other apps and folders you made yourself stay on the card."))
                            }
                            return lines
                        }
                        Label {
                            x: Theme.horizontalPageMargin
                            width: column.width - 2 * Theme.horizontalPageMargin
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryColor
                            text: modelData
                        }
                    }
                    ComboBox {
                        visible: !page.placeFixed && (page.info.count || 0) > 0
                        label: qsTr("Place for the other downloads")
                        currentIndex: page.place === "music" ? 1 : 0
                        menu: ContextMenu {
                            MenuItem {
                                text: qsTr("Phone (hidden)")
                                onClicked: page.place = "phone"
                            }
                            MenuItem {
                                text: qsTr("Music folder")
                                onClicked: page.place = "music"
                            }
                        }
                    }
                    Label {
                        visible: page.placeFixed && (page.info.count || 0) > 0
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        text: qsTr("Place for the other downloads: %1").arg(page.placeName(page.place))
                    }
                    // What is in the way (the card stays untouched)
                    Repeater {
                        model: {
                            var lines = []
                            if (page.info.archiveOnCard === true) {
                                lines.push(qsTr("The archive folder is on the memory card. Change it first (Downloads and storage → Archive folder)."))
                            }
                            var blocked = page.info.blocked || []
                            for (var i = 0; i < blocked.length; i++) {
                                lines.push(page.reasonText(blocked[i]))
                            }
                            if (page.info.enough === false) {
                                lines.push(qsTr("Not enough space on the phone: %1 needed, %2 free")
                                           .arg(page.sizeText(page.info.copyBytes || 0))
                                           .arg(page.sizeText(Math.max(0, (page.info.free || 0) - (page.info.reserve || 0)))))
                            }
                            if ((page.info.playing || 0) > 0) {
                                lines.push((page.info.playingTitle || "") !== ""
                                           ? qsTr("\"%1\" is loaded in the player and stays on the card. Stop playing and run this again to take that episode along.").arg(page.info.playingTitle)
                                           : qsTr("Playing or downloading, they stay on the card: %1").arg(page.info.playing))
                            }
                            if ((page.info.missingCard || 0) > 0) {
                                lines.push(qsTr("Files on a card that is not inserted stay there: %1").arg(page.info.missingCard))
                            }
                            return lines
                        }
                        Label {
                            x: Theme.horizontalPageMargin
                            width: column.width - 2 * Theme.horizontalPageMargin
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeSmall
                            color: Theme.highlightColor
                            text: modelData
                        }
                    }
                    ActionPill {
                        visible: (page.info.count || 0) > 0
                        x: Theme.horizontalPageMargin
                        kind: "primary"
                        enabled: page.info.canStart === true
                        text: qsTr("Bring to this phone")
                        onClicked: {
                            page.cleared = true
                            appWindow.startMoveJob("clear", page.place, true)
                        }
                    }
                }
            }

            MoveStep {
                number: 2
                title: qsTr("Insert the new card")
                done: page.cardReady
                waitText: page.emptied ? "" : qsTr("When the files are on the phone.")

                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    text: page.nothingBack ? qsTr("You can take the old card out and insert the new one now.")
                        : page.cardReady ? qsTr("Inserted: %1 (%2 free)").arg(page.back.cardName || page.card.name || "")
                                               .arg(page.sizeText(Math.max(0, page.back.cardFree || page.card.bytesFree || 0)))
                        : page.back.state === "same" || (page.back.state === "ok" && page.back.oldCard === true) ? qsTr("The old card is still in the phone. Take it out and insert the new one, or format this one.")
                        : page.back.state === "notReady" ? qsTr("The memory card is not ready yet")
                        : page.back.state === "readOnly" ? qsTr("The memory card is read-only")
                        : qsTr("The memory card is not inserted")
                }
            }

            MoveStep {
                number: 3
                title: qsTr("Bring the files back")
                done: page.finished || page.nothingBack
                waitText: page.nothingBack || page.cardReady || (page.moving && page.broughtBack) ? "" : qsTr("When the new card is in.")

                CardMoveProgress { shown: page.moving && page.broughtBack }

                Label {
                    visible: page.finished
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    text: qsTr("The downloads go to the memory card from now on")
                }
                Label {
                    visible: page.nothingBack
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    text: qsTr("There is nothing to bring back.")
                }
                Column {
                    width: parent.width
                    visible: page.wentBack && !page.moving && page.leftBehind > 0
                    spacing: Theme.paddingSmall
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: qsTr("%n downloads are not on the memory card yet.", "", page.leftBehind)
                    }
                    ActionPill {
                        x: Theme.horizontalPageMargin
                        kind: "primary"
                        text: qsTr("Go on")
                        onClicked: appWindow.startMoveJob("move", core.podcastsLeftForCard())
                    }
                }
                Column {
                    width: parent.width
                    visible: !page.moving && !page.finished && !page.wentBack && !page.nothingBack
                    spacing: Theme.paddingSmall

                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeSmall
                        text: ((page.back.count || 0) > 0
                               ? qsTr("Downloads to move: %1 (%2) of %3 podcasts").arg(page.back.count)
                                     .arg(page.sizeText(page.back.bytes || 0)).arg(page.back.podcasts || 0)
                               : qsTr("No downloads to move: the places are set to the memory card again."))
                    }
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                        text: (page.back.global === true ? qsTr("New downloads go to the memory card again, too.")
                                                         : qsTr("New downloads of these podcasts go to the memory card again, too."))
                              + " " + qsTr("Kept files stay in the archive folder, videos in the Videos folder.")
                    }
                    Repeater {
                        model: {
                            var lines = []
                            if ((page.back.leftOnOld || 0) > 0 && page.back.sameName !== true) {
                                lines.push(qsTr("%n downloads on the previous card stay there.", "", page.back.leftOnOld))
                            }
                            if (page.back.sameName === true) {
                                lines.push(qsTr("The inserted card has the same name as the previous one, which still has downloads. Decide about this card first."))
                            }
                            var blocked = page.back.blocked || []
                            for (var i = 0; i < blocked.length; i++) {
                                lines.push(blocked[i] === "cardReadOnly" ? qsTr("The memory card is read-only")
                                         : blocked[i] === "cardMissing" ? qsTr("The memory card is not inserted")
                                                                        : page.reasonText(blocked[i]))
                            }
                            if (page.back.enough === false) {
                                lines.push(qsTr("Not enough space on the card: %1 needed, %2 free")
                                           .arg(page.sizeText(page.back.copyBytes || 0))
                                           .arg(page.sizeText(Math.max(0, (page.back.free || 0) - (page.back.reserve || 0)))))
                            }
                            return lines
                        }
                        Label {
                            x: Theme.horizontalPageMargin
                            width: column.width - 2 * Theme.horizontalPageMargin
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeSmall
                            color: Theme.highlightColor
                            text: modelData
                        }
                    }
                    ActionPill {
                        visible: page.back.sameName === true
                        x: Theme.horizontalPageMargin
                        text: qsTr("Decide about this card …")
                        onClicked: appWindow.openNewCardDialog()
                    }
                    ActionPill {
                        x: Theme.horizontalPageMargin
                        kind: "primary"
                        enabled: page.back.canStart === true
                        text: qsTr("Bring the files back")
                        onClicked: {
                            page.broughtBack = true
                            appWindow.startMoveJob("back")
                        }
                    }
                    ActionPill {
                        x: Theme.horizontalPageMargin
                        subtle: true
                        text: qsTr("Don't bring them back")
                        onClicked: {
                            core.dropCardRestore()
                            pageStack.pop()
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
            }
        }

        VerticalScrollDecorator {}
    }
}
