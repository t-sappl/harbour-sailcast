// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (392, SD step 6) Settings -> Storage -> "What Sailcast deletes by itself":
// every rule that removes files without the user tapping "Delete", checked in
// the code (23 Nov): cleanup of played downloads (never on the card by itself,
// SD step 4), the sync removal and the 30-day rule of previewed podcasts
// (never on a card), entries whose file is gone (374).
// (398d, Thomas 26 Nov) "Automatic clean-up": "Right now" first - every
// download in exactly one group with the time (core.cleanupOverview, the same
// decisions as the clean-up itself), then the rules in three groups (Gemini
// challenge 26 Nov): deleted automatically / never deleted / how to protect.
// (398f, Thomas 26 Nov after the test + Gemini) Easier to read: body text in
// primaryColor, explanations in secondaryColor, blue only for headings and
// the tappable line; "Right now" on a soft surface with the numbers in a
// column; bold lead-ins; a symbol per group.
Page {
    id: page
    objectName: "autoDeleteInfoPage"
    readonly property bool hidesPlayerBar: true

    property int revision: 0
    Connections {
        target: core
        onDataSettled: page.revision++
        onSettingsChanged: page.revision++
    }
    readonly property var now: revision >= 0 ? core.cleanupOverview() : ({})

    function size(b) {
        return TimeFormat.size(b || 0, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    // "2 at the next clean-up, 1 within a week · 340 MB"
    function playedDetail() {
        var n = page.now
        var parts = []
        if ((n.dueNow || 0) > 0) parts.push(qsTr("%n at the next clean-up", "", n.dueNow))
        if ((n.dueDay || 0) > 0) parts.push(qsTr("%n within a day", "", n.dueDay))
        if ((n.dueWeek || 0) > 0) parts.push(qsTr("%n within a week", "", n.dueWeek))
        if ((n.dueLater || 0) > 0) parts.push(qsTr("%n later", "", n.dueLater))
        return parts.join(", ") + (parts.length > 0 ? " · " : "") + page.size(n.playedBytes)
    }
    // The lines of "Right now": number, name, reasons (the sum is the headline's)
    readonly property var nowLines: [
        { count: page.now.kept || 0, title: qsTr("kept or archived"), detail: "", tappable: true },
        { count: page.now.protected || 0, title: qsTr("protected"),
          detail: qsTr("player, playlist, memory card, favorites, podcasts set to never delete, clean-up off"), tappable: false },
        { count: page.now.unplayed || 0, title: qsTr("not played yet"), detail: "", tappable: false },
        { count: page.now.marked || 0, title: qsTr("played, no listening time"),
          detail: qsTr("Only \"Delete played downloads\" removes them."), tappable: false },
        { count: page.now.played || 0, title: qsTr("played – will be deleted"),
          detail: page.playedDetail(), tappable: false }
    ]
    // "<b>Lead</b> – rest" - the lead in the primary colour, the rest in the
    // secondary; (398g) the en dash separates them
    function lead(lead, rest) {
        return "<font color=\"" + Theme.primaryColor + "\"><b>" + lead + "</b></font> \u2013 " + rest
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            PageHeader {
                title: qsTr("Automatic clean-up")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: qsTr("Sailcast only deletes its own downloads, and only by age – never because storage is full.")
            }

            // (398d/f) Right now: every download in one line, the sum adds up
            SectionHeader {
                visible: (page.now.total || 0) > 0
                text: qsTr("Right now (%n downloads)", "", page.now.total || 0)
            }
            Rectangle {
                visible: (page.now.total || 0) > 0
                x: Theme.horizontalPageMargin
                width: column.width - 2 * Theme.horizontalPageMargin
                height: nowColumn.height + 2 * Theme.paddingSmall
                radius: Theme.paddingSmall
                color: Theme.rgba(Theme.highlightBackgroundColor, 0.12)
                Column {
                    id: nowColumn
                    y: Theme.paddingSmall
                    width: parent.width
                    Repeater {
                        model: page.nowLines
                        delegate: BackgroundItem {
                            visible: modelData.count > 0
                            width: nowColumn.width
                            height: visible ? Math.max(Theme.itemSizeSmall, lineText.height + 2 * Theme.paddingSmall) : 0
                            enabled: modelData.tappable
                            // The Downloads page starts with the line "Kept and archived …"
                            onClicked: appWindow.openDownloadsOnTop()
                            Label {
                                id: lineCount
                                // (398g) right-aligned in its column, centred on the
                                // first line of the text (not on the whole block)
                                x: Theme.paddingLarge
                                width: Theme.itemSizeSmall - Theme.paddingMedium
                                horizontalAlignment: Text.AlignRight
                                anchors.top: lineText.top
                                anchors.topMargin: (lineTitle.height / Math.max(1, lineTitle.lineCount) - height) / 2
                                font.pixelSize: Theme.fontSizeLarge
                                color: Theme.highlightColor
                                text: modelData.count
                            }
                            Column {
                                id: lineText
                                x: Theme.paddingLarge + Theme.itemSizeSmall
                                width: parent.width - x - Theme.paddingLarge - (modelData.tappable ? Theme.iconSizeSmall : 0)
                                anchors.verticalCenter: parent.verticalCenter
                                Label {
                                    id: lineTitle
                                    width: parent.width
                                    wrapMode: Text.Wrap
                                    color: parent.parent.highlighted ? Theme.highlightColor : Theme.primaryColor
                                    text: modelData.title
                                }
                                Label {
                                    visible: modelData.detail.length > 0
                                    width: parent.width
                                    wrapMode: Text.Wrap
                                    font.pixelSize: Theme.fontSizeExtraSmall
                                    color: Theme.secondaryColor
                                    text: modelData.detail
                                }
                            }
                            PageArrow { visible: modelData.tappable }
                        }
                    }
                }
            }
            Label {
                visible: page.now.cleanupOn === false
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Played downloads are not cleaned up automatically (setting: never).")
            }

            SectionHeader { text: qsTr("Deleted automatically") }
            Repeater {
                model: [
                    page.lead(qsTr("Played episodes"), qsTr("after the time set under \"Delete played downloads\" (a podcast can have its own time, or \"Never\").")),
                    page.lead(qsTr("Podcasts removed elsewhere"), qsTr("their downloads go when you removed the podcast on another device (synchronization).")),
                    page.lead(qsTr("Previewed podcasts"), qsTr("downloads of podcasts you only previewed, 30 days after you last looked at them."))
                ]
                Item {
                    width: column.width
                    height: itemLabel.height
                    // (398i) The same plain bullet as under "Never deleted": the
                    // small bins looked like grey boxes, the heading says it
                    Label {
                        x: Theme.horizontalPageMargin
                        width: Theme.iconSizeExtraSmall
                        horizontalAlignment: Text.AlignHCenter
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: "\u2022"
                    }
                    Label {
                        id: itemLabel
                        x: Theme.horizontalPageMargin + Theme.iconSizeExtraSmall + Theme.paddingMedium
                        width: column.width - x - Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        textFormat: Text.StyledText
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.secondaryColor
                        text: modelData
                    }
                }
            }

            SectionHeader { text: qsTr("Never deleted") }
            Repeater {
                model: [
                    page.lead(qsTr("Kept episodes"), qsTr("also archive copies, and ended podcasts.")),
                    // (460) The heart protects from the clean-up only; "Keep download" also moves the file out of the app folder
                    page.lead(qsTr("Favorites"), qsTr("episodes with a heart, played or not (they go with the podcast if you unsubscribe).")),
                    page.lead(qsTr("Player and playlist"), qsTr("the episode in the player and the episodes in your playlist.")),
                    page.lead(qsTr("Memory card"), qsTr("files there are only deleted by you (\"Delete played downloads\").")),
                    page.lead(qsTr("No listening time"), qsTr("episodes marked as played without a recorded time of listening (for example from another device)."))
                ]
                Item {
                    width: column.width
                    height: neverLabel.height
                    // (398g) a plain bullet (the tick read like "done")
                    Label {
                        x: Theme.horizontalPageMargin
                        width: Theme.iconSizeExtraSmall
                        horizontalAlignment: Text.AlignHCenter
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: "\u2022"
                    }
                    Label {
                        id: neverLabel
                        x: Theme.horizontalPageMargin + Theme.iconSizeExtraSmall + Theme.paddingMedium
                        width: column.width - x - Theme.horizontalPageMargin
                        wrapMode: Text.Wrap
                        textFormat: Text.StyledText
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.secondaryColor
                        text: modelData
                    }
                }
            }

            SectionHeader { text: qsTr("How to protect episodes") }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.primaryColor
                text: qsTr("In an episode's menu choose \"Keep download\", turn on \"Keep downloads automatically\" in a podcast's settings, or set \"Delete played downloads\" there to \"Never\". \"Stop keeping …\" undoes it for one episode: the file stays where it is and the normal rules apply again.")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Entries whose file is gone are removed from the list – no file is deleted. Card out, or Sailcast cannot be sure? Nothing is deleted and no entry is removed.")
            }
        }
        VerticalScrollDecorator {}
    }
}
