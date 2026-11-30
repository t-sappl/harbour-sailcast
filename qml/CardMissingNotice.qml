// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (388, SD step 4) Files of a podcast are no longer on the memory card (more
// than a few, or its folder is gone - the card is there, so this is no
// "card out"). Nothing was removed: the entries stay until the user chooses.
// "Rescan" looks for the files again in the podcast folders of the card by
// name; "Remove entries" deletes the entries (never files). The page runs the
// actions (it has the remorse for the second one).
Column {
    id: notice

    property int podcastId: 0
    property string title: ""
    property int missing: 0
    property int total: 0
    property bool folderMissing: false
    // false on the podcast's own page (the title is the page's)
    property bool showTitle: true

    signal rescanClicked()
    signal removeClicked()

    visible: missing > 0
    width: parent ? parent.width : Screen.width

    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.highlightColor
        text: (notice.showTitle ? notice.title + " · " : "")
              + (notice.folderMissing
                 ? qsTr("The folder on the memory card is gone, %n files are missing", "", notice.missing)
                 : qsTr("%n of %1 files are no longer on the memory card", "", notice.missing).arg(notice.total))
    }

    Flow {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        spacing: Theme.paddingMedium

        ActionPill {
            kind: "secondary"
            text: qsTr("Rescan")
            onClicked: notice.rescanClicked()
        }
        ActionPill {
            kind: "destructive"
            text: qsTr("Remove entries")
            onClicked: notice.removeClicked()
        }
    }
    Item { width: 1; height: Theme.paddingMedium }
}
