// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (478) What the files of a local folder are: an audiobook or lectures (in their order, one after the
// other) or episodes of a podcast (by date, the newest first).
Column {
    id: box
    property bool book: true
    signal chosen(bool asBook)

    width: parent ? parent.width : 0

    ComboBox {
        label: qsTr("Treat as")
        currentIndex: box.book ? 0 : 1
        menu: ContextMenu {
            MenuItem {
                text: qsTr("Audiobook / lectures")
                onClicked: box.chosen(true)
            }
            MenuItem {
                text: qsTr("Podcast episodes")
                onClicked: box.chosen(false)
            }
        }
    }
    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: box.book ? qsTr("The files play in their order, one after the other. Nothing appears under New episodes.")
                       : qsTr("Sorted by date, the newest first. Files found later appear under New episodes.")
    }
}
