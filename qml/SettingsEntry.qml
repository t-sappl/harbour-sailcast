// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// Entry of the main settings page that opens a sub-page (88, as in
// Sailfeed): title and a one-line summary of the current values below it.
// (251) The big arrow went (Thomas: ugly); (265) a subtle one is back
// (PageArrow, mockup m11), as on the other rows that open a page.
BackgroundItem {
    id: root

    property alias title: titleLabel.text
    property string summary: ""     // (448) plain text; summaryParts wins when it has parts
    property string shownSummary: ""
    property url target
    // (448) Properties for the page that opens (e.g. scrollToSleep)
    property var targetProperties: ({})
    // (448) The summary as parts in the order of importance: the line is
    // always one line, parts are left out from the end until it fits at any
    // text size ("Wi-Fi only · Delete after 7 days · Phone")
    property var summaryParts: []
    // (346) Theme icon name ("icon-m-sync"), empty: none. Shown when
    // showIcon is set (SettingsPage: always, decided 17 Nov, 350)
    property string icon: ""
    property bool showIcon: false
    // (350) Summary in the accent colour ("Sailcast 1.6 available")
    property bool summaryHighlighted: false

    width: parent ? parent.width : Screen.width
    height: Math.max(Theme.itemSizeMedium, textColumn.height + 2 * Theme.paddingMedium)
    onClicked: if (target.toString() !== "") pageStack.push(target, targetProperties)

    function fitSummary() {
        var parts = []
        for (var i = 0; i < summaryParts.length; ++i) {
            if (summaryParts[i] !== "") {
                parts.push(summaryParts[i])
            }
        }
        if (parts.length === 0) {
            shownSummary = summary
            return
        }
        var text = parts.join(" · ")
        var room = textColumn.width
        if (room > 0) {
            for (var n = parts.length; n >= 1; --n) {
                text = parts.slice(0, n).join(" · ")
                measure.text = text
                if (measure.implicitWidth <= room) {
                    break
                }
            }
        }
        shownSummary = text
    }
    onSummaryPartsChanged: fitSummary()
    onSummaryChanged: fitSummary()
    Component.onCompleted: fitSummary()

    // Measures a candidate line (never shown)
    Label {
        id: measure
        visible: false
        wrapMode: Text.NoWrap
        font.pixelSize: Theme.fontSizeExtraSmall
    }

    Image {
        id: iconImage
        visible: root.showIcon && root.icon !== ""
        anchors {
            left: parent.left
            leftMargin: Theme.horizontalPageMargin
            verticalCenter: parent.verticalCenter
        }
        width: Theme.iconSizeMedium
        height: width
        sourceSize.width: width
        sourceSize.height: height
        source: visible ? "image://theme/" + root.icon + "?"
                          + (root.highlighted || root.summaryHighlighted ? Theme.highlightColor : Theme.secondaryColor)
                        : ""
    }

    Column {
        id: textColumn
        anchors {
            left: iconImage.visible ? iconImage.right : parent.left
            leftMargin: iconImage.visible ? Theme.paddingLarge : Theme.horizontalPageMargin
            right: parent.right
            // (327, Gemini) Room for the arrow: text ran up to it
            rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2
            verticalCenter: parent.verticalCenter
        }
        onWidthChanged: root.fitSummary()
        Label {
            id: titleLabel
            width: parent.width
            wrapMode: Text.Wrap
            color: root.highlighted ? Theme.highlightColor : Theme.primaryColor
        }
        Label {
            id: summaryLabel
            width: parent.width
            text: root.shownSummary
            visible: text !== ""
            // Up to two lines (92: a long user name cut off "last sync …")
            // (312) three: Import and export has a second line of its own
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSizeExtraSmall
            color: root.summaryHighlighted ? Theme.highlightColor
                 : (root.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor)
        }
    }

    PageArrow {}
}
