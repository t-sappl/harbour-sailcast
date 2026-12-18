// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (436, Thomas 14 Dec) An export whose file is already in Downloads (an
// earlier export of the same day): replace it or write a new one with
// "-2", "-3" … The caller acts on accepted and reads `replace`.
// info = core.exportFileInfo(kind, id): {name, exists, newName}
Dialog {
    id: dialog
    objectName: "exportFileDialog"
    readonly property bool hidesPlayerBar: true

    property var info: ({})
    property bool replace: false

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            DialogHeader {
                title: qsTr("The file already exists")
                acceptText: qsTr("Save")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("%1 is already in Downloads.").arg(dialog.info.name || "")
            }
            TextSwitch {
                automaticCheck: false
                checked: !dialog.replace
                text: qsTr("New file")
                description: dialog.info.newName || ""
                onClicked: dialog.replace = false
            }
            TextSwitch {
                automaticCheck: false
                checked: dialog.replace
                text: qsTr("Replace")
                description: qsTr("The earlier file is overwritten")
                onClicked: dialog.replace = true
            }
        }
        VerticalScrollDecorator {}
    }
}
