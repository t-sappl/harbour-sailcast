// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6

// Sleep timer (taken over from Sailwave): pauses playback after an adjustable time, optionally
// fading the volume out slowly during the last seconds. The volume is
// restored afterwards so that the next playback starts at normal
// volume.
//
// Works with the wall clock instead of counting seconds - if the system
// ever delays the timer in the background, the end time is still correct.

//
// (409) Two optional helpers, both off by default (Settings -> Playback):
//  - time window: an explicit "play" inside the window starts the timer with
//    the set duration (not when one runs or "End of episode" is on);
//    stopping the timer by hand inside the window switches the automatic start
//    off until the window ends (persistent); a manual start lifts that;
//  - extend: "play" within 10 minutes after the timer RAN OUT (while playing;
//    not stopped by hand, not "End of episode") starts it again with the same
//    duration.
// A timer started by hand is never replaced by either.
Item {
    id: sleepTimer

    // MediaPlayer whose volume is faded out
    property var mediaPlayer: null
    // (409) The player controller: "End of episode" (stopAtEnd) and playing
    property var controller: null
    property bool fadeOut: true
    property int fadeDurationMs: 30000

    property bool active: false
    property real endTime: 0
    property int remainingMinutes: 0

    // Emitted at the end - pause playback there
    signal expired()
    // (409) Started by itself ("window" or "extend"); stopped by hand inside
    // the window: no automatic start until this time (a Date)
    signal autoStarted(int minutes, string why)
    signal autoDismissed(var until)

    // (409) Length of the run in minutes (with "+5"), when it ran out and how
    // long it was: for starting it again. 0 = nothing to extend.
    property int _ranMinutes: 0
    property real _expiredAt: 0
    property int _expiredMinutes: 0
    readonly property real extendFrameMs: 10 * 60000

    // (409, review) "End of episode" chosen: that ends the extension
    Connections {
        target: sleepTimer.controller
        ignoreUnknownSignals: true
        onStopAtEndChanged: if (sleepTimer.controller.stopAtEnd) sleepTimer._expiredAt = 0
    }

    property real _savedVolume: 1.0
    property bool _fading: false
    // The last minute (incl. fading out): the player bar offers "+5" (53)
    readonly property bool ending: active && remainingMinutes <= 1

    // Started by hand (menus, cover): also lifts a "no automatic start"
    function start(minutes) {
        _clearDismissal()
        _run(minutes, "")
    }

    function _run(minutes, why) {
        cancel()
        _expiredAt = 0
        // (409, review) Right after an expiry the volume is still down for
        // 0.6 s: back to normal first, or it would be taken as the normal one
        if (restoreTimer.running) {
            restoreTimer.stop()
            if (mediaPlayer) {
                mediaPlayer.volume = _savedVolume
            }
        }
        _savedVolume = mediaPlayer ? mediaPlayer.volume : 1.0
        _ranMinutes = minutes
        endTime = Date.now() + minutes * 60000
        active = true
        // (385) In the log: the line was missing at the test (4.326)
        console.warn("Sleep timer: started for " + minutes + " min" + (why !== "" ? " (" + why + ")" : "")
                     + ", ends " + new Date(endTime).toLocaleTimeString())
        tick()
        if (why !== "") {
            autoStarted(minutes, why)
        }
    }

    // A few more minutes (53, "+5" while it is fading out or nearly over)
    function extend(minutes) {
        if (!active) {
            return
        }
        if (_fading) {
            fadeAnimation.stop()
            _fading = false
            if (mediaPlayer) {
                mediaPlayer.volume = _savedVolume
            }
        }
        endTime = Math.max(endTime, Date.now()) + minutes * 60000
        _ranMinutes += minutes
        console.warn("Sleep timer: " + minutes + " min added, ends " + new Date(endTime).toLocaleTimeString())
        tick()
    }

    function cancel() {
        if (active) {
            console.warn("Sleep timer: cancelled")
            _expiredAt = 0
        }
        if (_fading) {
            fadeAnimation.stop()
            _fading = false
            if (mediaPlayer) {
                mediaPlayer.volume = _savedVolume
            }
        }
        active = false
        remainingMinutes = 0
    }

    function tick() {
        var left = endTime - Date.now()
        remainingMinutes = Math.max(0, Math.ceil(left / 60000))
        if (left <= 0) {
            finish()
            return
        }
        if (fadeOut && !_fading && left <= fadeDurationMs && mediaPlayer) {
            _fading = true
            fadeAnimation.from = mediaPlayer.volume
            fadeAnimation.duration = left
            fadeAnimation.start()
        }
    }

    function finish() {
        console.warn("Sleep timer: expired, pausing")
        fadeAnimation.stop()
        // (409) Ran out while playing: "play" soon after extends it (not when
        // the player was paused anyway)
        // (review: also while the stream hangs - that is when it runs at night)
        var wasPlaying = controller ? controller._playingState === true : true
        _expiredAt = wasPlaying ? Date.now() : 0
        _expiredMinutes = _ranMinutes
        active = false
        remainingMinutes = 0
        expired()
        // (290) The volume comes back only after the pause has taken effect
        // (before: a short loud burst at full volume right at the end)
        restoreTimer.restart()
        _fading = false
    }

    // ---- (409) Time window and extension ----

    function _autoOn() { return core.setting("sleep.auto", "0") === "1" }
    function _extendOn() { return core.setting("sleep.extend", "0") === "1" }
    // Minutes after midnight
    function _minutesSetting(key, fallback) {
        var v = parseInt(core.setting(key, ""))
        return (isNaN(v) || v < 0 || v >= 1440) ? fallback : v
    }
    function _windowFrom() { return _minutesSetting("sleep.autoFrom", 22 * 60) }
    function _windowTo() { return _minutesSetting("sleep.autoTo", 6 * 60) }
    // The duration of the automatic start: set in the settings, else the last
    // duration chosen in the player
    function autoMinutes() {
        var v = parseInt(core.setting("sleep.autoMinutes", ""))
        if (isNaN(v) || v <= 0) {
            v = parseInt(core.setting("player.sleepMinutes", "30"))
        }
        return (isNaN(v) || v <= 0) ? 30 : v
    }
    // [from, to) – also over midnight; (412) from = to is an empty window:
    // the timer never starts by itself (the settings page says so; "the whole
    // day" was a guess nobody would make). 23 h 59 min is the longest window.
    function inWindow(date) {
        var from = _windowFrom()
        var to = _windowTo()
        if (from === to) {
            return false
        }
        var m = date.getHours() * 60 + date.getMinutes()
        return from < to ? (m >= from && m < to) : (m >= from || m < to)
    }
    // The next time of day "until" after the given time (local time: also
    // right over a change of the clock)
    function windowEnd(date) {
        var to = _windowTo()
        var end = new Date(date.getTime())
        end.setHours(Math.floor(to / 60), to % 60, 0, 0)
        if (end.getTime() <= date.getTime()) {
            end.setDate(end.getDate() + 1)
        }
        return end
    }
    // Until when the automatic start is off (ms), 0 = not. A value far in the
    // future (the clock was set) does not count.
    function _dismissedUntil() {
        var v = parseFloat(core.setting("sleep.dismissedUntil", "0"))
        var now = Date.now()
        return (!isNaN(v) && v > now && v - now <= 25 * 3600000) ? v : 0
    }
    function _clearDismissal() {
        if (core.setting("sleep.dismissedUntil", "0") !== "0") {
            core.setSetting("sleep.dismissedUntil", "0")
        }
    }

    // The timer was stopped by hand (the cross, "Off", the cover button): inside
    // the window no automatic start until the window ends
    // wasRunning: a timer (or "End of episode") was on - "Off" with nothing on
    // is no stopping
    function noteDismissed(wasRunning) {
        _expiredAt = 0      // (409, review) "Off" after a run-out also ends the extension
        if (wasRunning !== true || !_autoOn()) {
            return
        }
        var now = new Date()
        if (!inWindow(now)) {
            return
        }
        var until = windowEnd(now)
        if (_dismissedUntil() >= until.getTime()) {
            return      // already: no second message
        }
        core.setSetting("sleep.dismissedUntil", "" + until.getTime())
        console.warn("Sleep timer: stopped by hand, no automatic start until " + until.toLocaleTimeString())
        autoDismissed(until)
    }

    // (417, Thomas 6 Dez) "On again" after the automatic start was stopped by
    // hand: lifts the "no automatic start until …"; when an episode plays
    // inside the window and no timer (or "End of episode") is on, the timer
    // starts at once with the set duration (banner via autoStarted).
    // Returns true when it started.
    function resumeAuto() {
        _clearDismissal()
        console.warn("Sleep timer: automatic start on again (by hand)")
        if (active || !controller || controller.stopAtEnd || !controller.playing
                || !_autoOn() || !inWindow(new Date())) {
            return false
        }
        _run(autoMinutes(), "window")
        return true
    }
    // Shown with "Auto-start: off until …": not while a timer or "End of
    // episode" is on (then nothing would start)
    function canResumeAuto(dismissedUntil) {
        return dismissedUntil > 0 && _autoOn() && !active && !(controller && controller.stopAtEnd)
    }

    // An explicit "play" (buttons, cover, lock screen, headset; not the car's
    // episode choice, not a next episode, not a continuation after a call)
    function noteExplicitPlay() {
        if (active || (controller && controller.stopAtEnd)) {
            return      // a timer by hand (or "End of episode") is never replaced
        }
        var now = Date.now()
        if (_expiredAt > 0 && now - _expiredAt > extendFrameMs) {
            _expiredAt = 0
        }
        if (_expiredAt > 0 && _extendOn() && _expiredMinutes > 0) {
            var minutes = _expiredMinutes
            _run(minutes, "extend")
            return
        }
        if (!_autoOn() || !inWindow(new Date(now)) || _dismissedUntil() > 0) {
            return
        }
        _run(autoMinutes(), "window")
    }

    Timer {
        id: restoreTimer
        interval: 600
        onTriggered: {
            if (sleepTimer.mediaPlayer && !sleepTimer._fading) {
                sleepTimer.mediaPlayer.volume = sleepTimer._savedVolume
            }
        }
    }

    Timer {
        interval: 1000
        repeat: true
        running: sleepTimer.active
        onTriggered: sleepTimer.tick()
    }

    NumberAnimation {
        id: fadeAnimation
        target: sleepTimer.mediaPlayer
        property: "volume"
        to: 0
    }
}
