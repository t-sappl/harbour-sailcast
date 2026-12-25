// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../TimeFormat.js" as TimeFormat
import "../"

// Settings → Playback (88): after an episode, smart resume, skip times;
// lock screen and cover buttons (83, 87).
Page {
    id: page
    objectName: "settingsPlaybackPage"

    readonly property var skipOptions: [10, 15, 20, 30, 45, 60, 90]
    // (254) Same steps as the player's speed choices
    readonly property var speedOptions: [0.8, 0.9, 1.0, 1.1, 1.2, 1.3, 1.5, 1.75, 2.0]
    function speedText(value) {
        var decimals = Math.round(value * 100) % 10 === 0 ? 1 : 2
        return Number(value).toLocaleString(Qt.locale(), "f", decimals) + "×"
    }
    // After an episode that was not started from the playlist (24)
    readonly property var afterSingleOptions: ["load", "play", "stop", "podcast"]
    readonly property var smartResumeOptions: [0, 5, 10, 20, 30]
    // (252) Count as played when that little is left
    readonly property var countPlayedOptions: [0, 15, 30, 60, 120]
    // The two lock screen / headset buttons (99)
    readonly property var remotePrevOptions: ["chapter", "back"]
    readonly property var remoteNextOptions: ["chapters", "episodes", "forward"]
    // Second button of the app cover (87)
    readonly property var coverButtonOptions: ["next", "back", "forward", "sleep", "bookmark"]

    function setCoverButton(value) {
        appWindow.player.coverButton = value
        core.setSetting("player.coverButton", value)
    }

    function setRemotePrev(value) {
        appWindow.player.remotePrev = value
        core.setSetting("player.remotePrev", value)
    }

    function setRemoteNext(value) {
        appWindow.player.remoteNextAction = value
        core.setSetting("player.remoteNext", value)
    }

    // (412) Opened from the player bar's "By itself …" line: starts at the sleep timer
    // (413) ... and is there from the first frame: the position is set whenever the layout
    // moves the sleep header or the content height (before the page slides in), not only
    // at "Activating" - the page was seen scrolling down from the top
    property bool scrollToSleep: false
    function placeAtSleep() {
        if (!scrollToSleep || playbackFlick.dragging || playbackFlick.flicking) {
            return
        }
        playbackFlick.contentY = Math.max(0, Math.min(sleepHeader.y - Theme.paddingLarge,
                                                      playbackFlick.contentHeight - playbackFlick.height))
    }
    Component.onCompleted: {
        placeAtSleep()
        measureWindowX()
    }
    onWidthChanged: measureWindowX()
    onStatusChanged: {
        if ((status === PageStatus.Activating || status === PageStatus.Active) && scrollToSleep) {
            placeAtSleep()
            if (status === PageStatus.Active) {
                scrollToSleep = false       // set once more: the texts above may have wrapped by now
            }
        }
    }
    Connections {
        target: playbackFlick
        onContentHeightChanged: page.placeAtSleep()
    }
    Connections {
        target: sleepHeader
        onYChanged: page.placeAtSleep()
    }

    // (417) "Off until …" with "On again" under the switch (the switch says
    // "on" while it is stopped by hand for the window)
    property int settingsRev: 0
    Connections {
        target: core
        onSettingsChanged: page.settingsRev++
    }
    // (417, review) the window can end while the page is open: looked at again each minute
    Timer {
        interval: 60000
        repeat: true
        running: page.status === PageStatus.Active && page.sleepDismissedUntil > 0
        onTriggered: page.settingsRev++
    }
    readonly property real sleepDismissedUntil: settingsRev >= 0 && sleepAutoSwitch.checked
                                                ? appWindow.sleepTimer._dismissedUntil() : 0
    function clockOf(ms) {
        var d = new Date(ms)
        var h = d.getHours()
        var m = d.getMinutes()
        return (h < 10 ? "0" : "") + h + ":" + (m < 10 ? "0" : "") + m
    }

    // (414) The time window belongs to the switch above: it lines up with the switch's
    // text (not the page margin). The position is read from the label inside the
    // TextSwitch; if it is not found, the usual width of the switch is used.
    property real windowX: Theme.horizontalPageMargin + Theme.itemSizeExtraSmall
    function findSwitchLabel(item, text, depth) {
        for (var i = 0; i < item.children.length; ++i) {
            var child = item.children[i]
            if (child.text !== undefined && child.text === text && child.wrapMode !== undefined) {
                return child
            }
            if (depth > 0) {
                var found = findSwitchLabel(child, text, depth - 1)
                if (found) {
                    return found
                }
            }
        }
        return null
    }
    function measureWindowX() {
        var label = findSwitchLabel(sleepAutoSwitch, sleepAutoSwitch.text, 2)
        if (label) {
            var x = label.mapToItem(sleepAutoSwitch, 0, 0).x
            if (x > Theme.horizontalPageMargin && x < page.width / 2) {
                windowX = x
            }
        }
    }

    // (409) Sleep timer by itself: window and duration (minutes after midnight)
    property int sleepFrom: windowMinutes("sleep.autoFrom", 22 * 60)
    property int sleepTo: windowMinutes("sleep.autoTo", 6 * 60)
    property int sleepMinutes: appWindow.sleepTimer.autoMinutes()
    property bool sleepMinutesSet: core.setting("sleep.autoMinutes", "") !== ""
    // (412) Length of the window in minutes: from = to is empty, over midnight
    // wraps; 1439 is the longest
    readonly property int windowLength: sleepFrom === sleepTo ? 0
                                        : (sleepTo > sleepFrom ? sleepTo - sleepFrom : 1440 - sleepFrom + sleepTo)
    readonly property bool windowWarning: windowLength === 0 || windowLength >= 1380
    readonly property string windowText: {
        if (windowLength === 0) {
            return qsTr("From and Until are the same: the timer never starts by itself.")
        }
        var length = hoursText(windowLength)
        if (windowLength >= 1380) {
            return qsTr("Almost all day (%1)").arg(length)
        }
        return sleepTo > sleepFrom ? qsTr("Same day, %1 long").arg(length) : qsTr("Overnight, %1 long").arg(length)
    }
    // "8 h", "23 h 59 min"
    function hoursText(minutes) {
        var h = Math.floor(minutes / 60)
        var m = minutes % 60
        return m === 0 ? qsTr("%1 h").arg(h) : (h === 0 ? qsTr("%1 min").arg(m) : qsTr("%1 h %2 min").arg(h).arg(m))
    }
    function windowMinutes(key, fallback) {
        var v = parseInt(core.setting(key, ""))
        return (isNaN(v) || v < 0 || v >= 1440) ? fallback : v
    }
    function clockText(minutes) {
        return TimeFormat.clockOfDay(minutes)
    }
    function durationText(minutes) {
        return minutes >= 60 && minutes % 60 === 0 ? qsTr("%n h", "", minutes / 60)
             : minutes > 60 ? qsTr("%1 h %2 min").arg(Math.floor(minutes / 60)).arg(minutes % 60)
                            : qsTr("%n min", "", minutes)
    }
    // key: "sleep.autoFrom" / "sleep.autoTo"
    function pickClock(key, current, done) {
        scrollKeeper.remember()     // (410) the page stays where it is
        var dialog = pageStack.push("Sailfish.Silica.TimePickerDialog", {
                                        hourMode: DateTime.TwentyFourHours,
                                        hour: Math.floor(current / 60),
                                        minute: current % 60
                                    })
        dialog.accepted.connect(function() {
            var minutes = dialog.hour * 60 + dialog.minute
            core.setSetting(key, "" + minutes)
            core.setSetting("sleep.dismissedUntil", "0")    // (409, review) a new window: a new start
            done(minutes)
        })
    }

    function indexOf(list, value, fallback) {
        var i = list.indexOf(value)
        return i >= 0 ? i : fallback
    }

    // (410) Back from a time picker the page stayed on top / jumped
    ScrollKeeper {
        id: scrollKeeper
        flick: playbackFlick
        page: page
        name: "settings playback"
    }

    SilicaFlickable {
        id: playbackFlick
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Playback and playlist")
            }

            SectionHeader { text: qsTr("Playback") }

            // (326, settings restructured) Order: the everyday settings first,
            // then the playlist (from this page before), the finer points, the
            // buttons. "Download playlist episodes" stays in Downloads (all
            // automatic downloads in one place).
            // (254, forum 5 Nov: "I cannot find where I set 2x") The global
            // speed was only in the player; the podcast settings say "as set
            // globally (2.0×)" and pointed nowhere. Same setting (player.rate)
            // as the player's speed button; a podcast with its own speed keeps it.
            ComboBox {
                label: qsTr("Speed")
                description: qsTr("For all podcasts without their own speed (podcast settings).")
                currentIndex: page.indexOf(page.speedOptions, appWindow.player.globalRate, 2)
                menu: ContextMenu {
                    Repeater {
                        model: page.speedOptions
                        MenuItem {
                            text: page.speedText(modelData)
                            onClicked: {
                                appWindow.player.globalRate = modelData
                                core.setSetting("player.rate", "" + modelData)
                            }
                        }
                    }
                }
            }

            // Skip times side by side (44)
            Row {
                width: parent.width

                ComboBox {
                    width: parent.width / 2
                    label: qsTr("Skip back")
                    currentIndex: page.indexOf(page.skipOptions, appWindow.player.skipBackSeconds, 3)
                    menu: ContextMenu {
                        Repeater {
                            model: page.skipOptions
                            MenuItem {
                                text: qsTr("%n s", "", modelData)
                                onClicked: {
                                    appWindow.player.skipBackSeconds = modelData
                                    core.setSetting("player.skipBack", String(modelData))
                                }
                            }
                        }
                    }
                }

                ComboBox {
                    width: parent.width / 2
                    label: qsTr("Skip forward")
                    currentIndex: page.indexOf(page.skipOptions, appWindow.player.skipForwardSeconds, 3)
                    menu: ContextMenu {
                        Repeater {
                            model: page.skipOptions
                            MenuItem {
                                text: qsTr("%n s", "", modelData)
                                onClicked: {
                                    appWindow.player.skipForwardSeconds = modelData
                                    core.setSetting("player.skipForward", String(modelData))
                                }
                            }
                        }
                    }
                }
            }

            // Smart resume (53)
            ComboBox {
                label: qsTr("Rewind after a long pause")
                description: qsTr("After more than 5 minutes of pause, playback continues a little earlier.")
                currentIndex: page.indexOf(page.smartResumeOptions, parseInt(core.setting("player.smartResume", "10")), 2)
                menu: ContextMenu {
                    Repeater {
                        model: page.smartResumeOptions
                        MenuItem {
                            text: modelData > 0 ? qsTr("%n s", "", modelData) : qsTr("Off")
                            onClicked: core.setSetting("player.smartResume", "" + modelData)
                        }
                    }
                }
            }

            SectionHeader { text: qsTr("Playlist") }

            // (460) "Add new episodes to the playlist" is a setting of each podcast: here the
            // sum, so it is not forgotten
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("New episodes go to the playlist by themselves for %1 of %2 podcasts. Set it in each podcast's settings.")
                      .arg(core.podcastsWithSetting("autoAdd")).arg(core.podcastChoice("autoAdd", "end", false).total || 0)
            }
            Item { width: 1; height: Theme.paddingMedium }

            // (276) The playlist button of the rows
            ComboBox {
                label: qsTr("Add to the playlist")
                description: core.setting("playlist.sortKeep", "0") === "1" && core.setting("playlist.sortMode", "") !== ""
                             ? qsTr("Not while the playlist is kept sorted: the sorting decides the place.")
                             : qsTr("Where the playlist button puts an episode. Several taps in a row reverse the order with \"Next\".")
                currentIndex: core.setting("playlist.addTo", "end") === "next" ? 1 : 0
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("To the end of the playlist")
                        onClicked: core.setSetting("playlist.addTo", "end")
                    }
                    MenuItem {
                        text: qsTr("Next, after the episode playing")
                        onClicked: core.setSetting("playlist.addTo", "next")
                    }
                }
            }

            // (329, Gemini) The explanation as the description: as its own
            // Label it floated between the settings
            ComboBox {
                label: qsTr("After an episode outside the playlist")
                description: qsTr("Episodes started on the playlist page are always followed by the next playlist episode. \"Load\" puts it into the player bar, paused.")
                currentIndex: page.indexOf(page.afterSingleOptions, core.setting("player.afterSingle", "load"), 0)
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Load the next playlist episode")
                        onClicked: core.setSetting("player.afterSingle", "load")
                    }
                    MenuItem {
                        text: qsTr("Play the next playlist episode")
                        onClicked: core.setSetting("player.afterSingle", "play")
                    }
                    MenuItem {
                        text: qsTr("Stop")
                        onClicked: core.setSetting("player.afterSingle", "stop")
                    }
                    MenuItem {
                        text: qsTr("Play the next episode of this podcast")
                        onClicked: core.setSetting("player.afterSingle", "podcast")
                    }
                }
            }

            // (390, forum wish, PLAYER-CLOSE-DESIGN §8) At the end, when nothing
            // follows, the player bar goes away (as after a fresh start)
            TextSwitch {
                text: qsTr("Close the player when nothing is left to play")
                description: qsTr("After the last episode the player bar goes away; starting any episode brings it back. Also at \"Episode end\" of the sleep timer.")
                checked: core.setting("player.autoClose", "1") === "1"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setSetting("player.autoClose", checked ? "1" : "0")
                }
            }

            SectionHeader { text: qsTr("More") }

            // (252) Almost finished counts as played
            ComboBox {
                label: qsTr("Count as played when less remains")
                description: qsTr("With less than this left when you pause, switch or close the app, the episode counts as played.")
                currentIndex: page.indexOf(page.countPlayedOptions, appWindow.player.countPlayedBelow, 0)
                menu: ContextMenu {
                    Repeater {
                        model: page.countPlayedOptions
                        MenuItem {
                            text: modelData === 0 ? qsTr("Off")
                                  : (modelData >= 60 ? qsTr("%n min", "", modelData / 60) : qsTr("%n s", "", modelData))
                            onClicked: {
                                appWindow.player.countPlayedBelow = modelData
                                core.setSetting("player.countPlayedBelow", String(modelData))
                            }
                        }
                    }
                }
            }

            // (246) Second step: press and hold the skip buttons
            ComboBox {
                readonly property var options: [30, 60, 120, 300]
                label: qsTr("Press and hold to skip")
                description: qsTr("Repeated every half second while held, in the player and on the episode page.")
                currentIndex: page.indexOf(options, appWindow.player.skipLargeSeconds, 1)
                menu: ContextMenu {
                    Repeater {
                        model: [30, 60, 120, 300]
                        MenuItem {
                            text: modelData % 60 === 0 ? qsTr("%n min", "", modelData / 60) : qsTr("%n s", "", modelData)
                            onClicked: {
                                appWindow.player.skipLargeSeconds = modelData
                                core.setSetting("player.skipLarge", String(modelData))
                            }
                        }
                    }
                }
            }

            // ---------------------------------------------------------
            // (1.7) Chapters from the show notes
            SectionHeader { text: qsTr("Chapters") }

            TextSwitch {
                text: qsTr("Chapters from the show notes")
                description: qsTr("Many podcasts list their chapters only as time stamps in the show notes. Sailcast shows them as chapters. Chapters of the feed always come first. Each podcast can override this in its own settings.")
                checked: core.setting("playback.notesChapters", "1") !== "0"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setNotesChapters(0, checked ? "1" : "0")
                }
            }

            // ---------------------------------------------------------
            // (409) Sleep timer
            SectionHeader { id: sleepHeader; text: qsTr("Sleep timer") }

            TextSwitch {
                id: sleepAutoSwitch
                text: qsTr("Start the sleep timer automatically")
                description: qsTr("When you press play inside the time window and no sleep timer is running, it starts with the set duration. If you stop it by hand, it stays off until the window ends.")
                checked: core.setting("sleep.auto", "0") === "1"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setSetting("sleep.auto", checked ? "1" : "0")
                    core.setSetting("sleep.dismissedUntil", "0")    // (409, review)
                }
            }

            // (417) Stopped by hand for the window: said here, with the way back
            BackgroundItem {
                id: sleepResumeRow
                visible: page.settingsRev >= 0 && appWindow.sleepTimer.canResumeAuto(page.sleepDismissedUntil)
                x: page.windowX
                width: parent.width - page.windowX - Theme.horizontalPageMargin + Theme.paddingMedium
                height: visible ? Theme.itemSizeExtraSmall : 0
                onClicked: appWindow.resumeSleepAuto()
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - sleepResumeLabel.implicitWidth - 3 * Theme.paddingMedium
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeSmall
                    color: sleepResumeRow.highlighted ? Theme.highlightColor : Theme.secondaryColor
                    text: qsTr("Off until %1 (stopped by hand)").arg(page.clockOf(page.sleepDismissedUntil))
                }
                Label {
                    id: sleepResumeLabel
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.paddingMedium
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: Theme.fontSizeSmall
                    color: sleepResumeRow.highlighted ? Theme.primaryColor : Theme.highlightColor
                    text: qsTr("On again")
                }
            }

            // (412) Time window: From and Until side by side as two equal
            // fields (small label, large time), what it means below
            Item { visible: sleepAutoSwitch.checked; width: 1; height: Theme.paddingMedium }    // (412) Silica Label has no topPadding (see 304)
            Label {
                visible: sleepAutoSwitch.checked
                x: page.windowX
                width: parent.width - page.windowX - Theme.horizontalPageMargin
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: qsTr("Time window")
            }

            Row {
                visible: sleepAutoSwitch.checked
                x: page.windowX
                width: parent.width - page.windowX - Theme.horizontalPageMargin
                spacing: Theme.paddingLarge

                Repeater {
                    model: [ { label: qsTr("From"), key: "sleep.autoFrom", from: true },
                             { label: qsTr("Until"), key: "sleep.autoTo", from: false } ]

                    BackgroundItem {
                        id: clockField
                        width: (parent.width - Theme.paddingLarge) / 2
                        height: fieldColumn.height + 2 * Theme.paddingSmall
                        onClicked: {
                            if (modelData.from) {
                                page.pickClock(modelData.key, page.sleepFrom, function(minutes) { page.sleepFrom = minutes })
                            } else {
                                page.pickClock(modelData.key, page.sleepTo, function(minutes) { page.sleepTo = minutes })
                            }
                        }

                        Column {
                            id: fieldColumn
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width
                            Label {
                                width: parent.width
                                truncationMode: TruncationMode.Fade
                                font.pixelSize: Theme.fontSizeExtraSmall
                                color: clockField.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                                text: modelData.label
                            }
                            Label {
                                width: parent.width
                                font.pixelSize: Theme.fontSizeLarge
                                color: clockField.highlighted ? Theme.highlightColor : Theme.primaryColor
                                text: page.clockText(modelData.from ? page.sleepFrom : page.sleepTo)
                            }
                        }
                    }
                }
            }

            Label {
                visible: sleepAutoSwitch.checked
                x: page.windowX
                width: parent.width - page.windowX - Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: page.windowWarning ? Theme.highlightColor : Theme.secondaryColor
                text: page.windowText
            }

            Separator {
                visible: sleepAutoSwitch.checked
                x: page.windowX
                width: parent.width - page.windowX - Theme.horizontalPageMargin
                color: Theme.primaryColor
                horizontalAlignment: Qt.AlignHCenter
            }

            // (414) lined up with the time window above (ValueButton keeps its own page margin)
            Item {
                visible: sleepAutoSwitch.checked
                x: page.windowX - Theme.horizontalPageMargin
                width: parent.width - x
                height: durationButton.height

                ValueButton {
                    id: durationButton
                    width: parent.width
                    label: qsTr("Duration")
                    value: page.durationText(page.sleepMinutes)
                    description: page.sleepMinutesSet ? "" : qsTr("The last duration you chose in the player.")
                    onClicked: {
                        scrollKeeper.remember()     // (410)
                        var dialog = pageStack.push("Sailfish.Silica.TimePickerDialog", {
                                                        hourMode: DateTime.TwentyFourHours,
                                                        hour: Math.floor(page.sleepMinutes / 60),
                                                        minute: page.sleepMinutes % 60
                                                    })
                        dialog.accepted.connect(function() {
                            var minutes = dialog.hour * 60 + dialog.minute
                            if (minutes <= 0) {
                                return
                            }
                            core.setSetting("sleep.autoMinutes", "" + minutes)
                            page.sleepMinutes = minutes
                            page.sleepMinutesSet = true
                        })
                    }
                }
            }

            TextSwitch {
                text: qsTr("Extend it by pressing play")
                description: qsTr("Press play within 10 minutes after the sleep timer has run out and it starts again for the same time. Not after you stopped it by hand, and not at \"Episode end\".")
                checked: core.setting("sleep.extend", "0") === "1"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setSetting("sleep.extend", checked ? "1" : "0")
                }
            }

            // ---------------------------------------------------------
            // Lock screen and cover (83, own cover setting since 87)
            SectionHeader { text: qsTr("Lock screen and cover") }

            // Each of the two buttons on its own (99); only actions that
            // fit the arrows the system draws (101)
            ComboBox {
                label: qsTr("Lock screen: left button")
                description: qsTr("Also the headset buttons. \"Previous chapter\": a second press goes to the one before; without chapters it skips back.")
                currentIndex: page.indexOf(page.remotePrevOptions, appWindow.player.remotePrev, 0)
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Previous chapter")
                        onClicked: page.setRemotePrev("chapter")
                    }
                    MenuItem {
                        text: qsTr("Skip back")
                        onClicked: page.setRemotePrev("back")
                    }
                }
            }

            ComboBox {
                label: qsTr("Lock screen: right button")
                description: qsTr("Without chapters \"Chapter, then episode\" skips forward instead of going to the next episode.")
                currentIndex: page.indexOf(page.remoteNextOptions, appWindow.player.remoteNextAction, 0)
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Chapter, then episode")
                        onClicked: page.setRemoteNext("chapters")
                    }
                    MenuItem {
                        text: qsTr("Next episode")
                        onClicked: page.setRemoteNext("episodes")
                    }
                    MenuItem {
                        text: qsTr("Skip forward")
                        onClicked: page.setRemoteNext("forward")
                    }
                }
            }

            ComboBox {
                label: qsTr("Second button on the cover")
                description: qsTr("The first one is always play/pause.")
                currentIndex: page.indexOf(page.coverButtonOptions, appWindow.player.coverButton, 0)
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Next: chapter, then episode")
                        onClicked: page.setCoverButton("next")
                    }
                    MenuItem {
                        text: qsTr("Skip back")
                        onClicked: page.setCoverButton("back")
                    }
                    MenuItem {
                        text: qsTr("Skip forward")
                        onClicked: page.setCoverButton("forward")
                    }
                    MenuItem {
                        text: qsTr("Sleep timer (15 min)")
                        onClicked: page.setCoverButton("sleep")
                    }
                    MenuItem {
                        text: qsTr("Set a bookmark")
                        onClicked: page.setCoverButton("bookmark")
                    }
                }
            }
        }

        VerticalScrollDecorator {}
    }
}
