// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (476) "Fill automatically": from which podcasts new episodes go into an own list, and as an
// option only those with or without certain words. On top a sentence says what this means, and
// how many unplayed episodes match now (counted in the background, a tap shows them): both stay
// in view above the keyboard. Directly below (477) the offers to add those now and to take out
// what the rule put into the list before and does not match any more.
Dialog {
    id: dialog
    objectName: "listRulesDialog"
    readonly property bool hidesPlayerBar: true

    property int listId: 0
    property string listName: ""

    readonly property var stored: core.listRules(listId)
    property var podcasts: stored.podcasts
    property var folders: stored.folders
    // The podcasts or folders chosen were deleted: nothing is saved before a new choice
    property bool lost: stored.lost === true

    readonly property var rules: ({ podcasts: podcasts, folders: folders, words: wordsField.text,
                                    without: withoutField.text, description: descriptionSwitch.checked, lost: lost,
                                    newest: newestSwitch.checked })
    // 0 a rule, 1 empty, 2 excluded words alone, 3 lost
    readonly property int ruleState: core.listRulesState(rules)
    canAccept: ruleState < 2

    property int counting: 0        // number of the count that runs, 0 = none
    property int matching: -1       // -1 = not known yet
    property int waiting: 0
    // (477) In the list, put there by the rule, matching no more; and when those waiting are added
    property int leavingOnly: 0
    property int leavingAfterAdding: 0
    property int alreadyHere: 0     // (478) of the newest 50: in this list already
    readonly property int elsewhere: Math.max(0, shown - waiting - alreadyHere)
    readonly property bool adds: canFill && addNow
    readonly property int leaving: adds ? leavingAfterAdding : leavingOnly
    readonly property int fillLimit: 50     // ListRuleSearcher::FillLimit
    readonly property bool canFill: ruleState === 0 && matching >= 0 && waiting > 0
    readonly property bool canRemove: ruleState === 0 && matching >= 0 && leaving > 0
    // (477) -1 = as proposed: "add" for a list that is still empty, "remove" after a change of the
    // settings or when a newer episode is added; 0 / 1 = chosen by hand, stays through later changes
    property int addChoice: -1
    property int removeChoice: -1
    readonly property bool listEmpty: {
        var all = core.lists()
        for (var i = 0; i < all.length; i++) {
            if (all[i].listId === listId) {
                return all[i].count === 0
            }
        }
        return false
    }
    readonly property bool changed: core.listRulesChanged(listId, rules)
    readonly property bool addNow: addChoice < 0 ? listEmpty : addChoice === 1
    readonly property bool removeNow: removeChoice < 0 ? changed || (adds && newestSwitch.checked) : removeChoice === 1
    // The keyboard is open: no explanations between the number and the fields
    readonly property bool typing: wordsField.activeFocus || withoutField.activeFocus
    readonly property bool busy: counting > 0 || countTimer.running
    // Those the preview shows and "add now" takes from
    readonly property int shown: Math.min(matching, fillLimit)

    onRulesChanged: {
        core.stopCountingListRules()
        counting = 0
        countTimer.restart()
    }
    Component.onCompleted: countTimer.restart()
    Component.onDestruction: core.stopCountingListRules()
    Timer {
        id: countTimer
        interval: 400
        onTriggered: {
            if (dialog.ruleState === 0) {
                dialog.counting = core.countListRules(dialog.rules, dialog.listId)
            }
        }
    }
    Connections {
        target: core
        onListRulesCounted: {
            if (number === dialog.counting) {
                dialog.counting = 0
                dialog.matching = matching
                dialog.waiting = waiting
                dialog.leavingOnly = leaving
                dialog.leavingAfterAdding = leavingAfterAdding
                dialog.alreadyHere = inList
            }
        }
    }

    // Saved while it still counts: adding is what the switch says; nothing is removed whose number
    // was not on the screen
    onAccepted: core.setListRules(listId, rules, (busy ? ruleState === 0 : canFill) && addNow,
                                  !busy && canRemove && removeNow)

    SilicaFlickable {
        id: flickable
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            // (477) A switch that comes in above pushes the field behind the keyboard (largest font)
            onHeightChanged: {
                var field = wordsField.activeFocus ? wordsField : withoutField.activeFocus ? withoutField : null
                if (field) {
                    var below = field.y + field.height - (flickable.contentY + flickable.height)
                    if (below > 0) {
                        flickable.contentY += below
                    }
                }
            }

            DialogHeader {
                title: qsTr("Fill \"%1\" automatically").arg(dialog.listName)
                acceptText: qsTr("Save")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                // Two lines at least: the fields below do not jump with the first words
                height: Math.max(implicitHeight, 2 * sentenceMetrics.height)
                color: dialog.canAccept ? Theme.highlightColor : Theme.errorColor
                text: core.listRuleSentence(dialog.rules)
                FontMetrics {
                    id: sentenceMetrics
                    font.pixelSize: Theme.fontSizeMedium
                }
            }
            BackgroundItem {
                id: matchRow
                width: parent.width
                height: Math.max(Theme.itemSizeExtraSmall, matchLabel.height + 2 * Theme.paddingSmall)
                enabled: dialog.ruleState === 0 && dialog.matching > 0 && !dialog.busy
                onClicked: {
                    focus = true        // the keyboard goes, maybe with a last change of the text
                    if (dialog.busy) {
                        return
                    }
                    pageStack.push(Qt.resolvedUrl("ListRulePreviewPage.qml"),
                                   { listId: dialog.listId, matching: dialog.matching })
                }
                Label {
                    id: matchLabel
                    anchors {
                        left: parent.left
                        right: parent.right
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2
                        verticalCenter: parent.verticalCenter
                    }
                    visible: dialog.ruleState === 0
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: matchRow.enabled && !matchRow.highlighted ? Theme.primaryColor : Theme.secondaryHighlightColor
                    // An older number stays, paler, until the new one is there: nothing jumps while typing
                    opacity: dialog.busy ? 0.5 : 1.0
                    text: dialog.matching < 0 ? (dialog.busy ? qsTr("Counting …") : qsTr("Could not be counted"))
                        : dialog.matching === 0 ? qsTr("No matching episode at the moment")
                        : qsTr("%n matching episodes", "", dialog.matching)
                }
                PageArrow { visible: matchRow.enabled }
            }
            TextSwitch {
                visible: dialog.canFill
                enabled: !dialog.busy   // the number is being counted
                automaticCheck: false
                checked: dialog.addNow
                onClicked: dialog.addChoice = checked ? 0 : 1
                text: qsTr("Add %n episodes now", "", dialog.waiting)
                description: dialog.typing ? ""
                             : (dialog.matching > dialog.fillLimit
                                ? qsTr("Once, when you save, from the newest %1. Off: only episodes of the next updates.").arg(dialog.fillLimit)
                                : qsTr("Once, when you save. Off: only episodes of the next updates."))
            }
            Label {
                visible: dialog.ruleState === 0 && dialog.shown > dialog.waiting && !dialog.typing
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: implicitHeight + Theme.paddingMedium
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: {
                    var parts = []
                    if (dialog.alreadyHere > 0) {
                        parts.push(dialog.matching > dialog.fillLimit
                                   ? qsTr("%n of the newest %1 are already in this list.", "", dialog.alreadyHere).arg(dialog.fillLimit)
                                   : qsTr("%n of them are already in this list.", "", dialog.alreadyHere))
                    }
                    if (dialog.elsewhere > 0) {
                        parts.push(qsTr("%n stay where they are: in the playlist, in another list or playing.", "",
                                        dialog.elsewhere))
                    }
                    return parts.join(" ")
                }
            }
            BackgroundItem {
                id: leavingRow
                visible: dialog.canRemove && !dialog.typing     // the switch below says the number too
                width: parent.width
                height: Math.max(Theme.itemSizeExtraSmall, leavingLabel.height + 2 * Theme.paddingSmall)
                enabled: !dialog.busy
                onClicked: {
                    focus = true
                    if (dialog.busy) {
                        return
                    }
                    pageStack.push(Qt.resolvedUrl("ListRulePreviewPage.qml"),
                                   { listId: dialog.listId, leaving: dialog.adds ? 2 : 1 })
                }
                Label {
                    id: leavingLabel
                    anchors {
                        left: parent.left
                        right: parent.right
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2
                        verticalCenter: parent.verticalCenter
                    }
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: leavingRow.enabled && !leavingRow.highlighted ? Theme.primaryColor : Theme.secondaryHighlightColor
                    opacity: dialog.busy ? 0.5 : 1.0
                    text: qsTr("%n episodes in the list no longer match", "", dialog.leaving)
                }
                PageArrow { visible: leavingRow.enabled }
            }
            TextSwitch {
                visible: dialog.canRemove
                enabled: !dialog.busy
                automaticCheck: false
                checked: dialog.removeNow
                onClicked: dialog.removeChoice = checked ? 0 : 1
                text: qsTr("Remove %n episodes that no longer match", "", dialog.leaving)
                description: dialog.typing ? "" : qsTr("They stay unplayed, and downloads stay.")
            }

            BackgroundItem {
                id: sourceRow
                width: parent.width
                height: Math.max(Theme.itemSizeSmall, sourceColumn.height + 2 * Theme.paddingMedium)
                onClicked: {
                    var page = pageStack.push(Qt.resolvedUrl("ListRuleSourcesPage.qml"),
                                              { podcasts: dialog.podcasts, folders: dialog.folders, undecided: dialog.lost })
                    page.chosen.connect(function() {
                        dialog.podcasts = page.podcasts
                        dialog.folders = page.folders
                        dialog.lost = false
                    })
                }
                Column {
                    id: sourceColumn
                    anchors {
                        left: parent.left
                        right: parent.right
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge * 2
                        verticalCenter: parent.verticalCenter
                    }
                    Label {
                        width: parent.width
                        text: qsTr("Episodes from")
                        color: sourceRow.highlighted ? Theme.highlightColor : Theme.primaryColor
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        maximumLineCount: 4
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: dialog.lost ? qsTr("Nothing chosen")
                                          : (core.listRuleSources(dialog.rules, 4) || qsTr("All podcasts"))
                    }
                }
                PageArrow {}
            }

            SectionHeader {
                text: qsTr("Only certain episodes (optional)")
            }
            Label {
                visible: !dialog.typing     // largest font: the field stays above the keyboard
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: implicitHeight + Theme.paddingMedium
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: dialog.podcasts.length + dialog.folders.length > 0 || dialog.lost
                      ? qsTr("Leave the fields empty to take every new episode of the podcasts and folders chosen.")
                      : qsTr("With all podcasts, a word is needed. If you choose certain podcasts or folders, the fields may stay empty.")
            }
            TextField {
                id: wordsField
                width: parent.width
                text: dialog.stored.words
                label: qsTr("With one of these words")
                placeholderText: qsTr("Words, e.g. climate, heat pump, AI")
                // Without word prediction: see FolderNameDialog
                inputMethodHints: Qt.ImhNoPredictiveText
                EnterKey.iconSource: "image://theme/icon-m-enter-next"
                EnterKey.onClicked: withoutField.focus = true
            }
            TextField {
                id: withoutField
                width: parent.width
                text: dialog.stored.without
                label: qsTr("Words to leave out")
                placeholderText: qsTr("Not with, e.g. trailer, repeat")
                inputMethodHints: Qt.ImhNoPredictiveText
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: focus = false
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Commas between the entries; several words in one entry belong together. Up to 3 letters count only as a whole word (\"AI\"), longer ones inside other words too.")
            }
            TextSwitch {
                id: descriptionSwitch
                text: qsTr("Also look in the description")
                description: qsTr("Else only in the title and the podcast name. Finds more, also episodes that only mention a word.")
                checked: dialog.stored.description === true
            }

            // (477)
            SectionHeader {
                text: qsTr("How many")
            }
            TextSwitch {
                id: newestSwitch
                text: qsTr("Keep only the newest episode of each podcast")
                description: qsTr("For news: when a newer one comes in, the older one leaves the list. It is not marked as played. Started episodes and those you added yourself stay.")
                checked: dialog.stored.newest === true
            }
        }
        VerticalScrollDecorator {}
    }
}
