// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (398d, Thomas 26 Nov) Sort the podcasts of "Where are my podcasts?": a page
// of its own like "Sort downloads". A tap stores the order and closes the
// page; the storage page reads "storage.sort" again when it is shown.
// Stored: storage.sort (0 by size, 1 A-Z, 2 by storage location).
Page {
    readonly property bool hidesPlayerBar: true
    id: page
    objectName: "sortStoragePage"

    property int mode: parseInt(core.setting("storage.sort", "0"))

    readonly property var options: [
        { mode: 0, label: qsTr("By size"), hint: qsTr("The podcasts with the most downloaded data first") },
        { mode: 1, label: qsTr("A–Z"), hint: qsTr("Podcast by podcast in alphabetical order") },
        { mode: 2, label: qsTr("By location"), hint: qsTr("Phone, Music folder, memory card and podcasts in several places, one after the other") }
    ]

    SilicaFlickable {
        anchors.fill: parent
        anchors.bottomMargin: appWindow.playerBarHeight
        anchors.rightMargin: appWindow.playerPanelWidth
        contentHeight: column.height

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Sort podcasts")
            }

            Repeater {
                model: page.options
                delegate: BackgroundItem {
                    id: row
                    width: column.width
                    height: Math.max(Theme.itemSizeMedium, texts.height + Theme.paddingLarge)
                    readonly property bool current: page.mode === modelData.mode
                    onClicked: {
                        core.setSetting("storage.sort", String(modelData.mode))
                        pageStack.pop()
                    }

                    Column {
                        id: texts
                        anchors {
                            left: parent.left
                            right: parent.right
                            leftMargin: Theme.horizontalPageMargin
                            rightMargin: Theme.horizontalPageMargin
                            verticalCenter: parent.verticalCenter
                        }
                        Label {
                            width: parent.width
                            text: modelData.label
                            color: row.current || row.down ? Theme.highlightColor : Theme.primaryColor
                        }
                        Label {
                            width: parent.width
                            text: modelData.hint
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: row.current || row.down ? Theme.secondaryHighlightColor : Theme.secondaryColor
                        }
                    }
                }
            }

            Item { width: 1; height: Theme.paddingLarge }
        }

        VerticalScrollDecorator {}
    }
}
