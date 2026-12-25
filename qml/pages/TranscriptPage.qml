// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0
import harbour.sailcast 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (468) The transcript of an episode: read, follow the playback, jump by a tap, search.
//
// Following needs no switch: the list goes along with the voice. Scrolling by hand stops it; a
// bar at the bottom then leads back and says when the list goes back by itself (30 s without a
// touch, only while playing). "Stay here" ends the countdown until the way back is taken.
// This page loads only with a tap; by themselves transcripts come as chosen in the settings (474).
Page {
    id: page
    objectName: "transcriptPage"
    allowedOrientations: Orientation.All

    property int episodeId: -1
    // Opened from an episode of the playlist: playing goes on with the playlist
    property bool fromPlaylist: false
    // (469) Opened at a place of the episode (seconds, a bookmark); its paragraph is marked
    property real startAt: -1
    property int placeRow: -1
    // (474) Opened from the search in all transcripts: the word and the paragraph with it
    property string startSearch: ""
    property int startRow: -1
    // Nothing comes by itself here: the way to the setting is shown
    property bool ruleNever: false
    function refreshRule() {
        var own = core.transcriptRule(episode.podcastId || 0)
        ruleNever = ((episode.podcastId || 0) > 0 && own !== "" ? own : core.transcriptRule(0)) === "never"
    }
    // The menu of a paragraph is open: the list stays where it is
    property bool menuOpen: false

    readonly property var player: appWindow.player
    readonly property bool isCurrent: episodeId > 0 && player.episodeId === episodeId
    property var episode: ({})
    property var info: ({})
    property string error: ""
    property real loadedPart: 0     // 0..1, 0 = size not known

    readonly property bool readable: transcript.count > 0
    readonly property bool loading: info.state === "loading"

    function refreshInfo() {
        info = core.transcriptInfo(episodeId)
    }
    function load() {
        error = ""
        loadedPart = 0
        core.loadTranscript(episodeId)
    }
    function toAutomatic() {
        pageStack.push(Qt.resolvedUrl("SettingsDownloadsPage.qml"), { toTranscripts: true })
    }
    // (470) A file of the user: chosen, looked at, taken
    property string pendingPath: ""
    function chooseFile() {
        endSelection()
        remorse.cancel()        // a countdown must not delete the new one
        pageStack.push(filePicker)
    }
    onStatusChanged: {
        if (status === PageStatus.Active && pendingPath !== "") {
            openFile.start()
        }
    }
    Timer {
        id: openFile
        interval: 1         // not while the page's status is still changing
        onTriggered: {
            var path = pendingPath
            pendingPath = ""
            pageStack.push(Qt.resolvedUrl("TranscriptFileDialog.qml"), { episodeId: episodeId, path: path, info: info })
        }
    }
    Component {
        id: filePicker
        FilePickerPage {
            readonly property bool hidesPlayerBar: true
            // The sub-folder pages of the picker are the system's own: the flag covers them too
            Component.onCompleted: appWindow.cardPickerOpen = true
            Component.onDestruction: appWindow.cardPickerOpen = false
            nameFilters: ["*.srt", "*.vtt", "*.json", "*.txt", "*.html", "*.htm"]
            onSelectedContentPropertiesChanged: page.pendingPath = selectedContentProperties.filePath
        }
    }

    onEpisodeIdChanged: {
        episode = core.episode(episodeId)
        refreshInfo()
        refreshRule()
        refreshMarks()
    }
    // (478) Bookmarks and chapters stand in the text
    function refreshMarks() {
        transcript.bookmarks = episodeId > 0 ? core.bookmarks(episodeId) : []
        transcript.chapters = episodeId > 0 ? (core.episode(episodeId).chapters || []) : []
    }

    Connections {
        target: core
        onBookmarksChanged: if (episodeId <= 0 || episodeId === page.episodeId) page.refreshMarks()
        onEpisodeChanged: if (episodeId === page.episodeId) page.refreshMarks()
        onSettingsChanged: page.refreshRule()
        onTranscriptChanged: if (episodeId === page.episodeId) page.refreshInfo()
        onTranscriptProgress: {
            if (episodeId === page.episodeId) {
                page.loadedPart = total > 0 ? Math.min(1, received / total) : 0
            }
        }
        onTranscriptFailed: {
            if (episodeId !== page.episodeId) {
                return
            }
            // The stored one is still there: only a message
            if (page.readable) {
                appWindow.showMessage(error)
            } else {
                page.error = error
            }
        }
    }

    TranscriptModel {
        id: transcript
        episodeId: page.episodeId
        onContentChanged: {
            page.match = -1
            page.placeRow = -1
            page.menuOpen = false
            page.endSelection()
            page.error = ""
            page.mode = "follow"
            openTimer.restart()
        }
    }

    // --- Several paragraphs (470) ---

    // From the paragraph that was held to the one tapped last, always one piece. Meanwhile a tap
    // does not jump and the list does not follow; the playback goes on
    property int selectFrom: -1
    property int selectTo: -1
    readonly property bool selecting: selectFrom >= 0
    readonly property int firstSelected: Math.min(selectFrom, selectTo)
    readonly property int lastSelected: Math.max(selectFrom, selectTo)

    function startSelection(row) {
        leave()
        selectFrom = row
        selectTo = row
    }
    function endSelection() {
        selectFrom = -1
        selectTo = -1
        secondsLeft = waitSeconds
    }
    function selectedStart() {
        var start = transcript.startOf(firstSelected)
        return start >= 0 ? Math.floor(start / 1000) : -1
    }

    // --- Following ---

    // "follow", "away" (scrolled by hand, goes back by itself), "stay"
    property string mode: "follow"
    property int secondsLeft: 30
    readonly property int waitSeconds: 30
    property int currentRow: -1
    // "Back to 6:52" after a tap on a paragraph
    property int backTo: -1
    property bool placed: false     // the first position was taken

    // Where a jump leads (ms): the position of the player lags behind it for a moment
    property real target: -1
    property real targetSince: 0

    function updateRow() {
        if (target >= 0 && (Math.abs(player.positionMs - target) < 1500 || Date.now() - targetSince > 4000)) {
            target = -1
        }
        // A little ahead: the position comes once a second
        var at = target >= 0 ? target : player.positionMs + 300
        currentRow = isCurrent && transcript.timed ? transcript.rowAt(at) : -1
    }
    function aimAt(ms) {
        target = ms
        targetSince = Date.now()
    }
    onIsCurrentChanged: {
        updateRow()
        if (!isCurrent) {
            backTo = -1
        }
    }
    onCurrentRowChanged: {
        if (mode === "follow" && placed && !menuOpen && !selecting && !pullDown.active && !list.moving && !list.pressed) {
            showRow(currentRow, true)
        }
    }
    Connections {
        target: page.player
        onPositionMsChanged: page.updateRow()
    }

    // The row a third of the way down: what was said stays in view, more follows below
    function showRow(row, smooth) {
        if (row < 0 || row >= transcript.count) {
            return
        }
        glide.stop()
        var from = list.contentY
        list.positionViewAtIndex(row, ListView.Beginning)
        var top = list.originY
        var bottom = Math.max(top, list.originY + list.contentHeight - list.height)
        var to = Math.max(top, Math.min(bottom, list.contentY - Math.round(list.height * 0.28)))
        if (smooth && Math.abs(to - from) < list.height) {
            list.contentY = from
            glide.from = from
            glide.to = to
            glide.start()
        } else {
            list.contentY = to
        }
    }
    function followAgain() {
        mode = "follow"
        placeRow = -1
        updateRow()
        showRow(currentRow, true)
    }
    // The voice went on while the menu was open
    onMenuOpenChanged: {
        secondsLeft = waitSeconds
        if (!menuOpen && mode === "follow" && placed) {
            menuTimer.restart()
        }
    }
    Timer {
        id: menuTimer
        interval: 300       // the menu closes first
        onTriggered: if (page.mode === "follow" && !page.menuOpen) page.showRow(page.currentRow, true)
    }
    function leave() {
        glide.stop()
        backTo = -1
        markRow = -1
        if (transcript.timed && mode === "follow") {
            mode = "away"
        }
        secondsLeft = waitSeconds
    }

    function jump(row) {
        var start = transcript.startOf(row)
        if (start < 0) {
            return
        }
        var before = isCurrent ? player.position : -1
        list.focus = true       // closes the keyboard of the search
        placeRow = -1
        aimAt(start)
        player.playFrom(episodeId, start / 1000, fromPlaylist)
        if (!isCurrent) {
            target = -1     // not started: a question first, or the file is not there
            return
        }
        mode = "follow"
        updateRow()
        backTo = before
        if (before >= 0) {
            backTimer.restart()
        }
    }

    // Where the list opens: what is spoken, else where the episode was left
    Timer {
        id: openTimer
        interval: 1
        onTriggered: {
            if (!page.readable) {
                page.placed = false
                return
            }
            page.updateRow()
            var row = page.currentRow
            if (page.startSearch !== "") {
                page.openAtMatch()
                return
            }
            if (page.startAt >= 0 && transcript.timed) {
                // Not pulled away at once when the episode plays at another place
                row = transcript.rowAt(page.startAt * 1000 + 999)     // (474) whole seconds
                page.placeRow = row
                if (page.isCurrent && row !== page.currentRow) {
                    page.mode = "away"
                    page.secondsLeft = page.waitSeconds
                }
            } else if (row < 0 && !page.isCurrent && transcript.timed && page.episode.played !== true && page.episode.position > 0) {
                row = transcript.rowAt(page.episode.position * 1000)
            }
            if (row > 0) {
                page.showRow(row, false)
            } else {
                list.positionViewAtBeginning()
            }
            page.startAt = -1
            page.placed = true
        }
    }
    Timer {
        id: backTimer
        interval: 10000
        onTriggered: page.backTo = -1
    }
    Timer {
        // Paused, another page or app in front, a finger on the list: nothing moves
        running: page.mode === "away" && !page.menuOpen && !page.selecting && page.player.playing && page.isCurrent && !list.moving && !list.pressed
                 && !searchField.open && !pullDown.active && page.status === PageStatus.Active && Qt.application.active
        interval: 1000
        repeat: true
        onTriggered: {
            page.secondsLeft -= 1
            if (page.secondsLeft <= 0) {
                page.followAgain()
            }
        }
    }
    NumberAnimation {
        id: glide
        target: list
        property: "contentY"
        duration: 400
        easing.type: Easing.InOutQuad
    }
    onIsLandscapeChanged: if (placed && mode === "follow") openTimer.restart()

    // --- Bookmarks (478) ---

    readonly property int markCount: transcript.timed ? transcript.bookmarks.length : 0
    property int markRow: -1        // where the last tap led, while the list stays there
    function nextMark() {
        // Without one: from the top of the view on
        var from = markRow >= 0 ? markRow : list.indexAt(1, list.contentY + 1) - 1
        var row = transcript.nextMarkedRow(from)
        if (row < 0) {
            return
        }
        leave()
        placeRow = row
        markRow = row
        showRow(row, true)
    }

    // --- Search ---

    property int match: -1      // number of the match shown, from 0
    function showMatch(number) {
        if (transcript.matchCount === 0) {
            match = -1
            return
        }
        leave()     // the voice must not pull the list away from the match
        match = (number + transcript.matchCount) % transcript.matchCount
        showRow(transcript.matchRow(match), true)
    }
    // (474) The search field filled in, the list at the paragraph that was tapped. Nothing plays
    function openAtMatch() {
        var row = startRow
        searchField.open = true
        searchField.text = startSearch
        searchTimer.stop()
        startSearch = ""
        startRow = -1
        startAt = -1
        transcript.search = searchField.text
        placed = true
        leave()
        match = transcript.matchCount > 0 ? Math.max(0, transcript.matchFrom(Math.max(0, row))) : -1
        showRow(match >= 0 ? transcript.matchRow(match) : row, false)
    }
    function closeSearch() {
        searchField.open = false
        searchField.text = ""
        transcript.search = ""
        match = -1
        if (mode !== "follow") {
            secondsLeft = waitSeconds
        }
    }

    RemorsePopup { id: remorse }

    // The search stays above the list while it scrolls
    Item {
        id: searchBar
        anchors.top: parent.top
        // (475) not at the very edge of the screen
        anchors.topMargin: searchField.open ? Theme.paddingLarge : 0
        width: list.width
        height: searchField.open ? searchField.height + searchLine.height : 0
        visible: searchField.open
        z: 1

        SearchField {
            id: searchField
            property bool open: false
            width: parent.width
            placeholderText: qsTr("Search transcript")
            inputMethodHints: Qt.ImhNoPredictiveText
            onTextChanged: searchTimer.restart()
            EnterKey.iconSource: "image://theme/icon-m-enter-close"
            EnterKey.onClicked: focus = false
        }
        Timer {
            id: searchTimer
            interval: 250
            onTriggered: {
                if (!searchField.open) {
                    return
                }
                transcript.search = searchField.text
                // From the paragraph on that is at the top of the view
                var top = list.indexAt(1, list.contentY + 1)
                page.showMatch(Math.max(0, transcript.matchFrom(Math.max(0, top))))
            }
        }
        Item {
            id: searchLine
            anchors.top: searchField.bottom
            width: parent.width
            height: Theme.itemSizeExtraSmall
            Label {
                anchors {
                    left: parent.left
                    leftMargin: Theme.horizontalPageMargin
                    right: previousMatch.left
                    verticalCenter: parent.verticalCenter
                }
                truncationMode: TruncationMode.Fade
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: transcript.search === "" ? qsTr("In this episode")
                      : transcript.matchCount === 0 ? qsTr("Nothing found")
                      : qsTr("%1 of %2").arg(page.match + 1).arg(transcript.matchCount)
            }
            IconButton {
                id: previousMatch
                anchors.right: nextMatch.left
                anchors.verticalCenter: parent.verticalCenter
                enabled: transcript.matchCount > 1
                icon.source: "image://theme/icon-m-up"
                onClicked: page.showMatch(page.match - 1)
            }
            IconButton {
                id: nextMatch
                anchors.right: endSearch.left
                anchors.verticalCenter: parent.verticalCenter
                enabled: transcript.matchCount > 1
                icon.source: "image://theme/icon-m-down"
                onClicked: page.showMatch(page.match + 1)
            }
            // Not a second cross below the one that empties the field
            BackgroundItem {
                id: endSearch
                anchors.right: parent.right
                width: endLabel.width + Theme.horizontalPageMargin + Theme.paddingLarge
                height: parent.height
                onClicked: page.closeSearch()
                Label {
                    id: endLabel
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: Theme.fontSizeSmall
                    color: endSearch.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: qsTr("Done")
                }
            }
        }
    }

    SilicaListView {
        id: list
        // A finger on the list, also without moving it
        property bool pressed: false
        anchors {
            top: searchBar.bottom
            left: parent.left
            right: parent.right
            bottom: parent.bottom
            rightMargin: appWindow.playerPanelWidth
            bottomMargin: appWindow.playerBarHeight
        }
        clip: true
        model: transcript
        currentIndex: -1
        highlightFollowsCurrentItem: false
        cacheBuffer: height

        // Pulling the menu down is no scrolling away
        property bool _followed: false
        onDragStarted: {
            _followed = page.mode === "follow"
            page.leave()
            if (_followed && pullDown.active) {
                page.mode = "follow"
            }
        }
        onMovementEnded: page.secondsLeft = page.waitSeconds

        PullDownMenu {
            id: pullDown
            visible: (page.readable || page.info.stored === true) && !page.selecting
            onActiveChanged: {
                if (active && list._followed) {
                    page.mode = "follow"
                }
            }
            MenuItem {
                text: qsTr("Delete transcript")
                onClicked: remorse.execute(qsTr("Deleting transcript"), function() { core.removeTranscript(page.episodeId) })
            }
            MenuItem {
                enabled: !page.loading
                text: page.info.own === true ? qsTr("Use another file …") : qsTr("Use a file of your own …")
                onClicked: page.chooseFile()
            }
            MenuItem {
                visible: page.info.offered === true && page.info.own !== true
                enabled: !page.loading
                text: qsTr("Load again")
                onClicked: page.load()
            }
            MenuItem {
                visible: page.info.stored === true
                text: qsTr("Save as file")
                onClicked: core.saveTranscript(page.episodeId)
            }
            MenuItem {
                visible: page.readable
                text: qsTr("Search")
                onClicked: {
                    page.leave()
                    searchField.open = true
                    searchField.forceActiveFocus()
                }
            }
        }

        header: Column {
            width: list.width
            PageHeader {
                title: qsTr("Transcript")
                description: page.episode.title || ""
            }
            // Where it comes from; made by a machine most of the time
            Label {
                visible: page.readable
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                horizontalAlignment: Text.AlignRight
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: {
                    var parts = [page.info.own === true ? qsTr("Own file") : qsTr("From the podcast")]
                    if (page.info.language) parts.push(page.info.language)
                    parts.push(qsTr("may contain errors"))
                    return parts.join(" · ")
                }
            }
            TranscriptMarksLine {
                id: headerMarks
                visible: page.markCount > 0 && !page.selecting
                count: page.markCount
                onClicked: page.nextMark()
            }
            BackgroundItem {
                id: automaticLink
                visible: page.readable && page.ruleNever && page.info.own !== true
                width: parent.width
                height: Theme.itemSizeExtraSmall
                onClicked: page.toAutomatic()
                Label {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: Theme.fontSizeSmall
                    color: automaticLink.highlighted ? Theme.primaryColor : Theme.highlightColor
                    text: qsTr("Load automatically …")
                }
            }
            Item { visible: hint.visible; width: 1; height: Theme.paddingLarge }
            Label {
                id: hint
                visible: page.readable && (!transcript.timed || !page.isCurrent)
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: transcript.timed ? qsTr("Tap a paragraph to play the episode from there.")
                                       : qsTr("This transcript has no times: it does not follow the playback.")
            }

            Item { width: 1; height: Theme.paddingMedium }

            // Nothing to read yet: the offer, loading, an error
            Column {
                visible: !page.readable && !transcript.reading
                width: parent.width
                spacing: Theme.paddingLarge

                Item { width: 1; height: 1 }
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    color: Theme.highlightColor
                    text: page.loading ? qsTr("Loading the transcript …")
                          : page.error !== "" ? page.error
                          : transcript.broken ? qsTr("The stored transcript cannot be read.")
                          : page.info.offered === true
                            ? (page.info.language ? qsTr("The podcast offers a transcript of this episode (%1).").arg(page.info.language)
                                                  : qsTr("The podcast offers a transcript of this episode."))
                          : qsTr("There is no transcript of this episode.")
                }
                ProgressBar {
                    visible: page.loading
                    width: parent.width
                    indeterminate: page.loadedPart <= 0
                    value: page.loadedPart
                }
                Label {
                    visible: !page.loading && page.info.offered === true && page.error === ""
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("It is loaded from %1 and stays on the phone, so you can read it without a network.").arg(page.info.host || "")
                }
                ActionPill {
                    visible: page.loading || (page.info.offered === true && page.info.own !== true)
                    x: Theme.horizontalPageMargin
                    kind: page.loading ? "secondary" : "primary"
                    text: page.loading ? qsTr("Cancel") : page.error !== "" || transcript.broken ? qsTr("Try again")
                                                                                                 : qsTr("Load transcript")
                    onClicked: page.loading ? core.cancelTranscript(page.episodeId) : page.load()
                }
                BackgroundItem {
                    id: automaticOffer
                    visible: !page.loading && page.info.offered === true
                    width: parent.width
                    height: Theme.itemSizeExtraSmall
                    onClicked: page.toAutomatic()
                    Label {
                        x: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        font.pixelSize: Theme.fontSizeSmall
                        color: automaticOffer.highlighted ? Theme.primaryColor : Theme.highlightColor
                        text: qsTr("Load automatically …")
                    }
                }
                // (470) The other way; the only one without an offer of the podcast
                Label {
                    visible: ownFile.visible
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: (page.info.offered === true ? qsTr("Or a file of your own, for example made with Speech Note.")
                                                      : qsTr("You can use a file of your own, for example made with Speech Note."))
                          + " " + qsTr("With SRT or WebVTT the text follows the playback; plain text, HTML and JSON can be read too.")
                }
                ActionPill {
                    id: ownFile
                    visible: !page.loading
                    x: Theme.horizontalPageMargin
                    kind: page.info.offered === true ? "secondary" : "primary"
                    text: qsTr("Choose file …")
                    onClicked: page.chooseFile()
                }
            }
        }

        // Room for the bar: it lies over the end of the list
        footer: Item {
            width: list.width
            height: Math.max(Theme.itemSizeMedium, page.selecting ? selectBar.height : 0) + Theme.paddingLarge
        }

        delegate: ListItem {
            id: row
            readonly property bool spoken: index === page.currentRow
            readonly property bool chosen: (searchField.open && match && transcript.matchRow(page.match) === index)
                                           || index === page.placeRow
            width: list.width
            readonly property bool selected: page.selecting && index >= page.firstSelected && index <= page.lastSelected
            contentHeight: textColumn.height
            readonly property var markList: marks || []
            // (478) The second voice stands a little to the right
            readonly property real indent: voice === 1 ? Theme.paddingLarge * 1.5 : 0
            openMenuOnPressAndHold: !page.selecting
            onClicked: {
                if (page.selecting) {
                    page.selectTo = index
                } else {
                    page.jump(index)     // does nothing without times
                }
            }
            onMenuOpenChanged: page.menuOpen = menuOpen
            // (469) Built when it is opened
            menu: Component {
                ContextMenu {
                    MenuItem {
                        visible: startMs >= 0
                        text: qsTr("Set bookmark here")
                        onClicked: appWindow.addTranscriptBookmark(page.episodeId, Math.floor(startMs / 1000), body)
                    }
                    MenuItem {
                        text: qsTr("Copy paragraph")
                        onClicked: {
                            Clipboard.text = body
                            appWindow.showMessage(qsTr("Copied"))
                        }
                    }
                    MenuItem {
                        text: qsTr("Share paragraph …")
                        onClicked: appWindow.shareText(core.transcriptShareText(page.episodeId,
                                       startMs >= 0 ? Math.floor(startMs / 1000) : -1, speaker, body),
                                       qsTr("Share paragraph"))
                    }
                    MenuItem {
                        text: qsTr("Select several …")
                        onClicked: page.startSelection(index)
                    }
                    // (478) The bookmarks of this paragraph; the time only when there are several
                    Repeater {
                        model: row.markList
                        MenuItem {
                            text: qsTr("Rename / note") + (row.markList.length > 1 ? " (" + TimeFormat.clock(modelData.position) + ")" : "")
                            onClicked: appWindow.editBookmark(modelData)
                        }
                    }
                    Repeater {
                        model: row.markList
                        MenuItem {
                            text: qsTr("Delete bookmark") + (row.markList.length > 1 ? " (" + TimeFormat.clock(modelData.position) + ")" : "")
                            onClicked: appWindow.remorseDeleteBookmark(modelData.bookmarkId)
                        }
                    }
                }
            }
            onPressed: {
                list.pressed = true
                glide.stop()
            }
            onReleased: list.pressed = false
            onCanceled: list.pressed = false

            Rectangle {
                visible: row.selected
                width: parent.width
                height: textColumn.height
                color: Theme.rgba(Theme.highlightBackgroundColor, 0.35)
            }

            Column {
                id: textColumn
                width: parent.width

                // (478) The chapter that begins here
                Label {
                    visible: chapter !== ""
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    height: implicitHeight + 2 * Theme.paddingLarge
                    verticalAlignment: Text.AlignBottom
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeLarge
                    font.family: Theme.fontFamilyHeading
                    color: Theme.highlightColor
                    text: chapter
                }
                Item {
                    width: 1
                    // (478) Most of it between two speakers, a little between paragraphs
                    height: turn && speaker !== "" ? Theme.paddingLarge * 1.5
                          : head || startMs < 0 ? Theme.paddingMedium : Theme.paddingSmall
                }
                // (478) The name only when the speaker changes; the time small at the right
                Item {
                    visible: head
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    height: Math.max(nameLabel.visible ? nameLabel.height : 0, timeLabel.height)
                    Label {
                        id: nameLabel
                        visible: turn && speaker !== ""
                        x: row.indent
                        width: parent.width - x - timeLabel.width - Theme.paddingMedium
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeSmall
                        font.bold: true
                        color: voice === 1 ? Theme.secondaryHighlightColor : Theme.highlightColor
                        text: speaker
                    }
                    Label {
                        id: timeLabel
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: row.spoken || row.highlighted ? Theme.highlightColor : Theme.secondaryColor
                        text: startMs >= 0 ? TimeFormat.clock(startMs / 1000) : ""
                    }
                }
                Item {
                    width: parent.width
                    height: textLabel.height + 2 * Theme.paddingSmall

                    // What is spoken: a coloured area and a bar at the edge, not the colour alone
                    Rectangle {
                        anchors.fill: parent
                        visible: row.spoken || row.chosen
                        color: Theme.rgba(Theme.highlightColor, row.spoken ? 0.2 : 0.1)
                        Rectangle {
                            visible: row.spoken
                            width: Theme.paddingSmall
                            height: parent.height
                            color: Theme.highlightColor
                        }
                    }
                    Label {
                        id: textLabel
                        x: Theme.horizontalPageMargin + row.indent
                        y: Theme.paddingSmall
                        width: parent.width - 2 * Theme.horizontalPageMargin - row.indent
                        wrapMode: Text.Wrap
                        lineHeight: 1.1
                        color: row.highlighted ? Theme.highlightColor : Theme.primaryColor
                        textFormat: match ? Text.StyledText : Text.PlainText
                        text: match ? transcript.marked(body, "" + Theme.highlightColor) : body
                    }
                }
                // (478) Its bookmarks: the ribbon, name (else the time) and note
                Repeater {
                    model: row.markList
                    Item {
                        x: Theme.horizontalPageMargin + row.indent
                        width: textColumn.width - 2 * Theme.horizontalPageMargin - row.indent
                        height: markLabel.height + Theme.paddingSmall
                        BookmarkIcon {
                            id: markIcon
                            y: Theme.paddingSmall / 2
                            width: Theme.iconSizeExtraSmall * 0.8
                            filled: true
                            color: Theme.highlightColor
                        }
                        Label {
                            id: markLabel
                            anchors {
                                left: markIcon.right
                                leftMargin: Theme.paddingSmall
                                right: parent.right
                            }
                            wrapMode: Text.Wrap
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryHighlightColor
                            text: (modelData.title !== "" ? modelData.title : TimeFormat.clock(modelData.position))
                                  + (modelData.note !== "" ? "\n" + modelData.note : "")
                        }
                    }
                }
            }
        }

        VerticalScrollDecorator {}
    }

    // (478) The same line at the top once the one above the text is out of view
    TranscriptMarksLine {
        anchors.top: list.top
        width: list.width
        floating: true
        visible: page.markCount > 0 && page.readable && !page.selecting && !pullDown.active && list.contentY > list.originY + list.headerItem.height
        count: page.markCount
        onClicked: page.nextMark()
    }

    BusyIndicator {
        anchors.centerIn: list
        size: BusyIndicatorSize.Large
        running: transcript.reading && !page.readable
    }

    // The way back to what is spoken, or to the place before a jump
    Item {
        id: bar
        readonly property bool goBack: page.backTo >= 0
        readonly property bool wanted: page.readable && page.isCurrent && !page.selecting && !searchField.open && !pullDown.active
                                       && (goBack || (page.mode !== "follow" && page.currentRow >= 0))
        anchors.bottom: list.bottom
        width: list.width
        height: Math.max(Theme.itemSizeSmall, barText.height + 2 * Theme.paddingMedium)
        opacity: wanted ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { FadeAnimation {} }

        Rectangle {
            anchors.fill: parent
            color: Theme.highlightDimmerColor
            Rectangle {
                anchors.fill: parent
                color: Theme.rgba(Theme.highlightBackgroundColor, 0.25)
            }
        }
        BackgroundItem {
            id: barTouch
            anchors.fill: parent
            enabled: bar.wanted
            onClicked: {
                if (bar.goBack) {
                    var seconds = page.backTo
                    page.backTo = -1
                    page.aimAt(seconds * 1000)
                    page.player.seek(seconds)
                }
                page.followAgain()
            }
        }
        Column {
            id: barText
            anchors {
                left: parent.left
                leftMargin: Theme.horizontalPageMargin
                right: stay.visible ? stay.left : parent.right
                rightMargin: Theme.paddingMedium
                verticalCenter: parent.verticalCenter
            }
            Label {
                width: parent.width
                truncationMode: TruncationMode.Fade
                font.pixelSize: Theme.fontSizeSmall
                color: barTouch.highlighted ? Theme.highlightColor : Theme.primaryColor
                text: bar.goBack ? qsTr("Back to %1").arg(TimeFormat.clock(page.backTo)) : qsTr("Jump to current position")
            }
            Label {
                visible: !bar.goBack && page.mode === "away" && page.player.playing
                width: parent.width
                truncationMode: TruncationMode.Fade
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Jumping there in %1 s").arg(page.secondsLeft)
            }
        }
        ActionPill {
            id: stay
            visible: !bar.goBack && page.mode === "away" && page.player.playing
            anchors {
                right: parent.right
                rightMargin: Theme.horizontalPageMargin
                verticalCenter: parent.verticalCenter
            }
            text: qsTr("Stay here")
            onClicked: page.mode = "stay"
        }
    }

    // (470) What to do with the selected paragraphs
    Item {
        id: selectBar
        anchors.bottom: list.bottom
        width: list.width
        height: selectColumn.height + 2 * Theme.paddingMedium
        opacity: page.selecting ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { FadeAnimation {} }

        Rectangle {
            anchors.fill: parent
            color: Theme.highlightDimmerColor
            Rectangle {
                anchors.fill: parent
                color: Theme.rgba(Theme.highlightBackgroundColor, 0.25)
            }
        }
        MouseArea { anchors.fill: parent }      // no tap reaches the paragraph below

        Column {
            id: selectColumn
            enabled: page.selecting     // not while the bar fades out
            y: Theme.paddingMedium
            width: parent.width

            Item {
                width: parent.width
                height: Math.max(endSelect.height, selectLabels.height)
                Column {
                    id: selectLabels
                    anchors {
                        left: parent.left
                        leftMargin: Theme.horizontalPageMargin
                        right: endSelect.left
                        verticalCenter: parent.verticalCenter
                    }
                    Label {
                        width: parent.width
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeSmall
                        text: {
                            var n = page.selecting ? page.lastSelected - page.firstSelected + 1 : 1
                            var length = page.selecting ? transcript.lengthOf(page.firstSelected, page.lastSelected) : 0
                            return qsTr("%n paragraphs", "", n) + (length > 0 ? " · " + TimeFormat.clock(length / 1000) : "")
                        }
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                        text: selectionCopied.running ? qsTr("Copied") : qsTr("Tap where the selection ends")
                        Timer {
                            id: selectionCopied     // here: a notice would cover the buttons
                            interval: 2500
                        }
                    }
                }
                BackgroundItem {
                    id: endSelect
                    anchors.right: parent.right
                    width: endSelectLabel.width + Theme.horizontalPageMargin + Theme.paddingLarge
                    height: Theme.itemSizeExtraSmall
                    onClicked: page.endSelection()
                    Label {
                        id: endSelectLabel
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        font.pixelSize: Theme.fontSizeSmall
                        color: endSelect.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: qsTr("Done")
                    }
                }
            }
            Flow {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingMedium
                ActionPill {
                    text: qsTr("Copy")
                    onClicked: {
                        Clipboard.text = transcript.textOf(page.firstSelected, page.lastSelected)
                        selectionCopied.restart()
                    }
                }
                ActionPill {
                    text: qsTr("Share …")
                    onClicked: appWindow.shareTranscript(page.episodeId, page.selectedStart(),
                                                         transcript.textOf(page.firstSelected, page.lastSelected))
                }
                ActionPill {
                    visible: transcript.timed
                    text: qsTr("Bookmark")
                    onClicked: {
                        appWindow.addTranscriptBookmark(page.episodeId, page.selectedStart(),
                                                        transcript.textOf(page.firstSelected, page.lastSelected, true))
                        page.endSelection()
                    }
                }
            }
        }
    }
}
