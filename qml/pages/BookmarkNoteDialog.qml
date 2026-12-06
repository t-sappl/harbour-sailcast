// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// Name and note of a bookmark (47, name since 50). An empty name shows
// "Bookmark" in the lists; an empty note removes it.
Dialog {
    id: dialog
    objectName: "bookmarkNoteDialog"

    property alias bookmarkTitle: titleField.text
    property alias note: noteArea.text
    property string timeText: ""

    // (412) A note holds at most 10 000 characters: a TextArea with 80 kB
    // is slow, and the lists show only a short piece anyway. A longer note
    // from before stays as it is (it can only get shorter).
    readonly property int noteLimit: 10000
    property int _allowed: noteLimit
    property bool _ready: false
    property bool noteCut: false
    Component.onCompleted: {
        _allowed = Math.max(noteLimit, noteArea.text.length)
        _ready = true
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: dlgColumn.height + Theme.paddingLarge
        // (413, GUI review) scrollable: landscape, large font, keyboard
        Column {
            id: dlgColumn
            width: parent.width

            DialogHeader {
                title: dialog.timeText.length > 0 ? qsTr("Bookmark at %1").arg(dialog.timeText) : qsTr("Bookmark")
                acceptText: qsTr("Save")
            }

            TextField {
                id: titleField
                width: parent.width
                focus: true
                label: qsTr("Name")
                placeholderText: qsTr("Bookmark")
                EnterKey.iconSource: "image://theme/icon-m-enter-next"
                EnterKey.onClicked: noteArea.focus = true
            }

            TextArea {
                id: noteArea
                width: parent.width
                label: qsTr("Note")
                placeholderText: qsTr("e.g. book tip, recipe, good argument")
                // Pasted text too long: cut at the limit, the cursor stays
                onTextChanged: {
                    if (!dialog._ready) {
                        return
                    }
                    if (text.length > dialog._allowed) {
                        var position = cursorPosition
                        text = text.substring(0, dialog._allowed)
                        cursorPosition = Math.min(position, text.length)
                        dialog.noteCut = true
                    }
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: dialog.noteCut || noteArea.text.length > dialog.noteLimit ? Theme.highlightColor : Theme.secondaryColor
                text: (dialog.noteCut ? qsTr("The pasted text was shortened to the limit.") + " " : "")
                      + qsTr("%1 / %2").arg(Number(noteArea.text.length).toLocaleString(Qt.locale(), "f", 0))
                                       .arg(Number(dialog.noteLimit).toLocaleString(Qt.locale(), "f", 0))
            }
        }
        VerticalScrollDecorator {}
    }
}
