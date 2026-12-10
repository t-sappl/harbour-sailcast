// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (392, SD step 6, decided 23 Nov: transparent) A memory card other than the
// one of the downloads is inserted (another volume, or the same name with
// another UUID - a reformatted card). Card downloads (manual, automatic,
// resumed) wait until the user decides here; phone and Music folder
// downloads go on. Back = nothing changes, card downloads stay paused.
Page {
    id: page
    objectName: "newCardDialog"
    readonly property bool hidesPlayerBar: true

    property var choice: core.cardChoice()
    readonly property string oldName: choice.name || ""
    readonly property string newName: choice.newName || ""
    readonly property int entries: choice.entries || 0
    // (review) The same volume name with another UUID (a reformatted card):
    // the old entries point here, their files are not on this card
    readonly property bool sameName: (choice.newId || "") !== "" && choice.newId === choice.id

    Connections {
        target: core
        onRemovableCardsChanged: page.choice = core.cardChoice()
        onSettingsChanged: page.choice = core.cardChoice()
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingLarge

            PageHeader {
                title: qsTr("Different memory card")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: page.choice.state === "other"
                      ? qsTr("Your downloads are on \"%1\". This card is \"%2\" (%3). Downloads to the memory card are paused until you decide.")
                        .arg(page.oldName).arg(page.newName)
                        .arg(TimeFormat.size(page.choice.newBytes || 0, qsTr("%1 MB"), qsTr("%1 GB")))
                      : qsTr("The card of your downloads is inserted again – nothing to decide.")
            }

            Column {
                width: parent.width
                spacing: Theme.paddingSmall
                visible: page.choice.state === "other"
                ActionPill {
                    x: Theme.horizontalPageMargin
                    text: qsTr("Use this card from now on")
                    onClicked: {
                        core.decideNewCard(false)
                        pageStack.pop()
                    }
                }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: page.sameName
                          ? qsTr("New downloads go here. The %n old entries are not on this card and show as missing – remove them with the button below.", "", page.entries)
                          : qsTr("New downloads go here. The %n entries of \"%1\" stay and wait for it.", "", page.entries)
                            .arg(page.oldName)
                }
            }

            Column {
                width: parent.width
                spacing: Theme.paddingSmall
                visible: page.choice.state === "other" && page.entries > 0
                ActionPill {
                    x: Theme.horizontalPageMargin
                    kind: "destructive"
                    text: qsTr("Remove old card from Sailcast")
                    onClicked: {
                        // (431, code review 412) the entries cannot come back: a countdown first
                        appWindow.remorseRemoveOldCard(page.entries)
                        pageStack.pop()
                    }
                }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("Clears %n download entries and uses this card from now on. Files on the old card are not deleted.", "", page.entries)
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
