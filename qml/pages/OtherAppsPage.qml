// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (434) Settings → Import and export → Import from another app: the three podcast apps of
// Sailfish OS whose data Sailcast can take over, each with its own page (database on top,
// downloaded files below; the files part is the same for all three: ImportFilesSection).
Page {
    id: page
    objectName: "otherAppsPage"
    readonly property bool hidesPlayerBar: true

    property int revision: 0
    function done(app) {
        var info = page.revision >= 0 ? core.appImportInfo(app) : ({})
        return info.imported === true ? qsTr("imported") : ""
    }

    onStatusChanged: {
        if (status === PageStatus.Active) {
            page.revision++
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingSmall

            PageHeader {
                title: qsTr("Import from another app")
                wrapMode: Text.Wrap    // (482)
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: qsTr("Takes over your podcasts, what you listened to and the downloaded episodes. The other app is not changed. Can be repeated: nothing is added twice.")
            }
            ImportExportItem {
                title: "gPodder"
                value: page.done("gpodder")
                description: qsTr("Subscriptions, listening state, positions and downloaded files of gpodder-sailfish.")
                onClicked: pageStack.push(Qt.resolvedUrl("GpodderFilesPage.qml"))
            }
            ImportExportItem {
                title: "Podcatcher"
                value: page.done("podcatcher")
                description: qsTr("Subscriptions, finished episodes and downloaded files.")
                onClicked: pageStack.push(Qt.resolvedUrl("AppImportPage.qml"), { app: "podcatcher" })
            }
            ImportExportItem {
                title: "PodQast"
                value: page.done("podqast")
                description: qsTr("Subscriptions, listening state, positions, chapters, the queue, favorites and downloaded files.")
                onClicked: pageStack.push(Qt.resolvedUrl("AppImportPage.qml"), { app: "podqast" })
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Another app: most podcast apps can export an OPML file (the list of podcasts); import it under “OPML file”.")
            }
        }
        VerticalScrollDecorator {}
    }
}
