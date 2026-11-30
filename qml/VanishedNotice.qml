// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (392, SD step 6) Downloads of a podcast on the phone or in the Music
// folder whose files are gone: their entries were removed from Downloads
// (since 374, the file is the truth). Shown only for a larger loss (more
// than 5 files or more than half of the podcast's downloads; a few files
// removed by hand only give a log line). "Rescan folder" links files that
// are there again (renamed back, copied in); "OK" hides the notice. Kept in
// memory until then (not after a restart).
Column {
    id: notice

    property int podcastId: 0
    property string title: ""
    property int removed: 0
    // false on the podcast's own page (the title is the page's)
    property bool showTitle: true

    signal rescanClicked()
    signal dismissClicked()

    visible: removed > 0
    width: parent ? parent.width : Screen.width

    Label {
        x: Theme.horizontalPageMargin
        width: notice.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.highlightColor
        text: (notice.showTitle ? notice.title + " · " : "")
              + qsTr("%n files are no longer in the folder and were removed from Downloads.", "", notice.removed)
    }

    Flow {
        x: Theme.horizontalPageMargin
        width: notice.width - 2 * Theme.horizontalPageMargin
        spacing: Theme.paddingMedium

        ActionPill {
            kind: "secondary"
            text: qsTr("Rescan folder")
            onClicked: notice.rescanClicked()
        }
        ActionPill {
            kind: "secondary"
            text: qsTr("OK")
            onClicked: notice.dismissClicked()
        }
    }
    Item { width: 1; height: Theme.paddingMedium }
}
