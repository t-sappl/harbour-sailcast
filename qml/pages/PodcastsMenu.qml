// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// Pull-down menu of the podcast page (shared by the grid and the list view)
PullDownMenu {
    id: menu

    busy: core.updating || core.syncing
    // (253) The download count is read when the menu opens
    onActiveChanged: if (active) podcastsDownloads.refresh()

    MenuItem {
        text: qsTr("Settings")
        onClicked: pageStack.push(Qt.resolvedUrl("SettingsPage.qml"))
    }
    // Import and export: in the settings since 88 (64-87 here, 51-63 in the
    // settings) - not needed every day; here only while there are no
    // podcasts yet (first steps: OPML or gPodder import)
    MenuItem {
        visible: core.podcastCount === 0
        text: qsTr("Import, export and sharing")
        onClicked: pageStack.push(Qt.resolvedUrl("ImportExportPage.qml"))
    }
    // (314) Order (all pulleys): settings, own data, tools of the page,
    // finding, update last (nearest to the thumb). Grid/list is in the sort
    // menu of the page now.
    // (297) Listening statistics, behind the bookmarks; the length of the
    // pulley gets another look in the UI review before 1.4
    // (329) Only without the line on the Podcasts page (Settings → Pages and
    // navigation); the statistics stay reachable either way
    MenuItem {
        visible: !appWindow.statsLineOn
        text: qsTr("Listening statistics")
        onClicked: pageStack.push(Qt.resolvedUrl("StatisticsPage.qml"))
    }
    // (475) "Saved" here again, as in the pulleys of the playlist and New
    // episodes (329: bookmarks were taken out here to shorten the pulley)
    SavedMenuItem {}
    // (253) Downloads here too (usability audit #10)
    DownloadsMenuItem {
        id: podcastsDownloads
    }
    // (478) Audiobooks, lectures or a podcast of the user's own files: a folder of the user.
    // (479) "New folder" is a "+" in the row above the list
    MenuItem {
        text: qsTr("Add local podcast or audiobook …")
        onClicked: appWindow.addLocalFolder()
    }
    // Search and feed address in one page (51); (482) always here, also with
    // Discover as a swipe page: "add a podcast" is looked for on this page
    MenuItem {
        text: qsTr("Add podcast")
        onClicked: pageStack.push(Qt.resolvedUrl("SearchPage.qml"))
    }
    // (237) Search on the device here too - Discover is a swipe page by
    // default (229), so the pulley entry is only needed without the ring
    // (then both: whoever took it out knows the two). Before 237 only
    // "Discover" here, to keep the two apart (86/99).
    MenuItem {
        visible: core.podcastCount > 0
        text: qsTr("Search my podcasts")
        onClicked: pageStack.push(Qt.resolvedUrl("LocalSearchPage.qml"))
    }
    // Separate sync entry (86) when "Sync und Update" is off
    MenuItem {
        visible: appWindow.separateSync
        enabled: !core.syncing
        text: qsTr("Synchronize")
        onClicked: appWindow.syncOnly()
    }
    MenuItem {
        visible: core.podcastCount > 0 || core.syncConfigured
        enabled: !core.updating && !core.syncing
        // Sync (if set up and combined, 86) and then all feeds - see
        // appWindow.updateFromPulley
        text: qsTr("Update")
        onClicked: appWindow.updateFromPulley()
    }
}
