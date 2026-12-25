// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (478) A folder of the user as podcasts: what was found in it, and the folder of the Podcasts page
// the books go into. Sailcast only reads the files.
Dialog {
    id: dialog
    objectName: "addLocalFolderDialog"
    readonly property bool hidesPlayerBar: true

    property string path: ""
    property var found: ({})
    readonly property bool checking: found.path === undefined
    property var folders: core.folders()
    property bool asBooks: true
    // (479) Where it goes on the Podcasts page: a chosen folder ("" = none) or a new one
    property string chosenFolder: ""
    property bool newFolder: false
    // (481) Chosen by hand: the suggestion does not change the choice any more
    property bool touched: false
    // (481) The name of the new folder: of the folder itself, of its parent for a single one
    function suggest(name) {
        if (nameField.text.length > 0) {
            return
        }
        nameField.text = name
        for (var i = 0; !touched && name.length > 0 && i < folders.length; i++) {
            if (folders[i].name.toLowerCase() === name.toLowerCase()) {
                chosenFolder = folders[i].name
            }
        }
    }
    function chooseFolder(name) {
        touched = true
        newFolder = false
        chosenFolder = name
        nameField.focus = false
    }

    canAccept: found.ok === true && (!newFolder || nameField.text.trim().length > 0)
    onAccepted: core.addLocalFolder(path, newFolder ? nameField.text : chosenFolder, asBooks)
    Component.onCompleted: {
        core.checkLocalFolder(path)
    }

    Connections {
        target: core
        onLocalFolderChecked: {
            if (result.path === dialog.path) {
                dialog.found = result
                if (result.ok === true) {
                    dialog.suggest(result.newFolderName || "")
                }
            }
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: dlgColumn.height + Theme.paddingLarge
        Column {
            id: dlgColumn
            width: parent.width
            spacing: Theme.paddingMedium

            DialogHeader {
                title: qsTr("Add local podcast or audiobook")
                acceptText: qsTr("Add")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: dialog.path
            }
            Row {
                visible: dialog.checking
                x: Theme.horizontalPageMargin
                spacing: Theme.paddingMedium
                BusyIndicator {
                    id: busy
                    size: BusyIndicatorSize.Small
                    running: dialog.checking
                }
                Label {
                    anchors.verticalCenter: busy.verticalCenter
                    color: Theme.highlightColor
                    text: qsTr("Reading the folder …")
                }
            }
            Label {
                visible: !dialog.checking
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: dialog.found.ok === true ? Theme.highlightColor : Theme.errorColor
                text: dialog.found.ok === true
                      ? (dialog.asBooks ? qsTr("%n audiobooks", "", dialog.found.books || 0)
                                        : qsTr("%n podcasts", "", dialog.found.books || 0)) + " \u00b7 " + qsTr("%n audio files", "", dialog.found.files || 0)
                      : (dialog.found.error || "")
            }
            // (482) Chosen again: said before "Add"
            Label {
                visible: dialog.found.ok === true && (dialog.found.known || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: (dialog.found.known || 0) >= (dialog.found.books || 0)
                      ? qsTr("All of them are in Sailcast already.")
                      : qsTr("%n of them are new.", "", (dialog.found.books || 0) - (dialog.found.known || 0))
            }
            Label {
                visible: dialog.found.ok === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: dialog.asBooks ? qsTr("Each subfolder is one audiobook. New ones are found with \"Update\".")
                                     : qsTr("Each subfolder is one podcast. New files are found with \"Update\".")
            }
            LocalKindBox {
                book: dialog.asBooks
                onChosen: dialog.asBooks = asBook
            }

            SectionHeader { text: qsTr("Put into folder") }
            Flow {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingMedium
                Chip {
                    text: qsTr("Without a folder")
                    on: !dialog.newFolder && dialog.chosenFolder === ""
                    onClicked: dialog.chooseFolder("")
                }
                Repeater {
                    model: dialog.folders
                    delegate: Chip {
                        text: modelData.name
                        on: !dialog.newFolder && dialog.chosenFolder === modelData.name
                        onClicked: dialog.chooseFolder(modelData.name)
                    }
                }
                Chip {
                    text: "\uff0b " + qsTr("New folder")
                    on: dialog.newFolder
                    onClicked: {
                        dialog.touched = true
                        dialog.newFolder = true
                        nameField.forceActiveFocus()
                    }
                }
            }
            TextField {
                id: nameField
                visible: dialog.newFolder
                width: parent.width
                label: qsTr("Name of the new folder")
                placeholderText: label
                inputMethodHints: Qt.ImhNoPredictiveText
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Sailcast only reads this folder. Your files are never changed, moved or deleted, and nothing about them goes to the sync or into shared lists.")
            }
        }
        VerticalScrollDecorator {}
    }
}
