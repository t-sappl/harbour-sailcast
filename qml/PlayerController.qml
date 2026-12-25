// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import QtMultimedia 5.6
import Nemo.KeepAlive 1.2
import "TimeFormat.js" as TimeFormat

// Playback of one episode at a time (appWindow.player).
//
// - Sources in order: local file, original URL, cloud archive
//   (core.episode().sources); on a playback error the next one is tried at
//   the same position. If the last one fails too, the podcast's feed is
//   updated once and the episode tried again with the fresh links - media
//   links with tokens or tracking parts expire (as in the DownloadManager).
// - Starts at the stored position; a played episode starts from the
//   beginning.
// - The listening state is saved on pause, after seeking, every 30 seconds
//   while playing and when the app closes (core.recordPlayback) - it goes
//   into the sync outbox, so other devices continue at the same spot.
// - At the end: marked as played (which also removes it from the playlist).
//   What follows depends on the playback context (24): an episode started
//   on the playlist page (queueMode) is followed by the next playlist
//   episode; one started anywhere else stops, and - setting
//   "player.afterSingle" - the next playlist episode is loaded paused
//   ("load", default), started ("play"), nothing happens ("stop") or (275)
//   the next episode of the same podcast plays ("podcast").
// - Speed and skip times are stored settings; the last episode is restored
//   when the app starts - shown with its stored position, but the media is
//   only loaded on the first "play" (loading it paused in advance left the
//   player in a state where several presses were needed).
// - next(): next chapter; after the last one the next playlist episode,
//   else the most recently played episode in progress. The lock screen and
//   the headset use remoteNext()/remotePrevious(), which follow the setting
//   "player.remotePrev"/"player.remoteNext" (99); the cover's second button coverAction()
//   ("player.coverButton", 87).
Item {
    id: controller

    property int episodeId: -1
    // The core never deletes the file of this episode (immediate clean-up)
    onEpisodeIdChanged: {
        core.setCurrentEpisode(episodeId)
        // (243) Video from the feed's MIME type (see hasVideo)
        _videoSeen = false
        pictureOff = false
        _refreshVideo()
    }
    // (245) Checked on every load, also of the same episode (the version
    // chosen in the podcast settings changes the type)
    function _refreshVideo() {
        // The video version chosen and played, or a video file
        // (249) HLS (application/x-mpegURL) counts as video from the start,
        // so the picture area and its switch are there without waiting for
        // a picture of the player
        var mime = ("" + (info.mimeType || "")).toLowerCase()
        hasVideo = episodeId > 0 && (info.videoVersion === true
                                     || mime.indexOf("video/") === 0
                                     || mime.indexOf("mpegurl") >= 0 || _videoSeen)
    }
    // (245) "Sound only" for this episode (switch on the episode page): the
    // page takes its output away; with a video version in the feed the
    // audio version is played instead (setVersion)
    property bool pictureOff: false
    property var info: ({})
    readonly property bool hasEpisode: episodeId > 0
    // (231) The media player's own state - and "playing" as shown: not
    // while the playback hangs (state "playing", but the position stands
    // still without buffering - seen with streams on a weak network after
    // jumping to the stored position; the bar showed pause and nothing
    // played)
    readonly property bool _playingState: player.playbackState === MediaPlayer.PlayingState
    // (363) After a load with a stored position: still clearly before it
    // (the first jump not landed yet), at most 8 s
    readonly property bool _beforeLoadTarget: _verifyTarget >= 0 && _verifyLoad && _playingState && !_needsLoad
                                              && player.position < _verifyTarget - 5000
                                              && _verifyTotal + _verifyWait < 8
    // (382, 4.326/12) The same for the picture: the episode image stays over
    // the video until the jump to the stored position has landed (the first
    // frame of the beginning showed for a moment after a restart)
    readonly property bool holdPicture: hasVideo && _beforeLoadTarget
    readonly property bool playing: _playingState && !stuck
    // (385) For the "ui blocked" lines of debug.timing
    readonly property string _timingText: !hasEpisode ? "no episode"
            : (playing ? "playing" : "paused") + (hasVideo ? ", video" : ", audio")
              + (pictureOff ? " (sound only)" : "") + ", app " + Qt.application.state
    on_TimingTextChanged: core.setTimingContext(_timingText)
    property bool stuck: false
    property real _watchPos: -1
    property int _watchTicks: 0
    property bool _autoRetried: false
    // (239) The media player takes a new rate only with the next seek (the
    // speed stayed at the old value, also for downloaded files): jump to
    // the position right after a change while playing
    onRateChanged: {
        // (382, 4.326/8) Each change in the log: the tempo path wrote nothing
        console.warn("Rate: " + rate + "x at " + Math.round(player.position / 1000) + " s ("
                     + (_playingState ? "playing" : "paused") + ", "
                     + (player.seekable ? "seekable" : "not seekable") + ", "
                     + (hasVideo && videoAttached ? "video" : "audio")
                     + (_needsLoad ? ", not loaded" : "") + ")")
        // Set here as well: the order of this handler and the binding is
        // not defined (the seek must come after the new rate)
        // (258) Not while a video picture is attached: the extra rate set and
        // the seek each start a flushing seek in the backend, three at once
        // crashed with a video output (Thomas 6 Nov); there the binding
        // alone sets the rate
        // (260, log of 6 Nov: the speed did not change at all) the one seek
        // follows after a pause, once
        // (262, log of 6 Nov: "Rate changed to 2x ... rate=1" a second later)
        // The binding "playbackRate: controller.rate" is gone once the
        // handler below has assigned the rate (an assignment breaks a
        // binding), and this branch assigned nothing - so the player never
        // got the new rate. Assign it once here; the seek follows later.
        if (hasVideo && videoAttached) {
            // (382, 4.326/8: a downloaded video went 15-47 s forward at a
            // change of the speed, also while paused - the backend lands on
            // the next key frame) Where it stood: checked once afterwards
            // (review 382) Not while the jump of a load is still open (the
            // start would be taken for the place); a second tap keeps the
            // first starting point (the jump came with the first)
            if (!_needsLoad && player.position > 0 && _verifyTarget < 0 && _pendingSeek < 0) {
                if (_rateFromMs < 0) {
                    _rateSecondLook = false
                    _rateFromMs = player.position
                    _rateFromAt = Date.now()
                    _rateFromPlaying = _playingState
                    _rateFromSource = player.source.toString()
                    _rateFromEpisode = episodeId
                }
                rateCheckTimer.restart()
            }
            player.playbackRate = rate
            videoRateTimer.restart()
            return
        }
        player.playbackRate = rate
        // (240) Half a second back: a seek to the same position is ignored
        // (239), a real one applies the rate
        // (290) Not back any more: tapping the speed several times drifted
        // the position backwards; a small step forward applies the rate too
        // (the kick of 262 does exactly that)
        if (!_needsLoad && _playingState && player.seekable) {
            player.seek(player.position + 100)
        }
    }
    // (262) One small jump after a start at a speed other than 1x - the
    // media player takes the rate only with a seek (239)
    Timer {
        id: rateKickTimer
        interval: 1200
        onTriggered: {
            if (!controller._needsLoad && controller._playingState && player.seekable
                    && controller._pendingSeek < 0
                    && Math.abs(player.playbackRate - controller.rate) < 0.01
                    && controller._kickedSource !== player.source.toString()) {
                controller._kickedSource = player.source.toString()
                player.seek(player.position + 100)
            }
        }
    }
    property string _kickedSource: ""
    Timer {
        id: videoRateTimer
        interval: 400
        onTriggered: {
            if (controller._needsLoad || !controller._playingState) {
                return
            }
            if (player.seekable) {
                player.seek(player.position + 100)
            } else {
                // (261, log of 6 Nov: the speed stayed as at the start) a
                // stream that cannot jump takes the rate with the next load
                console.warn("Rate: the stream cannot jump - loading again at "
                             + Math.round(player.position / 1000) + " s")
                controller._rateFromMs = -1
                rateCheckTimer.stop()
                controller._restart("output")
            }
        }
    }
    // (382, 4.326/8) After a change of the speed with a video: the player
    // more than 3 s past where it should stand goes back there once (the
    // jump back may land on a key frame as well - logged, not repeated)
    property real _rateFromMs: -1
    property real _rateFromAt: 0
    property bool _rateFromPlaying: false
    property real _rateBackMs: -1
    property bool _rateSecondLook: false    // (review 383)
    property string _rateFromSource: ""
    property int _rateFromEpisode: -1
    // (review 382) A load, a reload or a jump by the user ends the check (the
    // speed also changes when the next episode's podcast has its own)
    // (383, 4.327: "Rate: back at" never came) Why a running check ends is
    // in the log
    function _cancelRateCheck(reason) {
        if (_rateFromMs >= 0 || _rateBackMs >= 0) {
            console.warn("Rate: check ended (" + (reason || "?") + ")")
        }
        _rateFromMs = -1
        _rateBackMs = -1
        rateCheckTimer.stop()
        rateBackTimer.stop()
    }
    Timer {
        id: rateCheckTimer
        // (383, Thomas 4.327: the jump was visible for 1.5 s) 0.8 s
        interval: 800
        onTriggered: {
            var from = controller._rateFromMs
            controller._rateFromMs = -1
            if (from < 0) {
                return
            }
            var why = controller._needsLoad ? "loading" : !controller.hasEpisode ? "no episode"
                    : controller._pendingSeek >= 0 ? "jump pending" : controller._verifyTarget >= 0 ? "load jump open"
                    : controller.episodeId !== controller._rateFromEpisode ? "other episode"
                    : player.source.toString() !== controller._rateFromSource ? "other source"
                    : controller._playingState !== controller._rateFromPlaying ? "play state changed" : ""
            if (why !== "") {
                console.warn("Rate: check skipped (" + why + ")")
                return
            }
            var expected = Math.round(from + (controller._rateFromPlaying
                                              ? (Date.now() - controller._rateFromAt) * controller.rate : 0))
            if (player.position - expected <= 3000) {
                // (review 383) The +100 ms of videoRateTimer (400 ms) may not
                // have landed yet: one more look at 1.6 s
                if (!controller._rateSecondLook) {
                    controller._rateSecondLook = true
                    controller._rateFromMs = from
                    rateCheckTimer.restart()
                    return
                }
                console.warn("Rate: in place at " + Math.round(player.position / 1000) + " s (about "
                             + Math.round(expected / 1000) + " s expected)")
                return
            }
            if (!player.seekable) {
                console.warn("Rate: the player went to " + Math.round(player.position / 1000) + " s instead of about "
                             + Math.round(expected / 1000) + " s (cannot jump back)")
                return
            }
            console.warn("Rate: the player went to " + Math.round(player.position / 1000) + " s instead of about "
                         + Math.round(expected / 1000) + " s - back")
            if (!controller._playingState) {
                controller._pausedPosition = expected
            }
            controller._rateBackMs = expected
            // (review 382) As seek() does: a data error after it goes back here
            controller._beforeSeekMs = expected
            controller._lastTargetMs = expected
            controller._seekAt = Date.now()
            controller._seekRecovered = false
            player.seek(expected)
            rateBackTimer.restart()
        }
    }
    Timer {
        id: rateBackTimer
        interval: 1500
        onTriggered: {
            if (controller._rateBackMs < 0 || controller._needsLoad
                    || controller.episodeId !== controller._rateFromEpisode) {
                if (controller._rateBackMs >= 0) {
                    console.warn("Rate: back check skipped (" + (controller._needsLoad ? "loading" : "other episode") + ")")
                }
                controller._rateBackMs = -1
                return
            }
            console.warn("Rate: back at " + Math.round(player.position / 1000) + " s (wanted "
                         + Math.round(controller._rateBackMs / 1000) + " s)")
            controller._rateBackMs = -1
        }
    }
    // (233) The last jump: when, from where, and whether a data error after
    // it was already handled
    property real _beforeSeekMs: -1
    property real _seekAt: 0
    property bool _seekRecovered: false
    // (232) Waiting for data as shown (spinner): the media player says
    // "playing" and the position really stands (≥ 1 s) or the media is
    // still loading - streams kept reporting "buffering" while they played
    property real _stillPos: -1
    property int _stillTicks: 0
    readonly property bool waiting: _playingState && !stuck
                                    && (player.status === MediaPlayer.Loading || _stillTicks >= 1)
    readonly property bool buffering: player.status === MediaPlayer.Loading || player.status === MediaPlayer.Buffering
                                      || player.status === MediaPlayer.Stalled
    readonly property string title: info.title || ""
    readonly property string podcastTitle: info.podcastTitle || ""
    readonly property string imageUrl: info.imageUrl || ""
    readonly property string episodeImageUrl: info.episodeImageUrl || ""
    readonly property string coverUrl: info.coverUrl || ""
    // Only replaced when the chapters really change: the info is refreshed
    // with every saved position, and a new array would reset the chapter
    // lists (scroll position)
    property var chapters: []

    function _setInfo(data) {
        info = data
        var fresh = data.chapters || []
        if (JSON.stringify(fresh) !== JSON.stringify(chapters)) {
            chapters = fresh
        }
    }

    // Restored but not loaded yet (see restore())
    property bool _needsLoad: false
    property int _restoreSeconds: 0
    // (290) The user jumped while only restored (not loaded): a sync or a
    // download change must not put the stored position back
    property bool _restoreJumped: false

    // Milliseconds / seconds
    // (231) While a jump is pending (loading a stream), its target - not
    // 0:00 until the media can seek
    readonly property real positionMs: _needsLoad ? _restoreSeconds * 1000
                                                  : (_pendingSeek >= 0 ? _pendingSeek : player.position)
    readonly property int position: Math.floor(positionMs / 1000)
    // (233) A stream's length is estimated from its start; some files give
    // far too much (Zwischenwasser: 59 min for a 5-minute episode - seeking
    // there failed with "Internal data stream error"). While the player's
    // length is more than 1.5 times the feed's and playback has not passed
    // the feed's length, the feed's counts (bar and seeking); once playback
    // gets past it, the feed was wrong and the player's counts.
    readonly property int _playerSeconds: !_needsLoad && player.duration > 0 ? Math.floor(player.duration / 1000) : 0
    readonly property int _feedSeconds: info.duration || 0
    readonly property bool _lengthUnsure: _playerSeconds > 0 && _feedSeconds > 0
                                          && _playerSeconds > 1.5 * _feedSeconds
                                          && player.position < _feedSeconds * 1000
    readonly property int duration: _playerSeconds > 0 && !_lengthUnsure ? _playerSeconds : _feedSeconds

    // Speed: the podcast's own (35) or the global one
    property real globalRate: parseFloat(core.setting("player.rate", "1.0"))
    readonly property real rate: podcastRate > 0 ? podcastRate : globalRate

    // Per-podcast settings (35): own speed (0 = global), seconds skipped at
    // the start (intro) and before the end (outro); stored as settings
    // "podcast.<id>.rate/.skipIntro/.skipOutro" (PodcastSettingsPage)
    readonly property int podcastId: info.podcastId || 0
    property real podcastRate: 0
    property int skipIntro: 0
    property int skipOutro: 0
    property bool _outroDone: false
    onPodcastIdChanged: reloadPodcastSettings()

    function reloadPodcastSettings() {
        podcastRate = _podcastNumber(podcastId, "rate")
        skipIntro = _podcastNumber(podcastId, "skipIntro")
        skipOutro = _podcastNumber(podcastId, "skipOutro")
    }

    function _podcastNumber(id, name) {
        if (!(id > 0)) {
            return 0
        }
        var value = parseFloat(core.setting("podcast." + id + "." + name, "0"))
        return isNaN(value) || value < 0 ? 0 : value
    }

    // (351) For the player log
    function _statusName(status) {
        switch (status) {
        case MediaPlayer.NoMedia: return "no media"
        case MediaPlayer.Loading: return "loading"
        case MediaPlayer.Loaded: return "loaded"
        case MediaPlayer.Stalled: return "stalled"
        case MediaPlayer.Buffering: return "buffering"
        case MediaPlayer.Buffered: return "buffered"
        case MediaPlayer.EndOfMedia: return "end of media"
        case MediaPlayer.InvalidMedia: return "invalid media"
        default: return "unknown (" + status + ")"
        }
    }

    // Where an episode starts: its stored position (0 when played), but
    // not inside the podcast's intro
    function _startFor(data) {
        // (189) A skipped episode played again starts where it was left
        var seconds = data.played ? (data.skippedAt || 0) : (data.position || 0)
        // (256, Thomas: played episodes at the end of the playlist ended at
        // once and the player ran through them) a played episode never
        // starts in its last 2 minutes - from the beginning instead
        if (data.played && (data.duration || 0) > 0 && seconds > data.duration - 120) {
            seconds = 0
        }
        var intro = _podcastNumber(data.podcastId, "skipIntro")
        return intro > 0 && seconds < intro ? intro : seconds
    }
    // (252) Counts as played when paused, left or closed with at most this
    // many seconds left (0 = off); setting "player.countPlayedBelow"
    property int countPlayedBelow: parseInt(core.setting("player.countPlayedBelow", "0"))
    property int skipBackSeconds: parseInt(core.setting("player.skipBack", "30"))
    property int skipForwardSeconds: parseInt(core.setting("player.skipForward", "30"))
    // (246) Press and hold on the skip buttons
    property int skipLargeSeconds: parseInt(core.setting("player.skipLarge", "60"))
    // Sleep timer option "end of episode"
    property bool stopAtEnd: false
    // Playback context: true while playing through the playlist (started on
    // the playlist page) - stored, so it survives a restart
    property bool queueMode: core.setting("player.queueMode", "0") === "1"

    function _setQueueMode(value) {
        if (queueMode !== value) {
            queueMode = value
            core.setSetting("player.queueMode", value ? "1" : "0")
        }
    }

    // Current chapter (index into chapters, -1 if none)
    readonly property int chapterIndex: {
        var ms = positionMs
        var index = -1
        for (var i = 0; i < chapters.length; i++) {
            if (chapters[i].start <= ms + 500) {
                index = i
            } else {
                break
            }
        }
        return index
    }
    readonly property string chapterTitle: chapterIndex >= 0 ? chapters[chapterIndex].title : ""

    property var _sources: []
    property int _sourceIndex: 0
    property real _pendingSeek: -1     // ms, applied once the media is seekable
    property int _startedAt: 0          // position at the start of this playback (s)
    property bool _autoPlay: false
    // (206) The trailer's follow-up was loaded from the end-of-media
    // handler, where play() on the new source was lost (it stood paused at
    // 0:00): played when the source has loaded, a timer as a fallback
    property bool _playWhenLoaded: false
    Timer {
        id: followPlayTimer
        interval: 800
        onTriggered: {
            if (controller._playWhenLoaded && !controller._playingState) {
                controller._playWhenLoaded = false
                player.play()
            }
        }
    }

    // (351) Forum 17 Nov: "had to restart playback after each episode". After
    // the next episode was started automatically: still not playing after
    // 4 s - into the log and one more play(); after another 4 s a message
    // (and the log) instead of silence. A pause by the user ends the watch.
    property int _continueId: -1
    // (351) _load() returned false because it asked about mobile data
    property bool _askedMobile: false
    // (352) Last "not saved" line written (episode + reason)
    property string _lastNotSaved: ""
    property int _continueTries: 0
    function _watchContinue(id) {
        _continueId = id
        _continueTries = 0
        continueTimer.restart()
    }
    Timer {
        id: continueTimer
        interval: 4000
        onTriggered: {
            if (controller._continueId !== controller.episodeId || !controller.hasEpisode) {
                controller._continueId = -1
                return
            }
            // (review 351) Started and paused from outside since (a call)
            // ends the watch in onPlaybackStateChanged; a stop by a sync
            // ("played elsewhere", _needsLoad) is no reason to play
            if (controller._playingState || controller._needsLoad) {
                controller._continueId = -1
                return
            }
            if (controller._continueTries < 1) {
                controller._continueTries += 1
                console.warn("Player: next episode " + controller.episodeId + " did not start (state "
                             + player.playbackState + ", status " + controller._statusName(player.status)
                             + ", app " + Qt.application.state + ") - trying again")
                controller._playWhenLoaded = false
                player.play()
                continueTimer.restart()
                return
            }
            console.warn("Player: next episode " + controller.episodeId + " did not start - given up (state "
                         + player.playbackState + ", status " + controller._statusName(player.status) + ")")
            controller._continueId = -1
            appWindow.showMessage(qsTr("The next episode did not start – tap play to continue"))
        }
    }

    // (361, Thomas 18 Nov 22:15, log) With the screen locked the phone went
    // to deep sleep as soon as an episode ended (no sound = no wakelock of
    // the player): the change to the next episode stopped in the middle
    // ("finished" 22:12:25, "load" only at 22:12:36 when he woke the phone).
    // Awake while playing and 20 s after it stops - that bridges the change;
    // a pause by the user lets the phone sleep again after 20 s.
    // Set in onPlaybackStateChanged only, so it never drops to false for a
    // moment between "stopped" and the timer starting
    property bool _keepAwake: false
    KeepAlive {
        enabled: controller._keepAwake
    }
    Timer {
        id: stayAwakeTimer
        interval: 20000
        onTriggered: controller._keepAwake = false
    }

    signal error(string message)
    // (390, SD step 5) The file of the episode in the player is on a memory
    // card that went away: the window offers "Close episode"
    signal cardUnavailable()
    // (409) The user asked for playback (buttons, cover, lock screen, headset):
    // not a next episode, not a continuation, not the car's episode choice
    // (remoteRequest). The sleep timer may start by itself on it.
    signal userPlay()
    // (390, PLAYER-CLOSE-DESIGN §8) Before the episode is closed: the window
    // stops the sleep timer and folds the bar (the video page goes with
    // isCurrent)
    signal closing()
    // (390) Streaming instead of a file on a missing card was accepted for
    // this episode (mobile data, asked once); _load refused it because of
    // the card (the playlist counts these)
    property int _cardStreamOk: -1
    // (390b, review) Counts the loads: the "Stream" action of the banner
    // does nothing when another episode was loaded since it was offered
    property int _loadCount: 0
    property bool _cardRefused: false
    // (1.6.1, Sailplay) The play request comes from the car screen: nothing
    // is asked on the phone (no stream question, no mobile-data video
    // dialog) - the load is refused with a message, as in the background
    property bool remoteRequest: false

    // For the sleep timer (fades the volume out); (241) the VideoView
    // attaches its output to it
    property alias mediaPlayer: player
    // (241) The episode has a picture. (243) From the feed's MIME type,
    // or once the media player reported one for this episode - not the
    // player's flag alone: it drops while the source is loaded again,
    // which would take the output away and load again in a loop
    property bool hasVideo: false
    property bool _videoSeen: false
    Connections {
        target: player
        onHasVideoChanged: {
            appWindow.vt("media hasVideo " + player.hasVideo)
            if (player.hasVideo && !controller._videoSeen) {
                controller._videoSeen = true
                controller.hasVideo = true
                controller._lateVideo()
            }
        }
    }

    // (399, B4) The output counter of the 1.3 path (one VideoView per
    // page, reload on every page change) is gone: the app's one output
    // moves between the pages (381) and is attached only inside the loads.
    // A load that waits for the next "play" (paused while the output or
    // the version changed):
    property bool _videoReloadPending: false

    // --- (381, VIDEO-PLAN.md section 12) One output that moves ------------
    // The app's one VideoOutput (appWindow, MovingVideo). The media player is attached to it
    // only inside the loads, while stopped (_attachOutput); page changes
    // only move it (appWindow.moveVideoTo) and never load again.
    property var videoOutputItem: null
    property bool _outputAttached: false
    // A video picture is attached (tempo path of 258)
    readonly property bool videoAttached: _outputAttached
    // Called right before every new source is set: attaches or detaches
    // the output when the episode's kind changed (video <-> audio), the
    // version changed, or the app was in the background for long
    function _attachOutput() {
        if (!videoOutputItem) {
            return
        }
        var want = hasVideo && !_bgDetached
        if (want === _outputAttached) {
            return
        }
        if (("" + player.source) !== "") {
            _stopPlayer("output change")
            player.source = ""
        }
        videoOutputItem.source = want ? player : null
        _outputAttached = want
        console.warn("Video: output " + (want ? "attached" : "detached") + " at load")
    }
    // The player found a picture in an episode that was not known as a
    // video (_videoSeen): load again with the output (as the old path did
    // when the page's output came)
    function _lateVideo() {
        if (!videoOutputItem || _outputAttached || _bgDetached || !hasEpisode || _needsLoad) {
            return
        }
        if (_playingState) {
            console.warn("Video: picture found while playing - loading again with the output")
            _reloadForOutput()
        } else {
            _videoReloadPending = true
        }
    }

    // (381, VIDEO-PLAN 8.4/12.1) Hidden setting video.backgroundDetach
    // (seconds, 0 = never): a video playing in the background or behind the
    // lock screen for that long goes on without its picture (one reload),
    // and gets it back when the app comes back (one reload). Fallback for
    // the case that the parked output stalls the player after a while.
    readonly property int _bgDetachSec: Math.max(0, parseInt(core.setting("video.backgroundDetach", "0")) || 0)
    property bool _bgDetached: false
    Timer {
        id: bgDetachTimer
        interval: Math.max(1, controller._bgDetachSec) * 1000
        onTriggered: {
            if (Qt.application.state !== Qt.ApplicationActive && controller._outputAttached
                    && controller._playingState && !controller._needsLoad) {
                controller._bgDetached = true
                console.warn("Video: in the background for " + controller._bgDetachSec
                             + " s - going on without the picture")
                controller._reloadForOutput()
            }
        }
    }
    Connections {
        target: Qt.application
        onStateChanged: {
            if (Qt.application.state === Qt.ApplicationActive) {
                bgDetachTimer.stop()
                if (controller._bgDetached) {
                    controller._bgDetached = false
                    if (controller.hasVideo && controller.hasEpisode && !controller._needsLoad) {
                        if (controller._playingState) {
                            console.warn("Video: back in the foreground - loading again with the picture")
                            controller._reloadForOutput()
                        } else {
                            controller._videoReloadPending = true
                        }
                    }
                }
            } else if (controller._bgDetachSec > 0 && controller._outputAttached && controller._playingState) {
                bgDetachTimer.restart()
            }
        }
    }

    // (381, VIDEO-PLAN 7.5/10.5, B2b) Reloads one after the other: a second
    // reload while a load is still on its way (HLS stalled at 0 %) froze
    // the app (log of 21 Nov). Within 10 s of a load that has not come in,
    // the latest wish waits; it runs when the load came in or after 10 s
    // (then the hanging load is stopped first and 250 ms given).
    property real _lastLoadAt: 0
    property string _pendingReload: ""
    // (review 381) Also past the 10 s: a load that still hangs goes through
    // the waiting reload (stopped first, 250 ms), never stop+load at once
    function _loadInFlight() {
        return _lastLoadAt > 0
                && (player.status === MediaPlayer.Loading || player.status === MediaPlayer.Stalled)
    }
    // (review 381) The hanging load was stopped by the queue itself: only
    // then may the waiting reload start playing again; until it runs the
    // episode counts as "load on play" (a pause in the 250 ms left an empty
    // source behind)
    property bool _hangStopped: false
    // Kinds, the stronger one is kept: "version" (other sources) >
    // "output" (output attached/detached, must run) > "restart" (dropped
    // when the load came in and plays)
    function _queueReload(kind) {
        var rank = { "": 0, "restart": 1, "output": 2, "version": 3 }
        if (rank[kind] > rank[_pendingReload]) {
            console.warn("Player: reload (" + kind + ") waits - a load is still on its way")
            _pendingReload = kind
        }
        pendingReloadTimer.restart()
    }
    // A reload because the output must change (late picture, background)
    function _reloadForOutput() {
        if (_loadInFlight()) {
            _queueReload("output")
            return
        }
        _restart()
    }
    function _clearPendingReload(why) {
        if (_pendingReload !== "") {
            console.warn("Player: waiting reload (" + _pendingReload + ") dropped - " + why)
        }
        _pendingReload = ""
        _hangStopped = false
        pendingReloadTimer.stop()
        pendingReloadDelay.stop()
    }
    // (review 381) A pause (by the user or from outside) while a reload
    // waits: a new version loads on the next play, a changed output
    // reloads on the next play, a plain restart is not needed
    function _pendingAfterPause(kind) {
        if (kind === "version") {
            reloadVersion(0)
        } else if (kind === "output") {
            _videoReloadPending = true
        }
    }
    function _runPendingReload() {
        var kind = _pendingReload
        var forced = _hangStopped
        _pendingReload = ""
        _hangStopped = false
        if (forced) {
            _needsLoad = false
        }
        if (kind === "" || !hasEpisode || _needsLoad) {
            return
        }
        if (kind === "version") {
            console.warn("Player: waiting reload (version) runs")
            reloadVersion(0, forced)
            return
        }
        // Paused meanwhile (not by the queue): on the next play
        if (!forced && !_playingState) {
            if (kind === "output") {
                _videoReloadPending = true
            }
            console.warn("Player: waiting reload (" + kind + ") left for the next play - paused")
            return
        }
        // The load came in by itself and plays: nothing left to do
        if (kind === "restart" && _playingState && !stuck && player.status !== MediaPlayer.Stalled
                && ("" + player.source) !== "") {
            console.warn("Player: waiting reload (restart) not needed - it plays")
            return
        }
        console.warn("Player: waiting reload (" + kind + ") runs")
        _restart()
    }
    Timer {
        id: pendingReloadTimer
        interval: 500
        repeat: true
        onTriggered: {
            if (controller._pendingReload === "") {
                stop()
                return
            }
            if (controller._loadInFlight() && Date.now() - controller._lastLoadAt < 10000) {
                return
            }
            stop()
            if (controller._loadInFlight()) {
                // The load hangs: stopped first, the reload a moment later
                var ms = controller._pendingSeek >= 0 ? controller._pendingSeek
                        : (controller._verifyTarget >= 0 ? controller._verifyTarget : player.position)
                console.warn("Player: the load hangs - stopping it before the waiting reload")
                controller._stopPlayer("hanging load")
                player.source = ""
                controller._pendingSeek = ms > 0 ? ms : -1
                controller._lastLoadAt = 0
                controller._hangStopped = true
                controller._restoreSeconds = Math.floor(Math.max(0, ms) / 1000)
                controller._needsLoad = true
                pendingReloadDelay.start()
                return
            }
            controller._runPendingReload()
        }
    }
    Timer {
        id: pendingReloadDelay
        interval: 250
        onTriggered: controller._runPendingReload()
    }

    // (381, VIDEO-PLAN 7.4, B2b) Who stopped or paused the player (log)
    property real _pauseCallAt: 0
    function _stopPlayer(reason) {
        console.warn("Player: stop (" + reason + ")")
        player.stop()
    }

    // (378, measurement V1) Position standing still while playing (> 500 ms)
    Timer {
        id: vtGapTimer
        property real lastPos: -1
        property real since: 0
        interval: 250
        repeat: true
        running: appWindow.videoTrace && player.playbackState === MediaPlayer.PlayingState
        onTriggered: {
            var now = Date.now()
            if (player.position !== lastPos) {
                if (since > 0 && now - since > 500) {
                    appWindow.vt("gap " + (now - since) + " ms at " + Math.round(player.position / 1000) + " s")
                }
                lastPos = player.position
                since = now
            }
        }
        onRunningChanged: { lastPos = -1; since = 0 }
    }

    MediaPlayer {
        id: player
        autoPlay: false
        playbackRate: controller.rate
        // (251) Silent while a reload is checked (the start of an HLS stream
        // was audible until the jump); the check always ends (15 s at most)
        // (363, Thomas 19 Nov: "audible jump from the beginning to the
        // position") Also after a load with a stored position: the first
        // jump gets lost often ("Load landed at 2 s instead of 2133 s"), the
        // beginning played ~2 s until the check jumped again. Silent while
        // the player is still clearly before the target - a jump that works
        // ends it at once, a lost one stays silent until the next jump; the
        // check always ends (gives up after 15 s / 4 jumps). After a load at
        // most 8 s silent (a stream not yet seekable may wait up to a minute
        // - then rather the beginning than silence)
        muted: controller._verifyTarget >= 0 && controller._playingState && !controller._needsLoad
               && (!controller._verifyLoad || controller._beforeLoadTarget)

        onSeekableChanged: {
            controller._applyPendingSeek()
        }
        // Skip the outro (35): end the episode that many seconds early -
        // only for episodes clearly longer than intro + outro
        onPositionChanged: {
            if (playbackState === MediaPlayer.PlayingState && position > 0) {
                controller._lastGoodMs = position
            }
            // (320) The length as shown (the player's own can be an estimate for a stream)
            var total = controller.duration > 0 ? controller.duration * 1000 : duration
            var outro = controller.skipOutro * 1000
            if (outro > 0 && !controller._outroDone && total > 2 * outro + controller.skipIntro * 1000
                    && playbackState === MediaPlayer.PlayingState && position >= total - outro) {
                controller._outroDone = true
                controller._finished()
            }
        }
        onStatusChanged: {
            appWindow.vt("media status " + controller._statusName(status))
            // (351) The player log (buffering left out: streams flip it often)
            if (status !== MediaPlayer.Buffering && status !== MediaPlayer.Buffered) {
                console.warn("Player: media " + controller._statusName(status) + " at "
                             + Math.round(position / 1000) + " s (episode " + controller.episodeId + ")")
            }
            if (status === MediaPlayer.Loaded || status === MediaPlayer.Buffered) {
                controller._applyPendingSeek()
                // (206) Started from the end of the previous one: play
                // once the new source is there
                if (controller._playWhenLoaded) {
                    controller._playWhenLoaded = false
                    player.play()
                }
            } else if (status === MediaPlayer.EndOfMedia) {
                // (260) A reload of a stream reported "end" while the jump
                // to the old position was checked: the episode was marked
                // played and the next one started (log of 6 Nov, video). Not
                // the end when the target is far from the real end.
                // (343, review) Not after a load to a target beyond the real
                // end of the file (feed length too long): that end is real
                if (controller._verifyTarget >= 0 && controller._verifyTries < 4
                        && controller._verifyTarget < (controller.duration - 15) * 1000
                        && !(controller._verifyLoad && player.duration > 0 && controller._verifyTarget >= player.duration - 15000)) {
                    controller._verifyTries += 1
                    // (381, VIDEO-PLAN 10.8) A seek and play on the ended
                    // pipeline did nothing (log of 21 Nov: stopped, the bar
                    // showed pause, play did not resume): loaded again at
                    // the target; the count of tries is kept (at most 4)
                    console.warn("End of media while the reload is checked - going back to "
                                 + Math.round(controller._verifyTarget / 1000) + " s instead of finishing")
                    // (review 381) Audio as before (seek + play)
                    if (!controller.hasVideo) {
                        player.seek(controller._verifyTarget)
                        player.play()
                        return
                    }
                    var tries = controller._verifyTries
                    var load = controller._verifyLoad
                    controller._pendingSeek = controller._verifyTarget
                    controller._restart("output")
                    controller._verifyTries = tries
                    controller._verifyLoad = load
                    return
                }
                // (320, code review) A stream whose connection broke can end
                // with "end of media" instead of an error: well before the end
                // (a minute by the length as shown) load it again once, there
                // - a second "end" at the same place is the real one
                if (controller._eosReloads < 1 && controller.duration > 0
                        && ("" + player.source).indexOf("file:") !== 0
                        && player.position > 0 && player.position < (controller.duration - 60) * 1000) {
                    controller._eosReloads += 1
                    console.warn("End of media at " + Math.round(player.position / 1000) + " s of "
                                 + controller.duration + " s - loading the source again once")
                    controller._pendingSeek = player.position
                    controller._restart()
                    return
                }
                // (390, review) A card file that ends well before its length
                // may be a pulled card (GStreamer can report the end instead
                // of an error): decided after 4 s, not counted as played now
                if (("" + player.source).indexOf("file:") === 0 && controller.info.onCard === true
                        && controller.duration > 0 && player.position > 0
                        && player.position < (controller.duration - 60) * 1000) {
                    console.warn("End of media at " + Math.round(player.position / 1000) + " s of "
                                 + controller.duration + " s on the memory card - checking the card first")
                    controller._cardErrorText = ""
                    controller._cardEndPending = true
                    cardErrorTimer.restart()
                    return
                }
                controller._finished()
            }
        }
        onError: {
            console.warn("Playback error: " + errorString + " (" + source + ")")
            // (233) Right after a jump (e.g. beyond the real end of a stream
            // whose length was estimated too long): back to where it was,
            // with a message - not "Cannot play"
            if (Date.now() - controller._seekAt < 10000 && !controller._seekRecovered
                    && controller._beforeSeekMs >= 0) {
                controller._seekRecovered = true
                var back = controller._beforeSeekMs
                controller._pendingSeek = back
                controller._restart()
                appWindow.showMessage(qsTr("This position cannot be reached yet – continuing at %1")
                                      .arg(TimeFormat.clock(Math.floor(back / 1000))))
                return
            }
            // (390, SD step 5, rules 4 and 6) A file on a memory card never
            // switches to the stream by itself: the card went (or changed
            // just now) - the card message; else the error as it is
            if (("" + source).indexOf("file:") === 0 && controller.info.onCard === true) {
                if (core.cardTrouble(controller.episodeId)) {
                    controller._cardGone("playback error")
                } else {
                    // (390, review) The error comes at once, the scan sees a
                    // pulled card ~1-2 s later: decided after 4 s
                    controller._cardErrorText = errorString
                    cardErrorTimer.restart()
                }
                return
            }
            controller._tryNextSource()
        }
        onBufferProgressChanged: if (bufferProgress < 1) appWindow.vt("media buffer " + Math.round(bufferProgress * 100) + " %")
        onPlaybackStateChanged: {
            appWindow.vt("media playback state " + playbackState)
            // (361) Awake for 20 s after it stops (KeepAlive above)
            controller._keepAwake = true
            if (playbackState === MediaPlayer.PlayingState) {
                stayAwakeTimer.stop()
                // (review 381) Started in the background (lock screen, next
                // episode): the background detach counts from now
                if (controller._bgDetachSec > 0 && Qt.application.state !== Qt.ApplicationActive
                        && controller._outputAttached && !bgDetachTimer.running) {
                    bgDetachTimer.restart()
                }
            } else {
                stayAwakeTimer.restart()
            }
            // (351) The player log
            console.warn("Player: " + (playbackState === MediaPlayer.PlayingState ? "playing"
                                       : playbackState === MediaPlayer.PausedState ? "paused" : "stopped")
                         + " at " + Math.round(position / 1000) + " s (episode " + controller.episodeId
                         + ", app " + Qt.application.state + ")")
            // (review 351) It started: the watch of _watchContinue is over -
            // a later pause from outside (a call) must not be undone by it
            if (playbackState === MediaPlayer.PlayingState && controller._continueId >= 0) {
                console.warn("Player: next episode " + controller._continueId + " is playing")
                controller._continueId = -1
                continueTimer.stop()
            }
            if (playbackState !== MediaPlayer.PlayingState) {
                controller.stuck = false
                controller._watchTicks = 0
            } else {
                // (320) Played again (an ended episode that stayed selected)
                controller._playedId = -1
            }
            // (320, code review) Paused from outside (a call, the audio policy,
            // the headset taken off): the same book-keeping as pause() - the
            // position of the pause (when the pipeline is torn down later and
            // reports 0) and a save. pause() itself does it again, harmlessly.
            if (playbackState === MediaPlayer.PausedState && controller.hasEpisode && !controller._needsLoad) {
                // (381, B2b) Not from pause(): the system, the audio policy
                // or the backend
                if (Date.now() - controller._pauseCallAt > 2000) {
                    console.warn("Player: paused without a pause call (system, audio policy or backend)")
                }
                // (review 381) A waiting reload must not start it again
                if (controller._pendingReload !== "") {
                    var waitingKind = controller._pendingReload
                    controller._clearPendingReload("paused from outside")
                    controller._pendingAfterPause(waitingKind)
                }
                controller._notePaused()
            }
            // "started" of the sync action: where this stretch of listening
            // began (not before a pending seek has been applied)
            // (262, Thomas 6 Nov: the first play ran at the wrong speed, only
            // a jump applied it) The seek of _applyPendingSeek can come
            // before the pipeline plays and is lost then; once more, shortly
            // after the playback has really started
            if (playbackState === MediaPlayer.PlayingState && controller._pendingSeek < 0) {
                if (Math.abs(controller.rate - 1.0) > 0.01) {
                    rateKickTimer.restart()
                }
                controller._startedAt = controller.position
            }
        }
    }

    // (231) Watchdog: once a second while the media player says "playing";
    // 4 s without progress and without buffering = hanging (shown as not
    // playing, "play" loads the source again), after 6 s one automatic
    // new attempt per loaded episode
    Timer {
        id: watchdog
        interval: 1000
        repeat: true
        running: controller._playingState && !controller._needsLoad
        onRunningChanged: {
            controller._watchTicks = 0
            controller._watchPos = -1
            controller._stillTicks = 0
            controller._stillPos = -1
        }
        onTriggered: {
            // (244) Listening log: a second really listened when the
            // position moved (wall clock - at the speed; seeking and
            // standing still do not count)
            if (player.position !== controller._listenPos) {
                // (245) also the episode time: the progress of the position
                // (at 2x about 2 s per second; jumps left out)
                var step = player.position - controller._listenPos
                if (controller._listenPos >= 0 && step > 0 && step < 5000) {
                    controller._listenSecs += 1
                    controller._listenMediaMs += step
                }
                controller._listenPos = player.position
            }
            // (245) After a reload: playing at the target? Else jump again -
            // the jump got lost now and then (243), an HLS stream starts at
            // its beginning and ignores the first one.
            // (251) The sound is off while this runs (the start of the
            // stream was audible for a moment); it waits for a seekable
            // stream and jumps up to 4 times, 15 s at most (before: gave up
            // after 2 s / 2 jumps and stayed at the beginning)
            if (controller._verifyTarget >= 0) {
                controller._verifyTicks += 1
                // (343, review) A stream not yet seekable (the jump still
                // pending) does not use up the 15 s - up to a minute of waiting
                if (controller._pendingSeek < 0 || controller._verifyWait >= 60) {
                    controller._verifyTotal += 1
                } else {
                    controller._verifyWait += 1
                }
                if (controller._verifyTicks >= 2) {
                    var off = Math.abs(player.position - controller._verifyTarget)
                    // (343) After a load: only "before the target" is a lost jump
                    if (controller._verifyLoad) {
                        off = Math.max(0, controller._verifyTarget - player.position)
                    }
                    if (off <= 5000) {
                        controller._verifyTarget = -1
                        controller._verifyLoad = false
                    } else if (controller._verifyTries < 4 && player.seekable) {
                        controller._verifyTries += 1
                        console.warn((controller._verifyLoad ? "Load" : "Reload") + " landed at " + Math.round(player.position / 1000) + " s instead of "
                                     + Math.round(controller._verifyTarget / 1000) + " s - jumping again ("
                                     + controller._verifyTries + ")")
                        player.seek(controller._verifyTarget)
                        controller._verifyTicks = 0
                    } else if (controller._verifyTotal >= 15 || controller._verifyTries >= 4) {
                        console.warn((controller._verifyLoad ? "Load" : "Reload") + ": position " + Math.round(controller._verifyTarget / 1000)
                                     + " s not reached, giving up")
                        controller._verifyTarget = -1
                        controller._verifyLoad = false
                    }
                }
            }
            // (232) Standing still at all (also while "buffering")
            if (player.position !== controller._stillPos) {
                controller._stillPos = player.position
                controller._stillTicks = 0
            } else {
                controller._stillTicks += 1
            }
            if (controller.buffering || player.position !== controller._watchPos) {
                controller._watchPos = player.position
                controller._watchTicks = 0
                controller.stuck = false
                return
            }
            controller._watchTicks += 1
            if (controller._watchTicks >= 4 && !controller.stuck) {
                console.warn("Playback hangs at " + Math.round(player.position / 1000) + " s")
                controller.stuck = true
            }
            if (controller._watchTicks >= 6 && !controller._autoRetried) {
                controller._autoRetried = true
                console.warn("Watchdog: loading again (state " + player.playbackState + ", status "
                             + player.status + ", app " + Qt.application.state + ")")
                controller._restart()
            }
        }
    }

    // (231) Loads the same source again at the position (or the pending
    // jump) and plays - for a hanging stream
    // (review 381) kind: "output" for reloads that must happen (output
    // changed, a stream's new rate), else a plain "restart"
    function _restart(kind) {
        _cancelRateCheck("reload")    // (review 382)
        // (381, B2b) Not while a load is still on its way: waits
        if (_loadInFlight()) {
            _queueReload(kind || "restart")
            return
        }
        _clearPendingReload("restart now")
        var ms = _pendingSeek >= 0 ? _pendingSeek : player.position
        // (343, review) A reload while the jump of a load is still checked
        // and was lost (player clearly before it): the reload goes to the
        // target, not to where the player stands near the start
        if (_verifyTarget >= 0 && _pendingSeek < 0 && player.position < _verifyTarget - 5000) {
            ms = _verifyTarget
        }
        // (381) The source was cleared by a hanging load that was stopped
        var src = ("" + player.source) !== "" ? player.source : (_sources[_sourceIndex] || "")
        console.warn("Loading the source again at " + Math.round(ms / 1000) + " s")
        stuck = false
        _watchTicks = 0
        _watchPos = -1
        _stillTicks = 0
        _stillPos = -1
        player.playbackRate = rate
        player.stop()
        player.source = ""
        _pendingSeek = ms > 0 ? ms : -1
        // (320, code review) The new source starts at 0 until the jump is
        // applied: the save in between must not take that for the position
        if (ms > 15000) {
            _loadStartMs = ms
            _loadAt = Date.now()
            _userSeeked = false
        }
        _videoReloadPending = false
        // (245) Check where it really starts (the jump got lost now and then)
        _verifyTarget = _pendingSeek
        _verifyLoad = false
        _verifyTries = 0
        _verifyTotal = 0
        _verifyWait = 0
        _verifyTicks = 0
        _rateApplied = false
        _attachOutput()
        _lastLoadAt = Date.now()
        player.source = src
        player.play()
    }

    // Saves the position every 30 seconds while playing
    Timer {
        // (290) 15 s (before 30): less lost when the system ends the app
        interval: 15000
        repeat: true
        running: controller.playing
        onTriggered: controller.save()
    }

    // Saves once after seeking has settled (dragging the slider seeks often)
    Timer {
        id: seekSaveTimer
        interval: 2000
        onTriggered: controller.save()
    }

    function _applyPendingSeek() {
        if (_pendingSeek >= 0 && player.seekable) {
            player.seek(_pendingSeek)
            _pendingSeek = -1
            _rateApplied = true
            // (343, review) The check counts from the jump, not from play():
            // the position reported lags behind a seek
            _verifyTicks = 0
        } else if (!_rateApplied && player.seekable && Math.abs(rate - 1.0) > 0.01) {
            // (254) An episode that starts at 0:00 has no jump, and the media
            // player takes a new source's rate only with a seek (239): the
            // next episode of the playlist played at 1.0x until the first
            // skip (forum, 5 Nov). A tiny jump forward applies it.
            _rateApplied = true
            player.seek(player.position + 100)
        }
    }
    // The current source has had a seek (or the rate was applied otherwise)
    property bool _rateApplied: false
    // (343, Thomas 17 Nov: switched from one episode to a downloaded,
    // half-heard one, it started from 0) The jump to the stored position of
    // a newly loaded episode is checked as well: _verifyTarget with this flag
    // set - (363) muted only while the player is still clearly before the
    // target (see "muted") - and only a player clearly before the target
    // counts as a lost jump (it has played on for
    // a few seconds by then, at any speed)
    property bool _verifyLoad: false
    // (343, review) Ticks waited for a stream to become seekable during a check
    property int _verifyWait: 0

    // Feed update after a failed playback: once per episode and load
    property bool _refreshTried: false
    property int _refreshPodcastId: -1
    property real _refreshSeconds: 0

    // (193) "Neu" in English: after a new show's trailer, its first episode
    // (once - another episode started forgets it)
    property int _followTrailer: -1
    property int _followUp: -1
    // (207) The episode that follows the trailer playing now (-1 = none),
    // shown first under "Als Nächstes"
    readonly property int followUpId: _followTrailer === episodeId && _followUp > 0 ? _followUp : -1

    function playThen(id, followUp) {
        playOrToggle(id, false)
        _followTrailer = followUp > 0 ? id : -1
        _followUp = followUp > 0 ? followUp : -1
    }

    // automatic: the end of an episode or the playlist moves on (never asks,
    // never streams over mobile data - SD step 5, rule 3)
    function _load(id, startSeconds, autoPlay, isRetry, automatic) {
        // (401b, reviews) Its file is being renamed on the memory card right
        // now (a fraction of a second): the old path would not open
        if (core.moveHolds(id)) {
            appWindow.showMessage(qsTr("Not while downloads are being moved"))
            return
        }
        _cardRefused = false
        if (!isRetry) {
            _refreshTried = false
            _refreshPodcastId = -1
        }
        // (260) The check of a reload belongs to the source it was made for:
        // a stale target jumped the next episode to the old position (log of
        // 6 Nov: "landed at 986 s instead of 415 s")
        _verifyTarget = -1
        _verifyLoad = false
        _verifyTries = 0
        _verifyTotal = 0
        _verifyWait = 0
        _verifyTicks = 0
        var data = core.episode(id)
        if (!data.episodeId) {
            return false
        }
        // (479) A file of the user that is not there (card out, folder moved): nothing to stream
        if (data.local === true && data.away === true) {
            _cardRefused = true
            console.warn("Player: episode " + id + " - its local folder cannot be reached")
            if (automatic !== true) {
                error(qsTr("Folder not reachable (memory card out?)"))
            }
            return false
        }
        // (390, SD step 5, rules 2 and 3) The file is on a memory card that
        // is not there: the sources are the stream only
        if (data.cardMissing === true && isRetry !== true) {
            if (data.sources.length === 0) {
                _cardRefused = true
                console.warn("Player: episode " + id + " is on the missing memory card and has no stream")
                if (automatic !== true) {
                    // (390, review) The episode in the player: the message offers "Close episode"
                    if (id === episodeId && hasEpisode) {
                        cardUnavailable()
                    } else {
                        error(qsTr("The file is on the memory card, which is not available"))
                    }
                }
                return false
            }
            if (core.onWifi()) {
                console.warn("Player: episode " + id + " is on the missing memory card - streaming (Wi-Fi)")
                if (automatic !== true) {
                    appWindow.showMessage(qsTr("Memory card not available – streaming"))
                }
            } else if (automatic === true) {
                _cardRefused = true
                console.warn("Player: episode " + id + " is on the missing memory card - not streamed on mobile data in the playlist")
                return false
            } else if (_cardStreamOk !== id) {
                if (remoteRequest || Qt.application.state !== Qt.ApplicationActive) {
                    // No question in the background (headset, lock screen, car)
                    _cardRefused = true
                    console.warn("Player: episode " + id + " is on the missing memory card - no question in the background")
                    error(qsTr("The file is on the memory card, which is not available"))
                    return false
                }
                var askedAt = _loadCount
                appWindow.askCardStream(id, data.title || "", Math.round((data.fileSize || 0) / 1048576), function() {
                    if (controller._loadCount !== askedAt) {
                        console.warn("Player: \"Stream\" for episode " + id + " ignored - another episode was loaded meanwhile")
                        return
                    }
                    controller._cardStreamOk = id
                    // One question is enough: a video stream does not ask again
                    controller._mobileVideoOk = id
                    if (controller._load(id, startSeconds, autoPlay, isRetry, automatic)) {
                        controller._runNextFinish(id)
                    }
                })
                _askedMobile = true
                return false
            }
        }
        // (390, review) Reset only once the card checks let it load: a
        // refused or asked load must not lose the state of the episode in
        // the player (its paused position, the trailer follow-up)
        cardErrorTimer.stop()
        _cardEndPending = false
        _pausedPosition = -1
        if (id !== _followTrailer) {
            _followTrailer = -1
            _followUp = -1
        }
        if (data.sources.length === 0) {
            error(qsTr("No source to play this episode"))
            return false
        }
        // (274) "Sound only" chosen in the mobile-data question: the audio
        // version of the feed instead of the video
        if (_audioOnly === id && data.videoVersion === true && data.sources.length > 1) {
            data.sources = data.sources.slice(1)
            data.videoVersion = false
        }
        // (245) A video stream without Wi-Fi: setting "video.mobile" -
        // ask (default), always, never; asked once per episode
        var firstIsStream = ("" + data.sources[0]).indexOf("file:") !== 0
        var videoStream = firstIsStream && (data.videoVersion === true
                                            || ("" + (data.mimeType || "")).indexOf("video/") === 0)
        if (autoPlay && videoStream && _mobileVideoOk !== id && !core.onWifi()) {
            var mode = core.setting("video.mobile", "ask")
            if (mode === "never" || (mode === "ask" && (remoteRequest || Qt.application.state !== Qt.ApplicationActive))) {
                if (data.videoVersion === true && data.sources.length > 1) {
                    // The audio version instead (no question in the background)
                    // (1.6.1) kept for a later retry of this episode, which must not ask either
                    if (remoteRequest) {
                        _audioOnly = id
                    }
                    data.sources = data.sources.slice(1)
                    data.videoVersion = false
                    appWindow.showMessage(qsTr("No Wi-Fi: playing the audio version"))
                } else {
                    error(qsTr("Videos only on Wi-Fi – download it or watch it later"))
                    return false
                }
            } else if (mode === "ask") {
                // (274) With an audio version in the feed a third choice:
                // "Sound only (about N MB)" - the enclosure is the audio file
                var audioMegabytes = (data.videoVersion === true && data.sources.length > 1)
                                     ? Math.round((data.fileSize || 0) / 1048576) : -1
                appWindow.askMobileVideo(Math.round((data.videoBytes || 0) / 1048576), function() {
                    controller._mobileVideoOk = id
                    controller._audioOnly = -1
                    if (controller._load(id, startSeconds, autoPlay, isRetry, automatic)) {
                        controller._runNextFinish(id)
                    }
                }, audioMegabytes, function() {
                    controller._mobileVideoOk = id
                    controller._audioOnly = id
                    if (controller._load(id, startSeconds, autoPlay, isRetry, automatic)) {
                        controller._runNextFinish(id)
                    }
                })
                // (351) Not "cannot be played": the question decides
                _askedMobile = true
                return false
            }
        }
        if (hasEpisode && id !== episodeId) {
            // (290) "End of the episode" of the sleep timer belongs to the
            // episode it was set for, not to the next one chosen
            stopAtEnd = false
            save()
            // (431, code review 412) Not again for the episode just finished
            // (_finishedSteps marked it and noted it as heard)
            if (episodeId !== _playedId) {
                countAsPlayedIfNearEnd()
            }
            // (444, review 1.7.3) A waiting count of the pause belongs to the episode
            // left (counted just now): it must not hit it again after coming back
            countAtPauseTimer.stop()
            _deferId = -1
            _deferAt = 0
            // (253) The episode left goes into "Recently heard" at once
            // (before only at its end or when skipped) - "Previous" in the
            // player bar comes back to it
            // (390b, review) Not again for the episode just finished
            // (_finishedSteps noted it)
            if (episodeId !== _playedId) {
                core.noteHeard(episodeId)
            }
        }
        _playedId = -1
        _lastSaveSec = data.positionUpdated || 0
        _playedBefore = data.played === true
        _lastSavedPos = startSeconds > 0 ? Math.floor(startSeconds) : -1
        _needsLoad = false
        _restoreJumped = false
        _rateApplied = false
        _playedEnd = false
        _outroDone = false
        _autoRetried = false
        stuck = false
        _setInfo(data)
        episodeId = id
        _refreshVideo()
        // (review 382) The new podcast's speed changed the rate on the old
        // source: no check against the old position, no rate jump (+100 ms)
        // on the new one (rateKickTimer applies the speed after the start)
        _cancelRateCheck("load")
        videoRateTimer.stop()
        _sources = data.sources
        _sourceIndex = 0
        _pendingSeek = -1
        _startedAt = Math.max(0, startSeconds)
        _loadStartMs = startSeconds > 0 ? startSeconds * 1000 : 0
        _loadAt = Date.now()
        _userSeeked = false
        // (320, code review) A seek of the episode left must not follow to this one
        _beforeSeekMs = -1
        _seekAt = 0
        _seekRecovered = false
        _lastTargetMs = -1
        _lastGoodMs = startSeconds > 0 ? startSeconds * 1000 : 0
        _eosReloads = 0
        _videoReloadPending = false
        _logSource()
        // (261, log of 6 Nov: the app died right after loading a video
        // stream over a playing file, GStreamer pad assertions before) As in
        // _restart: stop and clear the old source first
        // (262, Thomas 6 Nov: only a podcast's own speed was taken, not the
        // global one) The player gets the rate with every load, not only when
        // it changes: the global rate stays the same between two episodes,
        // so no change event came, and the binding is gone after the first
        // assignment
        player.playbackRate = rate
        if (("" + player.source) !== "") {
            player.stop()
            player.source = ""
        }
        // (320, code review) After stop(): a status change of the old source
        // took the jump meant for this one (as in _restart, 261)
        _pendingSeek = startSeconds > 0 ? startSeconds * 1000 : -1
        // (343) Check that it really starts there (from 5 s on; a few
        // seconds lost at the start do not matter)
        _verifyTarget = startSeconds > 5 ? startSeconds * 1000 : -1
        _verifyLoad = _verifyTarget >= 0
        _clearPendingReload("another load")
        _attachOutput()
        _lastLoadAt = Date.now()
        _loadCount += 1
        player.source = _sources[0]
        core.setSetting("player.last", "" + id)
        // (351) The player log
        console.warn("Player: load episode " + id + " from " + Math.round(startSeconds || 0) + " s, "
                     + (("" + _sources[0]).indexOf("file:") === 0 ? "file" : "stream")
                     + (autoPlay ? ", play" : "") + ", playlist mode " + queueMode)
        if (autoPlay) {
            player.play()
        }
        return true
    }

    // Plays an episode from its stored position, or toggles pause if it is
    // the current one. fromPlaylist: started on the playlist page (playlist
    // context); for the current episode it can only switch the context on.
    function playOrToggle(id, fromPlaylist) {
        if (id === episodeId && hasEpisode) {
            if (fromPlaylist === true) {
                _setQueueMode(true)
            }
            if (!_needsLoad) {
                // (256) Standing at its end (played, "0 left"): play starts
                // it from the beginning instead of ending again at once
                if (!playing && player.duration > 0 && player.duration - player.position < 2000) {
                    seek(0)
                }
                toggle()
                return true
            }
        } else {
            _setQueueMode(fromPlaylist === true)
        }
        // (390, review) A started episode is no "next" any more: a question
        // left open by ⏭ must not mark the episode left later
        _nextFinish = null
        _nextFinishId = -1
        var data = core.episode(id)
        // (1.6.1) true when the episode was loaded (the car screen asks)
        var loaded = _load(id, _startFor(data), true) === true
        if (loaded) {
            _userPlay()     // (409)
        }
        return loaded
    }

    // Plays an episode from a given second (chapters)
    function playFrom(id, seconds, fromPlaylist) {
        if (id === episodeId && hasEpisode) {
            if (fromPlaylist === true) {
                _setQueueMode(true)
            }
        } else {
            _setQueueMode(fromPlaylist === true)
        }
        if (id === episodeId && hasEpisode && !_needsLoad) {
            seek(seconds)
            if (stuck) {
                _restart()
                _userPlay()     // (409)
            } else if (!_playingState) {
                player.play()
                _userPlay()     // (409)
            }
            return
        }
        _nextFinish = null      // (390, review) as in playOrToggle
        _nextFinishId = -1
        if (_load(id, seconds, true) === true) {
            _userPlay()     // (409)
        }
    }

    // reason: as for pause() ("mpris" for the lock screen's play/pause)
    function toggle(reason) {
        if (playing) {
            pause(reason)
        } else {
            resume()
        }
    }

    // Smart resume (53): after a pause of more than 5 minutes (or after a
    // restart) playback continues a few seconds earlier, to get back into
    // it. Setting "player.smartResume" in seconds, 0 = off.
    property real _pausedAt: 0
    // (300) Where the player stood when it was paused (ms), -1 = unknown. After
    // a long pause the system can take the media pipeline down and the player
    // reports 0 - "play" then started the episode from the beginning (Thomas
    // 12 Nov). A jump by the user or a new episode clears it.
    property real _pausedPosition: -1

    // The position to go back to when the player lost it while paused (ms),
    // else -1
    function _lostPositionMs() {
        if (_pausedPosition > 5000 && player.position < _pausedPosition - 5000) {
            return _pausedPosition
        }
        return -1
    }

    function _rewindSeconds(longPause) {
        var back = parseInt(core.setting("player.smartResume", "10"))
        return longPause && back > 0 ? back : 0
    }

    function _userPlay() {
        if (!remoteRequest) {
            userPlay()
        }
    }

    function resume() {
        if (!hasEpisode || playing) {
            return
        }
        // (231) Hanging: load the source again (play() would do nothing,
        // the media player is in "playing" already)
        if (stuck) {
            _restart()
            _userPlay()     // (409, review) after the start, not before: nothing may have started
            return
        }
        // (243) The video output changed while paused: load again here
        if (_videoReloadPending && !_needsLoad) {
            _videoReloadPending = false
            var rewind = _rewindSeconds(_pausedAt > 0 && Date.now() - _pausedAt > 5 * 60000)
            _pausedAt = 0
            var lostV = _lostPositionMs()
            var baseV = lostV > 0 ? lostV : player.position
            if (baseV > 0) {
                _pendingSeek = Math.max(0, baseV - rewind * 1000)
            }
            _restart("output")
            _userPlay()     // (409)
            return
        }
        var longPause = _pausedAt > 0 && Date.now() - _pausedAt > 5 * 60000
        // (443) How long it was paused (a stream is loaded again after a longer pause)
        var pauseMs = _pausedAt > 0 ? Date.now() - _pausedAt : 0
        _pausedAt = 0
        // (443) Paused near the end: the count waits for 5 minutes (see pause()).
        // Play within that time goes on with this episode; after it (or when the
        // timer was held up by a suspended phone) the count is made first
        if (countAtPauseTimer.running || _deferId === episodeId && _deferAt > 0) {
            var waited = _deferAt > 0 ? Date.now() - _deferAt : 0
            countAtPauseTimer.stop()
            if (waited > 5 * 60000 && _deferId === episodeId && !_needsLoad) {
                _applyCountAtPause()
            }
            _deferId = -1
            _deferAt = 0
        }
        if (_needsLoad && _playedEnd) {
            // (288, Thomas 9 Nov) Counted as played by the pause near the end:
            // play goes on with the playlist instead of starting this episode
            // again from 0 (nothing starts when the playlist is empty)
            var book = !queueMode && core.isLocalBook(podcastId)     // (478) on with the book
            var following = book ? core.nextEpisodeOfPodcast(episodeId) : core.queueNext(episodeId)
            if (following > 0) {
                _setQueueMode(!book)
                _nextFinish = null      // (390b, review) an older ⏭ question does not apply
                _nextFinishId = -1
                if (_load(following, _startFor(core.episode(following)), true) === true) {
                    _userPlay()     // (409) only when it loaded
                }
            }
            return
        }
        if (_needsLoad) {
            // Restored or prepared: always a long pause
            // (291) The pause is measured from when the position was stored
            // (before: every restart counted as a long pause); unknown = long
            var stored = info.positionUpdated || 0
            var longRestart = stored <= 0 || Date.now() / 1000 - stored > 300
            var from = _playedEnd ? 0 : Math.max(0, _restoreSeconds - _rewindSeconds(_restoreSeconds > 0 && longRestart))
            // (290) The rewind must not take it back into the intro
            if (!_playedEnd && skipIntro > 0 && from < skipIntro && _restoreSeconds >= skipIntro) {
                from = skipIntro
            }
            _playedEnd = false
            _nextFinish = null      // (390b, review) as above
            _nextFinishId = -1
            if (_load(episodeId, from, true) === true) {
                _userPlay()     // (409)
            }
        } else {
            var back = _rewindSeconds(longPause)
            var lostMs = _lostPositionMs()
            console.warn("Resume: player at " + Math.round(player.position / 1000) + " s, paused at "
                         + Math.round(_pausedPosition / 1000) + " s, pause "
                         + (longPause ? "long" : "short") + " pause"
                         + (lostMs > 0 ? ", position lost - loading again" : ""))
            // (1.7.2, device test 9 Dec) Streamed because the memory card was not
            // there, and the card is back now: play goes on from the file at
            // the same place (only here, after a pause - never while playing)
            if (info.onCard === true && ("" + player.source).indexOf("file:") !== 0) {
                var fresh = core.episode(episodeId)
                if (fresh.episodeId && fresh.cardMissing !== true && fresh.sources.length > 0
                        && ("" + fresh.sources[0]).indexOf("file:") === 0) {
                    var baseC = lostMs > 0 ? lostMs : Math.max(player.position, _pausedPosition)
                    console.warn("Player: the memory card is back - playing episode " + episodeId
                                 + " from its file at " + Math.round(baseC / 1000) + " s")
                    _pausedPosition = -1
                    _sources = fresh.sources
                    _sourceIndex = 0
                    player.source = ""      // _restart() takes _sources[0], the file
                    _pendingSeek = Math.max(0, baseC - back * 1000)
                    _restart("card back")
                    _userPlay()     // (409)
                    return
                }
            }
            if (lostMs > 0) {
                _pausedPosition = -1
                _pendingSeek = Math.max(0, lostMs - back * 1000)
                _restart()
                _userPlay()     // (409)
                return
            }
            // (443, Thomas 10 Dec, log) A stream after a longer pause: the server has
            // closed the connection meanwhile, the buffer is empty and playing on
            // would stand for ~25 s until the guard loads it again. Load it again
            // at once, from where it was paused (minus the rewind)
            if (pauseMs > 90000 && player.seekable && ("" + player.source).indexOf("file:") !== 0
                    && player.source.toString() !== "" && Math.max(player.position, _pausedPosition) > 0) {
                var baseS = Math.max(player.position, _pausedPosition)
                console.warn("Resume: stream paused for " + Math.round(pauseMs / 1000)
                             + " s - loading it again at " + Math.round(baseS / 1000) + " s")
                _pausedPosition = -1
                _pendingSeek = Math.max(0, baseS - back * 1000)
                _restart("long pause")
                _userPlay()
                return
            }
            _pausedPosition = -1
            // (review 382) Speed changed while paused and play within the
            // check: the jump to the key frame is undone here
            if (_rateFromMs >= 0 && !_rateFromPlaying && _rateFromEpisode === episodeId
                    && player.source.toString() === _rateFromSource && player.seekable
                    && player.position - _rateFromMs > 3000) {
                var fromR = _rateFromMs
                console.warn("Rate: the player went to " + Math.round(player.position / 1000)
                             + " s while paused - back to " + Math.round(fromR / 1000) + " s")
                _cancelRateCheck("play after a paused change")
                seek(fromR / 1000)
            } else if (back > 0 && player.position > 0) {
                seek(Math.max(0, position - back))
            }
            player.play()
            _userPlay()     // (409)
        }
    }

    // (381, B2b) reason for the log: "user" when not given (buttons,
    // menus), "mpris", "sleep timer"
    function pause(reason) {
        var wasPending = _playWhenLoaded
        // (381) A waiting reload would start it again; (review 381) what it
        // was for is kept for the next play (_pendingAfterPause)
        var waitingKind = _pendingReload
        _clearPendingReload("paused")
        _playWhenLoaded = false
        _continueId = -1
        // (290) Already paused (sleep timer after a pause, "Stop" of the
        // headset): nothing to save or count again
        if (!_playingState && !wasPending) {
            _pendingAfterPause(waitingKind)
            return
        }
        if (_playingState) {
            console.warn("Player: pause by " + (reason || "user"))
            _pauseCallAt = Date.now()
            _pausedPosition = player.position
            player.pause()
            _pausedAt = Date.now()
        }
        _pendingAfterPause(waitingKind)
        save()
        // (253) Counted as played: the bar shows the end (0 left) like a
        // played episode; the next "play" starts it again from the beginning.
        // (443, Thomas 9 Dec) Not at once: play within 5 minutes goes on with
        // the last seconds of this episode (before, the NEXT one of the playlist
        // started). The count is made after the 5 minutes, when another episode
        // is loaded and when the app closes (both already call
        // countAsPlayedIfNearEnd)
        if (_nearEnd()) {
            _deferId = episodeId
            _deferAt = Date.now()
            countAtPauseTimer.restart()
        } else {
            countAtPauseTimer.stop()
            _deferId = -1
            _deferAt = 0
        }
    }
    // (443) The count of the pause near the end
    property int _deferId: -1
    property real _deferAt: 0
    Timer {
        id: countAtPauseTimer
        interval: 5 * 60000
        repeat: false
        onTriggered: controller._applyCountAtPause()
    }
    function _applyCountAtPause() {
        var id = _deferId
        _deferId = -1
        _deferAt = 0
        // Still the same episode, still paused (nothing started meanwhile)
        if (id < 0 || id !== episodeId || !hasEpisode || _playingState || _playWhenLoaded || _needsLoad) {
            return
        }
        if (countAsPlayedIfNearEnd()) {
            var end = duration
            _stopPlayer("counted as played at the pause")
            _pendingSeek = -1
            _restoreSeconds = end
            _playedEnd = true
            _needsLoad = true
        }
    }
    property bool _playedEnd: false
    function _notePaused() {
        if (_pausedPosition < 0 && player.position > 0) {
            _pausedPosition = player.position
            _pausedAt = Date.now()
        }
        save()
    }

    // (252) "Count as played when less than … remains": the episode is
    // marked played (and leaves the playlist) without the next one following.
    // Only for episodes clearly longer than the limit; the real end goes
    // through _finished()
    // (443) The condition alone (pause() waits with the count)
    function _nearEnd() {
        var limit = countPlayedBelow * 1000
        if (limit <= 0 || !hasEpisode || _needsLoad || player.duration <= 0 || player.position <= 0) {
            return false
        }
        return !(player.duration <= 4 * limit || player.duration - player.position > limit)
    }
    function countAsPlayedIfNearEnd() {
        if (!_nearEnd()) {
            return false
        }
        console.warn("Episode " + episodeId + " counts as played (" + Math.round((player.duration - player.position) / 1000) + " s left)")
        core.noteHeard(episodeId)
        core.markPlayed(episodeId)
        return true
    }

    function seek(seconds) {
        if (!hasEpisode) {
            return
        }
        _pausedPosition = -1
        _cancelRateCheck("jump")    // (review 382) the user's jump wins
        if (_needsLoad) {
            _restoreSeconds = Math.max(0, duration > 0 ? Math.min(seconds, duration - 1) : seconds)
            _restoreJumped = true
            // (320) A jump into an episode that counted as played: it is the
            // one to go on with, not the next one of the playlist
            _playedEnd = false
            return
        }
        // (233) Limited by the length as shown (the feed's while the player's
        // is unsure)
        var ms = Math.max(0, Math.min(seconds * 1000, duration > 0 ? duration * 1000 - 1000 : seconds * 1000))
        // (233) Where to go back to if the jump fails with a data error
        // (290) the position as shown (a pending jump counts)
        _beforeSeekMs = positionMs
        _seekAt = Date.now()
        _seekRecovered = false
        _lastTargetMs = ms
        // (290) The user's jump wins: the check of a reload would jump back
        // to the old target for up to 15 s ("jumping does not work")
        _verifyTarget = -1
        _verifyLoad = false
        _userSeeked = true
        console.warn("Seek to " + Math.round(ms / 1000) + " s (was " + Math.round(positionMs / 1000)
                     + " s, seekable " + player.seekable + ")")
        if (player.seekable) {
            player.seek(ms)
        } else {
            _pendingSeek = ms
        }
        seekSaveTimer.restart()
    }

    // (290) Quick skips (holding the button) build on the target of the
    // last jump while it is fresh: the player's position lags behind a seek
    property real _lastTargetMs: -1
    // The user jumped since this source was loaded (see save())
    property bool _userSeeked: false

    function skip(seconds) {
        var base = (_lastTargetMs >= 0 && Date.now() - _seekAt < 1500) ? _lastTargetMs : positionMs
        seek(Math.floor(base / 1000) + seconds)
    }

    function nextChapter() {
        if (chapterIndex + 1 < chapters.length) {
            seek(chapters[chapterIndex + 1].start / 1000)
        }
    }

    // In-app "next": next chapter, after the last one the next episode
    // (playlist, else the latest one in progress)
    function next() {
        if (!hasEpisode) {
            return
        }
        if (chapterIndex + 1 < chapters.length) {
            nextChapter()
            return
        }
        nextEpisode()
    }

    // Next episode: playlist, else the latest one in progress
    function nextEpisode() {
        if (!hasEpisode) {
            return
        }
        // (193) A trailer from "Neu": on with its show's first episode
        // (478) In a book its next file; after the last one nothing
        var inBook = !queueMode && core.isLocalBook(podcastId)
        var id = episodeId === _followTrailer && _followUp > 0 ? _followUp
                 : inBook ? core.nextEpisodeOfPodcast(episodeId) : core.nextEpisode(episodeId)
        // (169) Left in its last chapter or in the last 2 minutes: heard -
        // played and out of the playlist (it came back as the next one)
        var last = (chapters.length > 0 && chapterIndex === chapters.length - 1)
                   || (duration > 0 && duration - position < 120)
        var left = (id > 0 && last && !_needsLoad) ? episodeId : -1
        // (186) Left in the middle (without chapters, or before the last
        // one): 188 - skipped means "not to be heard": played as well (out
        // of the playlist); "Recently heard" on the playlist page brings it
        // back
        var skipped = (id > 0 && !last && !_needsLoad) ? episodeId : -1
        var skippedAt = position
        if (id > 0) {
            // A playlist episode continues the playlist; an episode in
            // progress is a single one
            _setQueueMode(!inBook && core.isQueued(id))
            var data = core.episode(id)
            // After _load, which saves the old position first (and puts
            // the new episode at the top of the playlist, 186)
            // (320, code review) What happens to the episode left: also after
            // the question "video over mobile data" (before only when the
            // next one loaded at once)
            _nextFinish = function() {
                if (left > 0) {
                    core.noteHeard(left)
                    core.markPlayed(left)
                } else if (skipped > 0) {
                    // (208) The most surprising rule of 1.2, said once
                    appWindow.showHint("skip", qsTr("Skipped episodes count as played – \"Recently finished\" on the playlist page brings them back, where you left them"))
                    core.noteSkipped(skipped, skippedAt)
                    core.noteHeard(skipped)
                    core.markPlayed(skipped)
                }
            }
            _nextFinishId = id
            _askedMobile = false
            if (_load(id, _startFor(data), true)) {
                _runNextFinish(id)
            } else if (!_askedMobile) {
                // (390, review) Refused (card, no source): nothing to finish later
                _nextFinish = null
                _nextFinishId = -1
            }
        }
    }
    property var _nextFinish: null
    property int _nextFinishId: -1
    function _runNextFinish(id) {
        if (_nextFinish && _nextFinishId === id) {
            var run = _nextFinish
            _nextFinish = null
            _nextFinishId = -1
            run()
        }
    }

    // Second button of the app cover (87, setting "player.coverButton"):
    // "next" (default: chapter, then episode - as next()), "back" (skip
    // back), "forward" (skip forward), "sleep" (sleep timer 15 min / off -
    // handled by the cover), "bookmark" (93: an unnamed bookmark at the
    // current position - handled by the cover)
    property string coverButton: core.setting("player.coverButton", "next")

    function coverAction() {
        if (!hasEpisode) {
            return
        }
        if (coverButton === "back") {
            skip(-skipBackSeconds)
        } else if (coverButton === "forward") {
            skip(skipForwardSeconds)
        } else {
            next()
        }
    }

    // The two buttons of the lock screen and the headset (83, each on its
    // own since 99; the app cover has its own setting since 87). Only
    // actions that fit the arrows the system draws (101 - a bookmark or the
    // sleep timer behind an arrow looked like a fault; they are on the cover):
    //  "player.remotePrev": "chapter" (default: chapter start / previous
    //    chapter, without chapters skip back), "back" (skip back)
    //  "player.remoteNext": "chapters" (default: next chapter, then the next
    //    episode), "episodes" (next episode), "forward" (skip forward)
    // Taken over from "player.remoteButtons" (83-98) when not set yet;
    // "bookmark"/"sleep" of 99-100 fall back to the defaults.
    readonly property string _oldRemote: core.setting("player.remoteButtons", "chapters")
    property string remotePrev: _validPrev(core.setting("player.remotePrev",
                                                        _oldRemote === "chapters" ? "chapter" : "back"))
    property string remoteNextAction: _validNext(core.setting("player.remoteNext",
                                                              _oldRemote === "skip" ? "forward"
                                                              : (_oldRemote === "episodes" ? "episodes" : "chapters")))

    function _validPrev(value) {
        return value === "back" ? "back" : "chapter"
    }

    function _validNext(value) {
        return value === "forward" || value === "episodes" ? value : "chapters"
    }

    function remoteNext() {
        if (!hasEpisode) {
            return
        }
        if (remoteNextAction === "forward") {
            skip(skipForwardSeconds)
        } else if (remoteNextAction === "episodes") {
            nextEpisode()
        } else if (chapters.length === 0) {
            // (290) As "previous" without chapters: skip forward - a stray
            // key must not skip the episode (and count it as played)
            skip(skipForwardSeconds)
        } else {
            next()
        }
    }

    function remotePrevious() {
        if (!hasEpisode) {
            return
        }
        if (remotePrev === "back") {
            skip(-skipBackSeconds)
        } else {
            previous()
        }
    }

    // Lock screen "previous": chapter start / previous chapter, without
    // chapters the usual skip back
    function previous() {
        if (chapters.length > 0) {
            previousChapter()
        } else {
            skip(-skipBackSeconds)
        }
    }

    function previousChapter() {
        if (chapterIndex < 0) {
            seek(0)
            return
        }
        // Within the first seconds of a chapter: to the previous one
        var start = chapters[chapterIndex].start / 1000
        if (position - start > 3 || chapterIndex === 0) {
            seek(start)
        } else {
            seek(chapters[chapterIndex - 1].start / 1000)
        }
    }

    // Changes the podcast's own speed when it has one, else the global one
    function setRate(value) {
        if (podcastRate > 0 && podcastId > 0) {
            podcastRate = value
            core.setSetting("podcast." + podcastId + ".rate", "" + value)
        } else {
            globalRate = value
            core.setSetting("player.rate", "" + value)
        }
    }

    // (290) A position far before where this source was started, with no
    // jump of the user since, is a lost seek (stream/HLS started at its
    // beginning): it must not overwrite the good stored position
    function _positionDoubtful() {
        return !_userSeeked && _loadStartMs > 15000 && player.position < _loadStartMs - 10000
               && (_pendingSeek >= 0 || _verifyTarget >= 0 || Date.now() - _loadAt < 90000)
    }
    property real _loadStartMs: 0
    property real _loadAt: 0
    // (320) The last position seen while playing: what a failed source falls back to
    property real _lastGoodMs: 0
    property int _eosReloads: 0
    // (320) The position that was saved last (seconds): nothing to write, nothing to stamp, when it is the same
    property int _lastSavedPos: -1
    property int _trimmedFor: -1       // (1.7) episode whose chapters from the show notes were checked against the real length
    // (320) The episode that just ended: save() leaves it alone
    property int _playedId: -1
    // (320) When this player last wrote the position (or the stored stamp it
    // started from): a newer one in the database came from somewhere else
    property real _lastSaveSec: 0
    property bool _finishing: false
    // (320) The episode was played already when it was loaded: only a
    // newly set mark counts as "marked behind its back"
    property bool _playedBefore: false

    // reason (351): given by the app (leaving the foreground, closing) - then
    // the outcome goes to the log, the 15-second saves stay quiet
    function save(reason) {
        // (290) Also without a length from the player (streams): the
        // feed's length counts then; not while the position is doubtful
        // (320, code review) An episode that has just ended (outro, end of
        // the media) is played and stays so: _load() of the next one saves
        // the episode left, which wrote its position (end - outro) back and
        // made it unplayed again
        var why = ""
        if (!hasEpisode) {
            why = "no episode"
        } else if (_needsLoad) {
            why = "not loaded (position " + _restoreSeconds + " s kept)"
        } else if (player.position <= 0) {
            why = "player at 0 (state " + player.playbackState + ", status " + player.status + ")"
        } else if (duration <= 0) {
            why = "no length"
        } else if (episodeId === _playedId) {
            why = "just finished"
        } else if (position === _lastSavedPos) {
            // (320, code review) Nothing changed since the last write (paused
            // in the background, locked again): no new stamp - it would beat
            // a later position from another device in the sync
            why = "unchanged (" + position + " s)"
        } else if (_positionDoubtful()) {
            why = "position " + Math.round(player.position / 1000) + " s, started at "
                  + Math.round(_loadStartMs / 1000) + " s (lost jump?)"
            console.warn("Not saved: " + why)
            why = ""
            reason = ""
        } else {
            // (351) Forum 18 Nov / 343: the length may come from the feed
            // only (no length from the player, or the player's far longer -
            // _lengthUnsure). A save in the last 10 s of that length counted
            // as "finished": played, position 0 - the episode started from
            // the beginning next time (and left the playlist). Only the real
            // end (end of media, _finished) or a length the player confirms
            // may finish an episode; else the position is kept as it is.
            var total = duration
            var feedOnly = _playerSeconds <= 0 || _lengthUnsure
            if (feedOnly && (position + 10 >= total || position >= total * 0.99)) {
                total = Math.max(position + 11, Math.ceil(position / 0.99) + 1)
                console.warn("Player: length " + duration + " s only from the feed, at " + position
                             + " s - saved as a position, not as finished")
            }
            core.recordPlayback(episodeId, _startedAt, position, total)
            // (1.7) Only a length the player confirmed: chapters from the show notes behind it go
            if (!feedOnly && _trimmedFor !== episodeId) {
                _trimmedFor = episodeId
                core.confirmedLength(episodeId, _playerSeconds)
            }
            _lastSaveSec = Math.floor(Date.now() / 1000)
            _lastSavedPos = position
            _playedBefore = false
            if (reason) {
                console.warn("Player: saved episode " + episodeId + " at " + position + " of " + total
                             + " s (" + reason + ")")
            }
        }
        // (352) The same reason for the same episode only once (each trip
        // to the background wrote it again)
        if (reason && why !== "" && _lastNotSaved !== episodeId + why) {
            _lastNotSaved = episodeId + why
            console.warn("Player: not saved (" + reason + "): " + why)
        }
        // (244) Listening log; (245) with the episode time
        if (hasEpisode && _listenSecs > 0) {
            _checkListenClock()
            core.logListening(episodeId, _listenSecs, Math.round(_listenMediaMs / 1000))
        }
        _listenSecs = 0
        _listenMediaMs = 0
        _listenSince = Date.now()
    }
    // (317) Never more seconds than went by on the clock since the last
    // save: a "longest day" of 7 h 45 min by 8:45 was seen (14 Nov) - either
    // a night of playing or a counting fault; this caps and tells the journal
    property real _listenSince: Date.now()
    function _checkListenClock() {
        var elapsed = Math.round((Date.now() - _listenSince) / 1000)
        // (320) The clock went back (time sync): nothing to compare with
        if (_listenSince > 0 && elapsed >= 0 && _listenSecs > elapsed + 2) {
            console.warn("Listening log: " + _listenSecs + " s counted in " + elapsed + " s - capped")
            var ratio = Math.max(0, elapsed) / _listenSecs
            _listenSecs = Math.max(0, elapsed)
            _listenMediaMs = _listenMediaMs * ratio
        }
    }
    // (245) Episode allowed to stream video over mobile data (asked once)
    property int _mobileVideoOk: -1
    // (274) The episode whose audio version was chosen instead of the video
    property int _audioOnly: -1
    property int _listenSecs: 0
    property real _listenMediaMs: 0
    property real _listenPos: -1
    // (245) Position check after a reload (watchdog)
    property real _verifyTarget: -1
    property int _verifyTries: 0
    property int _verifyTotal: 0
    property int _verifyTicks: 0

    // (245) Which source plays (log): video version, download, original, archive
    function _logSource() {
        var src = "" + (_sources[_sourceIndex] || "")
        var kind = src.indexOf("file:") === 0 ? "download"
                 : (_sourceIndex === 0 && info.videoVersion ? "video version"
                 : (_sourceIndex === _sources.length - 1 && _sources.length > 2 ? "archive" : "original"))
        console.warn("Playing source " + (_sourceIndex + 1) + "/" + _sources.length + " (" + kind + ")")
    }

    // (245) The version (podcast settings or the switch) changed: the
    // episode playing loads again at its position in the other version
    // (381) forcePlay: a waiting reload (the player was stopped meanwhile)
    function reloadVersion(podcastId, forcePlay) {
        if (!hasEpisode || _needsLoad || (podcastId > 0 && info.podcastId !== podcastId)) {
            return
        }
        // (381, B2b) A load of this episode still on its way (the freeze of
        // the log of 21 Nov: version switched while HLS stalled at 0 %)
        if (_playingState && _loadInFlight()) {
            _queueReload("version")
            return
        }
        var data = core.episode(episodeId)
        if (!data.episodeId) {
            return
        }
        _setInfo(data)
        _videoSeen = false
        _refreshVideo()
        var wasPlaying = _playingState || forcePlay === true
        var ms = _pendingSeek >= 0 ? _pendingSeek : player.position
        // (320, code review) Paused for long: the pipeline may have lost the
        // position (0) - the one noted at the pause counts (as in resume())
        var lostMs = _lostPositionMs()
        if (!wasPlaying && lostMs > ms) {
            ms = lostMs
        }
        if (!wasPlaying) {
            // Paused: loaded in the new version on the next "play", as a
            // restored episode (loading paused needed several presses)
            console.warn("Version changed while paused, loading on play")
            _stopPlayer("version changed while paused")
            _pendingSeek = -1
            _restoreSeconds = Math.floor(ms / 1000)
            _needsLoad = true
            return
        }
        _sources = data.sources
        _sourceIndex = 0
        console.warn("Version changed, reloading at " + Math.round(ms / 1000) + " s")
        _logSource()
        player.stop()
        player.source = ""
        _pendingSeek = ms > 0 ? ms : -1
        if (ms > 15000) {
            _loadStartMs = ms
            _loadAt = Date.now()
            _userSeeked = false
        }
        _verifyTarget = _pendingSeek
        _verifyLoad = false
        _verifyTries = 0
        _verifyTotal = 0
        _verifyWait = 0
        _verifyTicks = 0
        _videoReloadPending = false
        _rateApplied = false
        _clearPendingReload("version now")
        _attachOutput()
        _lastLoadAt = Date.now()
        player.source = _sources[0]
        player.play()
    }

    // (320) Marks the episode as played here itself: the "marked played"
    // signal of the core (listenStateChanged) must not stop the player now
    function _finished() {
        // (review 381) A waiting reload must not start the finished episode again
        _clearPendingReload("episode finished")
        _finishing = true
        try {
            _finishedInner()
        } finally {
            _finishing = false
        }
    }

    // (390b, test 4.335: 3.8-5.2 s "ui blocked" at every change to the next
    // episode) The steps of the change, timed (debug.timing)
    readonly property bool _timingOn: core.setting("debug.timing", "0") === "1"
    property real _stepAt: 0
    property string _stepText: ""
    function _step(name) {
        if (!_timingOn) {
            return
        }
        var now = Date.now()
        _stepText += (_stepText === "" ? "" : ", ") + name + " " + (now - _stepAt) + " ms"
        _stepAt = now
    }
    function _finishedInner() {
        _stepAt = Date.now()
        _stepText = ""
        try {
            _finishedSteps()
        } finally {
            if (_timingOn) {
                console.warn("TIMING episode change: " + _stepText)
            }
        }
    }
    function _finishedSteps() {
        var finished = episodeId
        _playedId = finished
        // (320, code review) "End of the episode" of the sleep timer counts
        // before the trailer and the "next episode of the podcast" branches
        var stopHere = stopAtEnd
        stopAtEnd = false
        // (290) The listening time of this stretch belongs to this episode
        // (before: counted for the next one at its first save)
        if (_listenSecs > 0) {
            _checkListenClock()
            core.logListening(finished, _listenSecs, Math.round(_listenMediaMs / 1000))
            _listenSecs = 0
            _listenMediaMs = 0
            _listenSince = Date.now()
        }
        _step("listening log")
        // (193) The trailer of a new show: its first episode follows
        if (finished === _followTrailer && _followUp > 0 && !stopHere) {
            var follow = _followUp
            core.noteHeard(finished)    // (390b) _load no longer does it for the finished one
            core.markPlayed(finished)
            _setQueueMode(false)
            var followLoaded = _load(follow, _startFor(core.episode(follow)), true, false, true)
            _step("load follow-up")
            if (followLoaded) {
                _playWhenLoaded = true
                followPlayTimer.restart()
                _watchContinue(follow)
            } else if (_cardRefused) {
                // (390, review) As for the next episode of the podcast below
                appWindow.showMessage(qsTr("The next episode is on the memory card, which is not available"))
                _setInfo(core.episode(finished))
                _pendingSeek = -1
                player.stop()
            }
            return
        }
        // (169) The next one first: it is the one after the finished
        // episode's place in the playlist, which markPlayed removes
        var next = core.queueNext(finished)
        _step("queueNext")
        // Also removes it from the playlist (AppCore::markPlayed)
        core.noteHeard(finished)
        _step("noteHeard")
        core.markPlayed(finished)
        _step("markPlayed")
        if (stopHere) {
            next = -1
        }
        // Playlist context: on with the playlist. Otherwise as set.
        // (478) A book goes on with its next file, whatever is set for single episodes
        var mode = queueMode ? "play"
                             : core.isLocalBook(podcastId) ? "podcast" : core.setting("player.afterSingle", "load")
        // (351) The player log: why it goes on - or does not
        console.warn("Player: finished episode " + finished + " - next " + next + ", "
                     + (queueMode ? "playlist mode" : "single episode, after: " + mode)
                     + (stopHere ? ", sleep timer: end of episode" : "")
                     + ", app " + Qt.application.state)
        // (275) "podcast": the next episode of the same podcast plays, the
        // playlist is left alone; none left: stop
        if (mode === "podcast") {
            var following = stopHere ? -1 : core.nextEpisodeOfPodcast(finished)
            if (following > 0) {
                _setQueueMode(false)
                var podcastLoaded = _load(following, _startFor(core.episode(following)), true, false, true)
                _step("load next of the podcast")
                if (podcastLoaded) {
                    _playWhenLoaded = true
                    followPlayTimer.restart()
                    _watchContinue(following)
                    return
                }
                // (390, SD step 5) On the missing card and no stream allowed
                // now: said once, nothing else plays
                if (_cardRefused) {
                    appWindow.showMessage(core.episode(following).local === true
                                          ? qsTr("Folder not reachable (memory card out?)")
                                          : qsTr("The next episode is on the memory card, which is not available"))
                    _setInfo(core.episode(finished))
                    _pendingSeek = -1
                    player.stop()
                }
                return
            }
            next = -1
        }
        if (next > 0 && mode === "play") {
            _setQueueMode(true)
            // (351) An episode that cannot be loaded now (a video without
            // Wi-Fi in the background, no source) stopped the playlist
            // silently: it stays in the playlist, the next one is tried
            // (at most 10)
            var candidate = next
            // (390, SD step 5, rule 5) Skipped because of the missing card:
            // they stay in the playlist, one message for all
            var cardSkipped = 0
            for (var tries = 0; candidate > 0 && tries < 10; tries++) {
                var data = core.episode(candidate)
                _step("episode " + candidate)
                _askedMobile = false
                // (206) As for the trailer's follow-up: play once loaded
                var loaded = _load(candidate, _startFor(data), true, false, true)
                _step("load " + candidate)
                if (loaded) {
                    _playWhenLoaded = true
                    followPlayTimer.restart()
                    _watchContinue(candidate)
                    if (cardSkipped > 0) {
                        appWindow.showMessage(qsTr("%n playlist episodes on the memory card left out – they stay in the playlist", "", cardSkipped))
                    }
                    return
                }
                if (_cardRefused) {
                    cardSkipped += 1
                }
                // The mobile-data question is open (app in front): its
                // answer loads the episode - nothing else is tried
                if (_askedMobile) {
                    _askedMobile = false
                    return
                }
                console.warn("Player: episode " + candidate + " cannot be played now - trying the next one")
                var following = core.queueNext(candidate)
                candidate = following === next ? -1 : following
            }
            console.warn("Player: no playlist episode could be started")
            if (cardSkipped > 0) {
                appWindow.showMessage(qsTr("No playlist episode can be played now – the memory card is not available"))
            }
            _setInfo(core.episode(finished))
            _pendingSeek = -1
            player.stop()
        } else if (next > 0 && mode === "load") {
            // Ready in the player bar, one tap continues the playlist
            _setQueueMode(true)
            _prepare(next)
            _step("prepare")
        } else if (next <= 0 && core.setting("player.autoClose", "1") === "1") {
            // (390, PLAYER-CLOSE-DESIGN §8) Nothing follows: the player closes
            // (also at "Episode end" of the sleep timer); all was saved and
            // marked above, so no save here
            closeEpisode(false)
            _step("close")
        } else {
            // Stays selected (player bar, lock screen) at the beginning
            _setInfo(core.episode(finished))
            _pendingSeek = -1
            player.stop()
            _step("stop")
        }
    }

    // Shows an episode paused at its stored position without loading the
    // media yet (as after a restart, see restore())
    function _prepare(id) {
        var data = core.episode(id)
        if (!data.episodeId) {
            return
        }
        _clearPendingReload("next episode prepared")
        _stopPlayer("next episode prepared")
        _pendingSeek = -1
        _setInfo(data)
        _restoreSeconds = _startFor(data)
        _restoreJumped = false
        _playedEnd = false
        _playedId = -1
        _lastSaveSec = data.positionUpdated || 0
        _playedBefore = data.played === true
        _beforeSeekMs = -1
        _seekAt = 0
        _seekRecovered = false
        _lastSavedPos = -1
        _needsLoad = true
        episodeId = id
        core.setSetting("player.last", "" + id)
    }

    // (390, SD step 5, rule 4) The card of the file playing went away (no
    // error needed: the scan saw it)
    Connections {
        target: core
        onRemovableCardsChanged: {
            if (controller.hasEpisode && !controller._needsLoad && controller.info.onCard === true
                    && ("" + controller.mediaPlayer.source).indexOf("file:") === 0
                    && core.cardMissingFor(controller.episodeId)) {
                controller._cardGone("card removed")
            }
        }
    }

    property string _cardErrorText: ""
    property bool _cardEndPending: false
    Timer {
        id: cardErrorTimer
        interval: 4000
        onTriggered: {
            var wasEnd = controller._cardEndPending
            controller._cardEndPending = false
            if (!controller.hasEpisode || controller._needsLoad
                    || ("" + controller.mediaPlayer.source).indexOf("file:") !== 0) {
                return      // handled meanwhile (card change seen, closed, another load)
            }
            if (core.cardMissingFor(controller.episodeId)) {
                controller._cardGone(wasEnd ? "end of media" : "playback error")
            } else if (wasEnd) {
                controller._finished()      // the card is there: a real (early) end
            } else {
                controller._cannotPlay(controller._cardErrorText)
            }
        }
    }

    // (479) A file that cannot be played: said, and a book goes on with its next file
    // (from a timer: not a new load within the error signal of the player)
    property int _brokenId: -1
    property int _brokenRun: 0        // broken files one after the other
    property double _brokenAt: 0
    function _cannotPlay(reason) {
        if (info.local === true && !queueMode && !stopAtEnd && core.isLocalBook(podcastId)) {
            _brokenId = episodeId
            brokenTimer.restart()
            error(qsTr("Cannot play: %1").arg(title))
        } else {
            error(qsTr("Cannot play: %1").arg(reason))
        }
    }
    Timer {
        id: brokenTimer
        interval: 400
        onTriggered: {
            var broken = controller._brokenId
            controller._brokenId = -1
            if (broken < 0 || broken !== controller.episodeId || controller.queueMode) {
                return      // another one was chosen meanwhile
            }
            // (review) A book in a format the phone cannot play: not through all its files
            var now = Date.now()
            controller._brokenRun = now - controller._brokenAt < 60000 ? controller._brokenRun + 1 : 1
            controller._brokenAt = now
            if (controller._brokenRun >= 5) {
                controller._brokenRun = 0
                controller._brokenAt = 0
                console.warn("Player: 5 files of a book in a row cannot be played - stopped")
                controller.error(qsTr("Several files in a row cannot be played"))
                return
            }
            var following = core.nextEpisodeOfPodcast(broken)
            console.warn("Player: file " + broken + " of a book cannot be played - next " + following)
            if (following > 0
                    && controller._load(following, controller._startFor(core.episode(following)), true, false, true) === true) {
                controller._playWhenLoaded = true
                followPlayTimer.restart()
                controller._watchContinue(following)
            } else if (following > 0 && controller._cardRefused) {
                controller.error(qsTr("Folder not reachable (memory card out?)"))
            }
        }
    }
    // (479) The folder was read again: a renamed file shows its new name, and is found by it
    Connections {
        target: core
        onLocalBookScanned: {
            if (!readable || !controller.hasEpisode || controller.podcastId !== podcastId) {
                return
            }
            var data = core.episode(controller.episodeId)
            if (!data.episodeId) {
                return
            }
            controller._setInfo(data)
            if (data.sources.length > 0 && data.sources.length === controller._sources.length) {
                controller._sources = data.sources
            }
        }
    }

    // (390, SD step 5, rule 4) Stop, release the file, keep the last good
    // position (the player may say 0 after the error); play later follows
    // rule 2 (stream on Wi-Fi, question on mobile data)
    function _cardGone(why) {
        // (390, review) Paused: where it was paused (a jump while paused
        // moves it); card removed without an error: where the player is;
        // after an error the player may say 0 - the last position played
        var keepMs = _pausedPosition > 0 ? _pausedPosition
                   : (why === "card removed" && player.position > 0 ? player.position : _lastGoodMs)
        var keep = Math.floor(Math.max(0, keepMs) / 1000)
        console.warn("Player: episode " + episodeId + " - the memory card is not available (" + why
                     + "), stopped at " + keep + " s")
        _clearPendingReload("memory card not available")
        _playWhenLoaded = false
        _continueId = -1
        _pendingSeek = -1
        if (keep > 0 && episodeId !== _playedId && keep !== _lastSavedPos) {
            // Never "finished" from here: the length is at least 11 s beyond
            // (unknown length: 0, nothing invented is stored)
            var total = duration > 0 ? Math.max(duration, keep + 11) : 0
            core.recordPlayback(episodeId, _startedAt, keep, total)
            _lastSavedPos = keep
        }
        _stopPlayer("memory card not available")
        if (("" + player.source) !== "") {
            player.stop()
            player.source = ""
        }
        _restoreSeconds = keep
        _restoreJumped = false
        _playedEnd = false
        _needsLoad = true
        cardUnavailable()
    }

    // (390, PLAYER-CLOSE-DESIGN §8) Nothing loaded afterwards: the file or
    // stream is released, the bar goes, MPRIS stops, "player.last" is
    // cleared. saveFirst: the manual close (position and listening time
    // saved first); at the end of an episode (false) all was saved already.
    // The playlist is not touched.
    property bool _closing: false
    function closeEpisode(saveFirst) {
        if (!hasEpisode || _closing) {
            return
        }
        console.warn("Player: closing episode " + episodeId + (saveFirst ? "" : " (nothing left to play)"))
        if (saveFirst) {
            if (_playingState) {
                pause("close")
            } else {
                save("closed")
            }
        }
        _closing = true
        closing()
        stopAtEnd = false
        rateKickTimer.stop()
        videoRateTimer.stop()
        rateCheckTimer.stop()
        rateBackTimer.stop()
        followPlayTimer.stop()
        continueTimer.stop()
        bgDetachTimer.stop()
        pendingReloadTimer.stop()
        seekSaveTimer.stop()
        _clearPendingReload("closed")
        _cancelRateCheck("closed")
        _continueId = -1
        _followTrailer = -1
        _followUp = -1
        _nextFinish = null
        _nextFinishId = -1
        _playWhenLoaded = false
        _pendingSeek = -1
        _verifyTarget = -1
        _verifyLoad = false
        _restoreSeconds = 0
        _restoreJumped = false
        _playedEnd = false
        _playedBefore = false
        _rateApplied = false
        _refreshPodcastId = -1
        _refreshTried = false
        cardErrorTimer.stop()
        _cardEndPending = false
        stuck = false
        if (("" + player.source) !== "") {
            player.stop()
            player.source = ""
        }
        _sources = []
        _sourceIndex = 0
        _needsLoad = false
        episodeId = -1
        _playedId = -1
        _setInfo({})
        core.setSetting("player.last", "")
        _closing = false
    }

    // (391, 4.336) A stream without any connection: said in words, no second
    // source, no feed update (both would fail within milliseconds again)
    function _offlineFor(source) {
        var s = "" + source
        if (s.indexOf("http") !== 0) return false
        // (391, review) A local archive (rclone on 127.0.0.1) works without a network
        if (/^https?:\/\/(127\.|localhost[:\/]|\[::1\])/.test(s)) return false
        return !core.hasNetwork()
    }

    function _tryNextSource() {
        if (_sourceIndex + 1 < _sources.length && _offlineFor(_sources[_sourceIndex + 1])) {
            console.warn("Player: no network connection - next source not tried")
            error(qsTr("No network connection"))
            return
        }
        if (_sourceIndex + 1 < _sources.length) {
            _pendingSeek = player.position > 0 ? player.position : (_pendingSeek >= 0 ? _pendingSeek : (_lastGoodMs > 0 ? _lastGoodMs : -1))
            _sourceIndex += 1
            _videoReloadPending = false
            _logSource()
            _rateApplied = false
            _attachOutput()
            _lastLoadAt = Date.now()
            player.source = _sources[_sourceIndex]
            player.play()
        } else if (info.local === true) {
            _cannotPlay(player.errorString)     // (479) no feed that could have fresh links
        } else if (_offlineFor(_sources[_sourceIndex])) {
            console.warn("Player: no network connection - feed not updated")
            error(qsTr("No network connection"))
        } else if (!_refreshTried && info.podcastId > 0) {
            // Maybe an expired link: fresh links from the feed, then again
            _refreshTried = true
            _refreshPodcastId = info.podcastId
            _refreshSeconds = player.position > 0 ? player.position / 1000
                                                  : (_pendingSeek >= 0 ? _pendingSeek / 1000 : _lastGoodMs / 1000)
            console.warn("Playback failed, updating the feed of podcast " + info.podcastId)
            core.refreshPodcast(info.podcastId)
        } else {
            error(qsTr("Cannot play: %1").arg(player.errorString))
        }
    }

    Connections {
        target: core
        onPodcastRefreshed: {
            if (podcastId !== controller._refreshPodcastId) {
                return
            }
            controller._refreshPodcastId = -1
            if (ok) {
                controller._load(controller.episodeId, controller._refreshSeconds, true, true)
            } else {
                controller.error(qsTr("Cannot play: %1").arg(controller.mediaPlayer.errorString))
            }
        }
    }

    // (320, code review) The listening state of the episode in the player
    // changed behind its back: marked as played (menus, "older ones", folder,
    // group) or a position from the sync. save() would write the old state
    // back at the next tick (also to the sync server). Only when it is not
    // playing: someone who goes on listening wants the position kept.
    function _isFinishedPosition() {
        return duration > 0 && position > 0 && (position + 10 >= duration || position >= duration * 0.99)
    }
    function _listenStateChanged() {
        if (!hasEpisode || _finishing || _playingState || _playWhenLoaded) {
            return
        }
        var d = core.episode(episodeId)
        if (!d.episodeId) {
            return
        }
        if (d.played === true) {
            // As "counts as played" at the pause near the end: the bar shows
            // the end, play goes on with the playlist
            if (_playedBefore || _playedEnd || _isFinishedPosition()) {
                return
            }
            _playedBefore = true
            var end = duration
            if (!_needsLoad) {
                player.stop()
                _pendingSeek = -1
            }
            _restoreSeconds = end
            _playedEnd = true
            _needsLoad = true
            _playedId = -1
            return
        }
        // A newer position from another device: load there on the next play
        if ((d.positionUpdated || 0) > _lastSaveSec && Math.abs((d.position || 0) - position) > 5 && !_restoreJumped) {
            _lastSaveSec = d.positionUpdated || 0
            if (!_needsLoad) {
                player.stop()
                _pendingSeek = -1
            }
            _setInfo(d)
            _restoreSeconds = _startFor(d)
            _restoreJumped = false
            _playedEnd = false
            _needsLoad = true
        }
    }
    Connections {
        target: core
        onListenStateChanged: controller._listenStateChanged()
    }

    // Refresh the shown data (chapters loaded, downloaded, ...) without
    // touching the running playback
    Connections {
        target: core
        onEpisodeChanged: {
            if (episodeId === controller.episodeId) {
                controller._setInfo(core.episode(controller.episodeId))
                // (337, review 16 Nov) Counted as played (pause near the end)
                // and then unplayed again (➕ on a heard episode, "Mark as
                // unplayed"): play starts this episode again, not the next one
                if (controller._needsLoad && controller._playedEnd && controller.info.played !== true) {
                    controller._playedEnd = false
                    controller._playedBefore = false
                    controller._restoreJumped = false
                }
                // Position changed elsewhere (sync) before the first play
                // (290) not after the user jumped in this state (seek())
                if (controller._needsLoad && !controller._restoreJumped) {
                    controller._restoreSeconds = controller._startFor(controller.info)
                }
            }
        }
    }

    // Last episode of the previous session: shown at its position, loaded
    // on the first play
    function restore() {
        var last = parseInt(core.setting("player.last", "-1"))
        if (last > 0) {
            var data = core.episode(last)
            if (data.episodeId && data.sources.length > 0) {
                _setInfo(data)
                _restoreSeconds = _startFor(data)
                _lastSaveSec = data.positionUpdated || 0
                _playedBefore = data.played === true
                _needsLoad = true
                episodeId = last
                // (351) The player log: where the last session left off
                console.warn("Player: restored episode " + last + " at " + _restoreSeconds + " s (stored "
                             + (data.position || 0) + " s, " + (data.played ? "played" : "unplayed")
                             + ", playlist mode " + queueMode + ")")
            } else {
                console.warn("Player: last episode " + last + " not restored (gone or no source)")
            }
        }
    }
}
