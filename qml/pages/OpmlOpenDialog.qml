// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (440, Thomas 17 Dec) An OPML file opened from the file manager or the sharing
// menu: what is in it, then "Import". The caller acts on accepted:
// core.importOpml(path, 0, markOlder). info = core.opmlInfo(path)
Dialog {
    id: dialog
    objectName: "opmlOpenDialog"
    readonly property bool hidesPlayerBar: true

    property string path: ""
    property var info: ({})
    property alias markOlder: markOlderSwitch.checked
    canAccept: info.ok === true

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            DialogHeader {
                title: qsTr("Import subscriptions")
                acceptText: qsTr("Import")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: dialog.info.name || ""
            }
            Label {
                visible: dialog.info.ok === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.primaryColor
                text: qsTr("%n podcasts in the file", "", dialog.info.total || 0) + " · "
                      + (dialog.info.added > 0 ? qsTr("%n new", "", dialog.info.added)
                                               : qsTr("all already subscribed"))
                      + ((dialog.info.folders || 0) > 0 ? " · " + qsTr("%n folders", "", dialog.info.folders) : "")
            }
            Label {
                visible: dialog.info.ok !== true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.errorColor
                text: dialog.info.error || ""
            }
            TextSwitch {
                id: markOlderSwitch
                visible: dialog.info.ok === true && dialog.info.added > 0
                text: qsTr("Mark older episodes as played")
                description: qsTr("After the import, all older episodes of the new podcasts are marked as played.")
            }
        }
        VerticalScrollDecorator {}
    }
}
