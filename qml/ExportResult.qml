// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Share 1.0

// (436, Thomas 14 Dec) What an export wrote, on the page that made it:
// the name of the file with "Open in browser" (web pages only) and "Share …".
// The share menu of Sailfish OS has no "Open", so the page no longer jumps
// into it right after saving. Empty path = nothing shown.
Column {
    id: result
    property string path: ""
    property string mimeType: "text/html"
    property string shareTitle: qsTr("Share")
    // (467) Three levels: the heading (accent color), the name of the file (white), and small and
    // gray what it is, when it was made and where it is. heading "" = the page has its own
    property string heading: earlier ? "" : qsTr("File saved")
    property string detail: qsTr("in Downloads")
    // (466) A file made earlier: both buttons only outlined, the page's own button is the main one
    property bool earlier: false
    // A web page opens in the browser; an OPML file has no app on the phone
    // (479) A picture opens in the gallery
    readonly property bool canOpen: mimeType === "text/html" || mimeType === "image/png"

    width: parent ? parent.width : 0
    visible: path.length > 0
    spacing: Theme.paddingMedium

    ShareAction {
        id: shareAction
    }

    SectionHeader {
        visible: result.heading.length > 0
        text: result.heading
    }
    Column {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        Label {
            width: parent.width
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            color: Theme.primaryColor
            text: result.path.substring(result.path.lastIndexOf("/") + 1)
        }
        Label {
            width: parent.width
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontSizeExtraSmall
            color: Theme.secondaryColor
            text: result.detail
        }
    }
    Flow {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        spacing: Theme.paddingMedium
        ActionPill {
            visible: result.canOpen
            kind: result.earlier ? "secondary" : "primary"
            text: result.mimeType === "image/png" ? qsTr("Open") : qsTr("Open in browser")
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
            kind: result.canOpen || result.earlier ? "secondary" : "primary"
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
