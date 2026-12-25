// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (479) "Your year in podcasts is ready": one line at the top of the start page, from mid December
// to the end of January (core.yearLine() says when). A tap opens the overview of that year, ✕ hides
// the line; both for good. Nothing leaves the phone before something is shared there.
Item {
    id: line
    property string kind: ""        // the page it stands on, as in the setting "ui.startPage"
    property bool startPage: core.setting("ui.startPage", "home") === kind
    property int year: core.yearLine()

    // (480) Listening time and date move on while the app runs: looked at again when a page or the
    // app comes to the front, not only when the page is built
    function check() {
        if (startPage && year === 0) {
            year = core.yearLine()
        }
    }
    Connections {
        target: pageStack
        onCurrentPageChanged: line.check()
    }
    Connections {
        target: Qt.application
        onActiveChanged: if (Qt.application.active) line.check()
    }

    Connections {
        target: core
        onYearLineChanged: line.year = core.yearLine()
        onSettingsChanged: line.startPage = core.setting("ui.startPage", "home") === line.kind
    }

    visible: startPage && year > 0
    width: parent ? parent.width : 0
    height: visible ? Math.max(Theme.itemSizeExtraSmall, lineLabel.height + 2 * Theme.paddingSmall) : 0

    BackgroundItem {
        id: open
        anchors { left: parent.left; right: clear.left; top: parent.top; bottom: parent.bottom }
        onClicked: {
            var now = new Date()
            var period = line.year === now.getFullYear() ? "year" : "last"
            core.dismissYearLine()
            pageStack.push(Qt.resolvedUrl("pages/HtmlExportPage.qml"), { overview: true, period: period })
        }
        Label {
            id: lineLabel
            anchors {
                left: parent.left
                leftMargin: Theme.horizontalPageMargin
                right: parent.right
                verticalCenter: parent.verticalCenter
            }
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSizeSmall
            color: open.highlighted ? Theme.primaryColor : Theme.highlightColor
            text: qsTr("Your year in podcasts is ready") + " \u203a"
        }
    }
    MouseArea {
        id: clear
        anchors { right: parent.right; rightMargin: Theme.horizontalPageMargin - Theme.paddingMedium; verticalCenter: parent.verticalCenter }
        width: Theme.itemSizeExtraSmall
        height: Theme.itemSizeExtraSmall
        Label {
            anchors.centerIn: parent
            text: "\u2715"
            font.pixelSize: Theme.fontSizeMedium
            color: parent.pressed ? Theme.highlightColor : Theme.secondaryColor
        }
        onClicked: {
            if (clearBubble.takeHeld()) return
            core.dismissYearLine()
        }
        HoldNameBubble { id: clearBubble; attached: true; name: qsTr("Hide") }
    }
}
