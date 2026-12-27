// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (263, Thomas 6 Nov, mockup m10) The one button of the app, replacing the
// stock Silica Button (centred, narrow, grey: it looked like a text field
// next to the left-aligned settings rows). A rounded pill:
//   "primary"     filled, the main action of a page
//   "secondary"   outline only, side actions
//   "destructive" red outline, deletes / unsubscribes
// Side by side in a Flow (wraps with large fonts); alone in a Column it is
// given x: Theme.horizontalPageMargin by the page.
BackgroundItem {
    id: pill

    property string text: ""
    property string kind: "secondary"
    // (398f) A quieter pill for hints (thin outline, secondary text, lower)
    property bool subtle: false
    // (481) "destructive" filled red: the button that acts on the unsubscribe page,
    // (488) and "Unsubscribe …" in the podcast settings
    property bool filled: false
    readonly property bool _filledRed: filled && kind === "destructive"

    readonly property color _accent: kind === "destructive" ? "#ff6a60" : Theme.highlightColor
    // In a Flow the page has already inset the Flow; in a Column the pill
    // sits at the page margin itself
    readonly property bool _inFlow: parent && parent.hasOwnProperty("flow")
    readonly property real _maxWidth: _inFlow ? parent.width
                                      : (parent ? parent.width : Screen.width) - 2 * Theme.horizontalPageMargin

    // (428) The natural width of the text from a label of its own that never
    // wraps and is not shown, not from the wrapping label: its implicitWidth
    // depends on the width it is given, and width -> implicitWidth -> width
    // ran for 76 s when the page of a podcast was rebuilt (freeze while
    // archiving, 426/427; the stack of the stall watch shows the layout of
    // Text/Column in QML). (TextMetrics measured too narrow: "Abbestelle|n")
    Label {
        id: measure
        visible: false
        font.pixelSize: Theme.fontSizeExtraSmall
        text: pill.text
    }
    width: Math.min(measure.implicitWidth + 2 * Theme.paddingLarge, _maxWidth)
    // The touch target is a full extra-small row; the pill itself is
    // smaller and centred in it, which leaves air above and below it.
    // (425) A long label (German, French, the largest font) wraps to a second
    // line and the pill grows with it, instead of fading out its end
    height: Math.max(Theme.itemSizeExtraSmall, label.height + 2 * Theme.paddingMedium)
    opacity: enabled ? 1.0 : 0.4

    Rectangle {
        anchors.centerIn: parent
        width: parent.width
        height: Math.max(Theme.itemSizeExtraSmall * (pill.subtle ? 0.7 : 0.8), label.height + Theme.paddingMedium)
        radius: height / 2
        color: pill._filledRed
               ? (pill.highlighted ? "#a3342e" : "#cc423a")
               : pill.kind === "primary"
               ? Theme.rgba(Theme.highlightBackgroundColor, pill.highlighted ? 0.6 : 0.4)
               : (pill.highlighted ? Theme.rgba(pill._accent, 0.15) : "transparent")
        border.width: pill.kind === "primary" || pill._filledRed ? 0 : (pill.subtle ? 1 : 2)
        border.color: Theme.rgba(pill._accent, pill.highlighted ? 0.9 : (pill.subtle ? 0.35 : 0.55))
    }
    Label {
        id: label
        anchors.centerIn: parent
        width: pill.width - 2 * Theme.paddingLarge
        wrapMode: Text.Wrap
        maximumLineCount: 2
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        font.pixelSize: Theme.fontSizeExtraSmall
        color: pill._filledRed ? "white" : pill.kind === "destructive" ? pill._accent : (pill.subtle ? Theme.secondaryColor : Theme.primaryColor)
        text: pill.text
    }
}
