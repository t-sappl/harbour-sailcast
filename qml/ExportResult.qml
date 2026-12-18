// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Share 1.0

// (436, Thomas 14 Dec) What an export wrote, on the page that made it:
// "Saved as <name>" with "Open in browser" (web pages only) and "Share …".
// The share menu of Sailfish OS has no "Open", so the page no longer jumps
// into it right after saving. Empty path = nothing shown.
Column {
    id: result
    property string path: ""
    property string mimeType: "text/html"
    property string shareTitle: qsTr("Share")
    // A web page opens in the browser; an OPML file has no app on the phone
    readonly property bool canOpen: mimeType === "text/html"

    width: parent ? parent.width : 0
    visible: path.length > 0
    spacing: Theme.paddingMedium

    ShareAction {
        id: shareAction
    }

    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        color: Theme.highlightColor
        text: qsTr("Saved as %1").arg(result.path.substring(result.path.lastIndexOf("/") + 1))
    }
    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: qsTr("in Downloads")
    }
    Flow {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        spacing: Theme.paddingMedium
        ActionPill {
            visible: result.canOpen
            kind: "primary"
            text: qsTr("Open in browser")
            onClicked: {
                // (440) The file may be gone (deleted after the export)
                if (!core.importDbPresent(result.path)) {
                    appWindow.showMessage(qsTr("The file is no longer there"))
                    return
                }
                Qt.openUrlExternally("file://" + result.path)
            }
        }
        ActionPill {
            kind: result.canOpen ? "secondary" : "primary"
            text: qsTr("Share …")
            onClicked: {
                if (!core.importDbPresent(result.path)) {
                    appWindow.showMessage(qsTr("The file is no longer there"))
                    return
                }
                shareAction.title = result.shareTitle
                shareAction.mimeType = result.mimeType
                shareAction.resources = [result.path]
                shareAction.trigger()
            }
        }
    }
}
