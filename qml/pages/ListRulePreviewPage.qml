// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import ".."
import "../TimeFormat.js" as TimeFormat

// (476) Which of the episodes at hand match what is set in ListRulesDialog, so one can see what
// will come: those of its last count, newest first, at most 50, the words found in color. Only to
// look at. (477) Also shows what "Remove n episodes that no longer match" takes out.
// (485) Rows with covers as in the other lists, in three parts that say what saving does: added,
// moved out of the playlist (484, all of them, in its order), stays. A tap unfolds a row.
Page {
    id: page
    objectName: "listRulePreviewPage"
    readonly property bool hidesPlayerBar: true

    property int listId: 0
    property int matching: 0
    property bool adds: false   // (485) "Add now" is on
    property bool moves: false  // (484) "Move from the playlist" is on
    property int leaving: 0     // (477) 1 to 4: those that would leave the list instead (AppCore::listRulePreview)
    property var episodes: []
    property var parts: [0, 0, 0]   // how many: not in a list yet, movable from the playlist, the others
    property int examples: 0    // the newest matching ones, at most 50
    property var opened: ({})   // unfolded rows, by index

    function partOf(index) {
        return index < parts[0] ? 0 : index < parts[0] + parts[1] ? 1 : 2
    }
    function partTitle(part) {
        return (part === 0 ? (adds ? qsTr("Will be added (%1)") : qsTr("Matches, is not added (%1)"))
              : part === 1 ? qsTr("From the playlist (%1)")
                           : qsTr("Stays where it is (%1)")).arg(parts[part])
    }
    function toggle(index) {
        var next = {}
        for (var key in opened) {
            next[key] = opened[key]
        }
        next[index] = !next[index]
        opened = next
    }

    Component.onCompleted: {
        var color = "" + Theme.highlightColor
        var found = core.listRulePreview(color, leaving)
        if (leaving > 0) {
            episodes = found
            return
        }
        examples = found.length
        // Each once: the movable ones are all in the second part
        var fresh = [], stays = [], movable = core.listRulePreview(color, 5)
        for (var i = 0; i < found.length; i++) {
            if (!found[i].placed) {
                fresh.push(found[i])
            } else if (!found[i].movable) {
                stays.push(found[i])
            }
        }
        parts = [fresh.length, movable.length, stays.length]
        episodes = fresh.concat(movable, stays)
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        clip: true
        model: page.episodes

        header: Column {
            width: list.width
            PageHeader { title: page.leaving > 0 ? qsTr("No longer matching") : qsTr("Matching episodes") }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: implicitHeight + Theme.paddingMedium
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: page.leaving > 0
                      ? qsTr("These leave the list when you save with the switch on. They stay unplayed, and downloads stay. The episode playing, started ones and those you added yourself are never removed.")
                      : (page.matching > page.examples
                         ? qsTr("The newest %1 of %2.").arg(page.examples).arg(page.matching) + " " : "")
                        + qsTr("Nothing is changed here.")
            }
        }

        delegate: Item {
            id: row
            width: list.width
            height: head.height + body.height
            readonly property int part: page.leaving > 0 ? -1 : page.partOf(index)
            readonly property bool open: page.opened[index] === true

            // Above the first of each part
            Column {
                id: head
                width: parent.width
                visible: row.part >= 0 && (index === 0 || page.partOf(index - 1) !== row.part)
                height: visible ? implicitHeight : 0
                SectionHeader { text: row.part >= 0 ? page.partTitle(row.part) : "" }
                Label {
                    visible: row.part === 1 && !page.moves
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    height: implicitHeight + Theme.paddingSmall
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryHighlightColor
                    text: qsTr("These stay in the playlist while \"Move from the playlist\" is off.")
                }
            }

            BackgroundItem {
                id: body
                y: head.height
                width: parent.width
                height: Math.max(cover.height, texts.height) + 2 * Theme.paddingMedium
                onClicked: page.toggle(index)

                CoverImage {
                    id: cover
                    x: Theme.horizontalPageMargin
                    y: Theme.paddingMedium
                    width: Theme.itemSizeSmall
                    height: width
                    source: modelData.imageUrl
                    fallbackText: modelData.podcastName
                }
                Column {
                    id: texts
                    anchors {
                        left: cover.right
                        leftMargin: Theme.paddingMedium
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                        top: parent.top
                        topMargin: Theme.paddingMedium
                    }
                    Label {
                        id: titleLabel
                        width: parent.width
                        wrapMode: Text.Wrap
                        maximumLineCount: row.open ? 100 : 2
                        elide: Text.ElideRight
                        textFormat: Text.StyledText
                        font.pixelSize: Theme.fontSizeSmall
                        color: body.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: modelData.title
                    }
                    // (486) The title up to the word, laid out like the title: is the word still in
                    // the two lines one can see?
                    Label {
                        id: upToWord
                        visible: false
                        width: parent.width
                        wrapMode: Text.Wrap
                        textFormat: Text.StyledText
                        font.pixelSize: Theme.fontSizeSmall
                        text: modelData.upToWord
                    }
                    // The place of the word: in the description, or in the part of the title cut off
                    Label {
                        visible: text !== "" && (row.open ? modelData.wordAt < 0
                                                          : modelData.wordAt < 0 || (titleLabel.truncated && upToWord.lineCount > 2))
                        width: parent.width
                        wrapMode: row.open ? Text.Wrap : Text.NoWrap
                        maximumLineCount: row.open ? 100 : 1
                        elide: Text.ElideRight
                        textFormat: Text.StyledText
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                        text: row.open ? modelData.excerpt : modelData.brief
                    }
                    // The name gives way, day and length are always there
                    Item {
                        width: parent.width
                        height: nameLabel.height
                        Label {
                            id: nameLabel
                            width: Math.min(implicitWidth, parent.width - dayLabel.width)
                            maximumLineCount: 1
                            elide: Text.ElideRight
                            textFormat: Text.StyledText     // the words found in the podcast name (478)
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryColor
                            text: modelData.podcast
                        }
                        Label {
                            id: dayLabel
                            anchors.left: nameLabel.right
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryColor
                            text: {
                                var day = TimeFormat.day(modelData.published, qsTr("today"), qsTr("yesterday"))
                                var length = TimeFormat.length(modelData.duration, qsTr("%1 h %2 min"), qsTr("%1 min"))
                                return (day !== "" ? " · " + day : "") + (length !== "" ? " · " + length : "")
                            }
                        }
                    }
                    Label {
                        visible: row.part === 2
                        width: parent.width
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryHighlightColor
                        text: modelData.playing ? qsTr("playing now")
                            : modelData.listId === 0 ? qsTr("in the playlist")
                            : modelData.listId === page.listId ? qsTr("already in this list")
                            : modelData.listId > 0 ? qsTr("list %1").arg(modelData.listName) : ""
                    }
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
