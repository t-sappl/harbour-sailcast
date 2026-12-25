// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (400, Thomas 27 Nov) The folder of the downloads on the memory card:
// typed as a path relative to the card (up to four folders) or chosen with
// the folder picker of Sailfish OS. Missing folders are created with the
// next download or move. Accepting with downloads in the old folder: the
// caller offers to move them (the usual "Move downloads" dialog).
Dialog {
    id: dialog
    objectName: "cardFolderDialog"
    readonly property bool hidesPlayerBar: true

    property string blocked: core.cardFolderBlocked()
    // (407) Kind and device of a medium that is not recognized as a card (text of the lock)
    property var unrecognized: core.unrecognizedMedium()
    property int cardRevision: 0    // (407, review) the folder check depends on the card mount, too

    // (407) Read again when a card comes or goes and when the dialog becomes
    // active (back from the folder picker); before, only once at the start
    function refreshBlocked() {
        blocked = core.cardFolderBlocked()
        unrecognized = core.unrecognizedMedium()
        cardRevision++
    }

    Connections {
        target: core
        onRemovableCardsChanged: dialog.refreshBlocked()
    }
    readonly property var folderCheck: cardRevision >= 0 ? core.checkCardFolder(pathField.text) : ({})

    canAccept: blocked === "" && folderCheck.ok === true

    // (401b) Back from the folder picker (chosen or not): the player bar may come again
    onStatusChanged: if (status === PageStatus.Active) {
        appWindow.cardPickerOpen = false
        refreshBlocked()
    }
    Component.onDestruction: appWindow.cardPickerOpen = false

    onAccepted: {
        if (!core.setCardFolder(pathField.text)) {
            appWindow.showMessage(qsTr("The folder could not be changed – try again"))
        }
    }

    function errorText(code) {
        switch (code) {
        case "empty":
        case "root": return qsTr("A folder is needed – not the card itself")
        case "tooDeep": return qsTr("At most four folders")
        case "emptyPart": return qsTr("Empty folder name between two \"/\"")
        case "dot": return qsTr("\".\" and \"..\" are not folder names")
        case "leadingDot": return qsTr("A name must not start with \".\" (the folder would be hidden)")
        case "badChar": return qsTr("Not allowed on memory cards: \\ : * ? \" < > |")
        case "trailing": return qsTr("A name must not start or end with a space or end with \".\"")
        case "tooLong": return qsTr("The name is too long")
        case "caseOnly": return qsTr("Only upper/lower case differs – on memory cards this is the same folder")
        case "system": return qsTr("This is a system folder of the card – choose another one")
        case "archive": return qsTr("This is (or contains) the archive or videos folder – choose another one")
        case "books": return qsTr("This is (or contains) one of your local folders – choose another one")
        }
        return ""
    }

    function blockedText(code) {
        switch (code) {
        case "busyMove": return qsTr("Not while downloads are being moved")
        case "busyDownloads": return qsTr("Not while downloads are running")
        case "cardOther": return qsTr("A different memory card is inserted")
        case "cardReadOnly": return qsTr("The memory card is read-only")
        case "cardNotReady": return qsTr("The memory card does not answer")
        case "cardNone": return qsTr("No memory card is inserted")
        case "cardUnrecognized":
            // (407) Kind and device as the log shows them
            return qsTr("Not recognized as a memory card (%1, %2)")
                .arg(unrecognized.kind || "?").arg(unrecognized.device || "?")
        }
        return code === "" ? "" : qsTr("The memory card is not inserted")
    }

    function choose() {
        // Loaded only now: a phone without the folder picker keeps the text field
        var component = Qt.createComponent(Qt.resolvedUrl("CardFolderPicker.qml"))
        if (component.status !== Component.Ready) {
            console.warn("Card folder picker not available: " + component.errorString())
            appWindow.showMessage(qsTr("The folder picker is not available – please type the path"))
            return
        }
        appWindow.cardPickerOpen = true
        var picker = pageStack.push(component)
        picker.picked.connect(function(folder) {
            var relative = core.cardRelativePath(folder)
            if (relative === "") {
                appWindow.showMessage(qsTr("Please choose a folder on the memory card"))
            } else {
                pathField.text = relative
            }
        })
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            DialogHeader {
                title: qsTr("Folder on the memory card")
                acceptText: qsTr("Save")
            }

            Label {
                visible: dialog.blocked !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: dialog.blockedText(dialog.blocked)
            }

            TextField {
                id: pathField
                width: parent.width
                text: core.cardFolder()
                label: qsTr("Folder, e.g. Podcasts or Audio/Podcasts")
                placeholderText: "Podcasts"
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                EnterKey.iconSource: "image://theme/icon-m-enter-accept"
                EnterKey.enabled: dialog.canAccept
                EnterKey.onClicked: dialog.accept()
            }

            // The path it becomes, or why not
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.WrapAnywhere
                font.pixelSize: Theme.fontSizeSmall
                color: dialog.folderCheck.ok === true || dialog.folderCheck.error === "unchanged"
                       ? Theme.secondaryHighlightColor : Theme.errorColor
                text: dialog.folderCheck.ok === true || dialog.folderCheck.error === "unchanged"
                      ? (dialog.folderCheck.path || "") + "/<podcast>"
                      : dialog.errorText(dialog.folderCheck.error)
            }

            // (413, GUI review) why "Save" is grey
            Label {
                visible: dialog.folderCheck.error === "unchanged"
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("This is the current folder.")
            }

            // (426) The pill like everywhere else, not the grey button
            ActionPill {
                x: Theme.horizontalPageMargin
                enabled: dialog.blocked === ""
                text: qsTr("Choose folder …")
                onClicked: dialog.choose()
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("New downloads on the memory card go here, one folder per podcast. Missing folders are created. Other files in it are never touched. Downloads already on the card can be moved afterwards. \"Rescan folder\" only looks in this folder. The archive folder is a setting of its own.")
            }
        }
    }
}
