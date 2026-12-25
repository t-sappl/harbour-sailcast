// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../TimeFormat.js" as TimeFormat

// (476) Which of the episodes at hand match what is set in ListRulesDialog, so one can see what
// will come: those of its last count, newest first, at most 50, the words found in color. Only to
// look at. Pale: waits somewhere already and stays there; "add now" takes exactly the others.
// (477) Also shows what "Remove n episodes that no longer match" takes out.
Page {
    id: page
    objectName: "listRulePreviewPage"
    readonly property bool hidesPlayerBar: true

    property int listId: 0
    property int matching: 0
    property int leaving: 0     // (477) 1, 2: those that would leave the list instead (AppCore::listRulePreview)
    property var episodes: []
    readonly property bool anyPlaced: {
        for (var i = 0; i < episodes.length; i++) {
            if (leaving === 0 && episodes[i].placed) {
                return true
            }
        }
        return false
    }
    Component.onCompleted: episodes = core.listRulePreview("" + Theme.highlightColor, leaving)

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
                      : (page.matching > page.episodes.length
                       ? qsTr("Examples from the episodes you already have: the newest %1 of %2.").arg(page.episodes.length).arg(page.matching)
                       : qsTr("Examples from the episodes you already have."))
                      + " " + qsTr("New ones come when podcasts are updated. Nothing is changed here.")
                      + (page.anyPlaced ? " " + qsTr("Pale: already in the playlist, in a list or playing, stays there.") : "")
            }
        }

        delegate: Item {
            width: list.width
            height: rowColumn.height + 2 * Theme.paddingMedium
            Column {
                id: rowColumn
                anchors {
                    left: parent.left
                    right: parent.right
                    leftMargin: Theme.horizontalPageMargin
                    rightMargin: Theme.horizontalPageMargin
                    verticalCenter: parent.verticalCenter
                }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    textFormat: Text.StyledText
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.primaryColor
                    opacity: modelData.placed && page.leaving === 0 ? 0.6 : 1.0     // the note below stays readable
                    text: modelData.title
                }
                Label {
                    visible: modelData.excerpt !== ""
                    width: parent.width
                    wrapMode: Text.Wrap
                    textFormat: Text.StyledText
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    opacity: modelData.placed && page.leaving === 0 ? 0.6 : 1.0
                    text: modelData.excerpt
                }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    textFormat: Text.StyledText     // the words found in the podcast name (478)
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: {
                        var parts = [modelData.podcast]
                        var day = TimeFormat.day(modelData.published, qsTr("today"), qsTr("yesterday"))
                        if (day !== "") {
                            parts.push(day)
                        }
                        if (page.leaving > 0) {
                            return parts.join(" · ")
                        }
                        if (modelData.playing) {
                            parts.push(qsTr("playing now"))
                        } else if (modelData.listId === 0) {
                            parts.push(qsTr("in the playlist"))
                        } else if (modelData.listId === page.listId) {
                            parts.push(qsTr("already in this list"))
                        } else if (modelData.listId > 0) {
                            parts.push(qsTr("list %1").arg(modelData.listName))
                        }
                        return parts.join(" · ")
                    }
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
