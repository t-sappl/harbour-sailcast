// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// Asked before a download the user started while "Downloads only on Wi-Fi"
// is on and there is no Wi-Fi connection. Automatic downloads never ask -
// they just wait for the next update on Wi-Fi.
// (245) Also before a video download or stream without Wi-Fi, with its size
// (texts set by the caller).
Dialog {
    id: dialog
    objectName: "mobileDataDialog"
    property string acceptLabel: qsTr("Download")
    // (390) Also the question before streaming an episode whose file is on a
    // missing memory card, and before closing the episode in the player
    property string heading: qsTr("No Wi-Fi connection")
    property string message: qsTr("Downloads are set to Wi-Fi only. Download this episode over mobile data anyway?")
    // (274) A second choice besides accepting, e.g. "Sound only (about 40 MB)"
    // for a video with an audio version; empty = no such button. It closes
    // the dialog without accepting and says so with alternateChosen.
    property string alternateLabel: ""
    signal alternateChosen()
    property bool _alternate: false
    // (478) The overview of "Download all" leads here: what to load on "Download"
    property var downloadIds: []
    property int downloadList: -1       // -1 = not for a list
    // (478) false: a question of another kind (closing the player)
    property bool aboutMobileData: true
    onAccepted: {
        // First of all handlers: the caller starts its downloads after this one
        if (aboutMobileData) {
            core.mobileDataAccepted()
        }
        if (downloadIds.length === 0) {
            return
        }
        if (downloadList >= 0) {
            core.downloadList(downloadList, downloadIds)
        } else {
            core.downloadEpisodes(downloadIds)
        }
    }
    onRejected: {
        if (_alternate) {
            alternateChosen()
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: dlgColumn.height + Theme.paddingLarge
        // (413, GUI review) scrollable: landscape, large font, keyboard
        Column {
            id: dlgColumn
            width: parent.width
            spacing: Theme.paddingLarge

            DialogHeader {
                acceptText: dialog.acceptLabel
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                font.pixelSize: Theme.fontSizeLarge
                text: dialog.heading
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                text: dialog.message
            }

            // (294) The last stock Button of the app: ActionPill at the page
            // margin like everywhere else
            ActionPill {
                visible: dialog.alternateLabel !== ""
                kind: "secondary"
                x: Theme.horizontalPageMargin
                text: dialog.alternateLabel
                onClicked: {
                    dialog._alternate = true
                    dialog.reject()
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
