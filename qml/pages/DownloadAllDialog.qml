// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// "Folgen herunterladen" (podcast settings; 143 all at once, since 159 with
// a choice): the episodes not downloaded yet - all or only the unplayed
// ones - grouped by season (when the feed has two or more) or by month /
// year; a tap on a group header selects or clears the whole group, a tap on
// an episode only that one. At first everything shown is selected. Size as
// declared in the feed (often incomplete). Without Wi-Fi ("only on Wi-Fi")
// a note, as in the archive dialog; accepting loads them anyway.
// (477) Also "Download all" of the playlist or an own list (listId >= 0): in its order, without
// groups, each with its podcast; with the free space.
Dialog {
    // (338) No player bar here (choice/settings-like page, PlayerBar.isHiddenPage)
    readonly property bool hidesPlayerBar: true
    id: dialog
    objectName: "downloadAllDialog"
    property int podcastId: 0
    property string podcastTitle: ""

    property int listId: -1             // (477) 0 = the playlist
    readonly property bool ofList: listId >= 0

    property var candidates: []
    property var storage: ({})
    readonly property int unplayedCount: countUnplayed()
    property bool unplayedOnly: !ofList && unplayedCount > 0 && unplayedCount < candidates.length
    readonly property var shown: shownOf(candidates, unplayedOnly)
    // Episode id -> true
    property var selected: ({})

    function countUnplayed() {
        var n = 0
        for (var i = 0; i < candidates.length; i++) {
            if (!candidates[i].played) {
                n++
            }
        }
        return n
    }

    function shownOf(list, onlyUnplayed) {
        var result = []
        for (var i = 0; i < list.length; i++) {
            if (!onlyUnplayed || !list[i].played) {
                result.push(list[i])
            }
        }
        return result
    }

    function selectAll(on) {
        var map = {}
        for (var i = 0; on && i < shown.length; i++) {
            map[shown[i].id] = true
        }
        selected = map
    }

    function toggle(id) {
        var map = {}
        for (var key in selected) {
            map[key] = selected[key]
        }
        map[id] = !map[id]
        selected = map
    }

    // A whole group: all selected -> none, else all
    function groupState(section) {
        var all = true
        var any = false
        for (var i = 0; i < shown.length; i++) {
            if (shown[i].section === section) {
                if (selected[shown[i].id]) {
                    any = true
                } else {
                    all = false
                }
            }
        }
        return all ? 2 : (any ? 1 : 0)
    }

    function toggleGroup(section) {
        var on = groupState(section) !== 2
        var map = {}
        for (var key in selected) {
            map[key] = selected[key]
        }
        for (var i = 0; i < shown.length; i++) {
            if (shown[i].section === section) {
                map[shown[i].id] = on
            }
        }
        selected = map
    }

    readonly property var chosen: chosenOf(shown, selected)
    function chosenOf(list, map) {
        var ids = []
        for (var i = 0; i < list.length; i++) {
            if (map[list[i].id]) {
                ids.push(list[i].id)
            }
        }
        return ids
    }
    readonly property var chosenSum: {
        var sum = { bytes: 0, unknown: 0, phone: false, card: false }
        for (var i = 0; i < shown.length; i++) {
            if (selected[shown[i].id]) {
                sum.bytes += shown[i].size
                sum.unknown += shown[i].size > 0 ? 0 : 1
                if (shown[i].card === true) {
                    sum.card = true
                } else {
                    sum.phone = true
                }
            }
        }
        return sum
    }
    readonly property real chosenBytes: chosenSum.bytes
    function sizeText(bytes) {
        return TimeFormat.size(bytes, qsTr("%1 MB"), qsTr("%1 GB"))
    }

    onUnplayedOnlyChanged: selectAll(true)
    // Read once: a download that ends meanwhile does not change the choice
    Component.onCompleted: {
        candidates = ofList ? core.listDownloadCandidates(listId) : core.downloadCandidates(podcastId)
        if (ofList) {
            storage = core.downloadStats()
        }
        selectAll(true)
        askMobile = !core.downloadAllowed()
        if (askMobile) {
            acceptDestinationAction = PageStackAction.Replace
            acceptDestination = Qt.resolvedUrl("MobileDataDialog.qml")
        }
    }

    canAccept: chosen.length > 0
    // (478) "Only on Wi-Fi" without Wi-Fi: "Download" asks on a page of its own
    property bool askMobile: false
    onAccepted: {
        if (askMobile) {
            var next = acceptDestinationInstance
            var megabytes = Math.round(chosenBytes / 1048576)
            next.message = megabytes > 0
                    ? qsTr("Download %n episodes over mobile data? (about %1 MB)", "", chosen.length).arg(megabytes)
                    : qsTr("Download %n episodes over mobile data?", "", chosen.length)
            next.downloadList = ofList ? listId : -1
            next.downloadIds = chosen
        } else if (ofList) {
            core.downloadList(listId, chosen)
        } else {
            core.downloadEpisodes(chosen)
        }
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        anchors.bottomMargin: appWindow.playerBarHeight
        anchors.rightMargin: appWindow.playerPanelWidth
        clip: true
        quickScroll: true
        model: dialog.shown
        // (176) Opens at the top with the dialog header: no current item
        // (ListView keeps item 0 in view while the header grows), the top
        // kept until the user moves the list - as FolderPickerDialog (66)
        currentIndex: -1
        property bool _keepTop: true
        onMovementStarted: _keepTop = false
        onContentHeightChanged: if (_keepTop) positionViewAtBeginning()
        onOriginYChanged: if (_keepTop) positionViewAtBeginning()
        Component.onCompleted: positionViewAtBeginning()

        header: Column {
            width: list.width
            spacing: Theme.paddingSmall

            DialogHeader {
                title: qsTr("Download episodes")
                acceptText: qsTr("Download")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: dialog.podcastTitle
            }

            // All or only the unplayed ones; select all / none
            Flow {
                visible: dialog.candidates.length > 0 && !dialog.ofList
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                Chip {
                    text: qsTr("Unplayed only")
                    on: dialog.unplayedOnly
                    onClicked: dialog.unplayedOnly = true
                }
                Chip {
                    text: qsTr("All episodes")
                    on: !dialog.unplayedOnly
                    onClicked: dialog.unplayedOnly = false
                }
            }

            // (246) All / none as two chips, as in the mark-played dialog
            // (one chip changed its text between "Select all" and "Select none")
            Flow {
                visible: dialog.shown.length > 1
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingSmall
                Chip {
                    text: qsTr("Select all")
                    on: dialog.shown.length > 0 && dialog.chosen.length === dialog.shown.length
                    onClicked: dialog.selectAll(true)
                }
                Chip {
                    text: qsTr("Select none")
                    on: dialog.chosen.length === 0
                    onClicked: dialog.selectAll(false)
                }
            }

            Label {
                visible: dialog.candidates.length > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: {
                    var text = qsTr("%1 of %2 selected").arg(dialog.chosen.length).arg(dialog.shown.length)
                    if (dialog.chosenBytes > 0) {
                        text += " · " + qsTr("about %1").arg(dialog.sizeText(dialog.chosenBytes))
                    }
                    if (dialog.ofList) {
                        if (dialog.chosenSum.unknown > 0) {
                            text += " · " + qsTr("size of %n unknown", "", dialog.chosenSum.unknown)
                        }
                        if (dialog.chosenSum.phone && dialog.storage.free > 0) {
                            text += "\n" + qsTr("Free on the phone: %1").arg(dialog.sizeText(dialog.storage.free))
                        }
                        if (dialog.chosenSum.card && dialog.storage.cardFree > 0) {
                            text += "\n" + qsTr("Free on the memory card: %1").arg(dialog.sizeText(dialog.storage.cardFree))
                        }
                    }
                    return text
                }
            }

            Label {
                visible: dialog.candidates.length > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: dialog.ofList ? qsTr("A few load at a time. A tap on \"Downloading\" above the list stops them.")
                      : qsTr("Tap a group to select or clear all its episodes. Episodes already downloaded are not listed. The downloads are queued, a few load at a time; they can be cancelled on the downloads page.")
            }

            Label {
                visible: !core.downloadAllowed() && dialog.candidates.length > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("No Wi-Fi connection – you are asked before the episodes load over mobile data.")
            }
            Item { width: 1; height: Theme.paddingSmall }
        }

        section.property: dialog.ofList ? "" : "section"
        // The group: tap selects or clears all its episodes
        section.delegate: BackgroundItem {
            id: groupItem
            width: list.width
            height: Theme.itemSizeSmall
            readonly property int state_: dialog.groupState(section)
            onClicked: dialog.toggleGroup(section)
            Label {
                anchors.left: parent.left
                anchors.leftMargin: Theme.horizontalPageMargin
                anchors.right: groupMark.left
                anchors.rightMargin: Theme.paddingMedium
                anchors.verticalCenter: parent.verticalCenter
                truncationMode: TruncationMode.Fade
                text: section
                color: Theme.highlightColor
                font.pixelSize: Theme.fontSizeSmall
            }
            Label {
                id: groupMark
                anchors.right: parent.right
                anchors.rightMargin: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: groupItem.state_ === 2 ? qsTr("all") : (groupItem.state_ === 1 ? qsTr("some") : qsTr("none"))
            }
        }

        delegate: TextSwitch {
            width: list.width
            automaticCheck: false
            checked: dialog.selected[modelData.id] === true
            text: modelData.title
            description: {
                var parts = dialog.ofList ? [modelData.podcast] : []
                if (modelData.published > 0) {
                    parts.push(TimeFormat.shortDate(modelData.published))
                }
                if (modelData.duration > 0) {
                    parts.push(TimeFormat.length(modelData.duration, qsTr("%1 h %2 min"), qsTr("%1 min")))
                }
                if (modelData.size > 0) {
                    parts.push(TimeFormat.size(modelData.size, qsTr("%1 MB"), qsTr("%1 GB")))
                }
                if (modelData.played) {
                    parts.push(qsTr("played"))
                }
                return parts.join(" · ")
            }
            onClicked: dialog.toggle(modelData.id)
        }

        ViewPlaceholder {
            enabled: dialog.candidates.length === 0
            text: qsTr("All episodes are downloaded already.")
        }

        VerticalScrollDecorator {}
    }
}
