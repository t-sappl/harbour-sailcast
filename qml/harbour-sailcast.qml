// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Share 1.0
import Nemo.DBus 2.0
import Nemo.KeepAlive 1.2
import "TimeFormat.js" as TimeFormat
import harbour.sailcast 1.0
import "pages"
import "cover"

ApplicationWindow {
    id: appWindow

    property alias player: playerController
    // (378) Video trace lines ("VT ...") for measuring: on with the hidden
    // setting video.debugPark (any value). (399, B4) The parking variants of
    // the measurement are gone: the output waits in one 1x1 pixel.
    readonly property bool videoTrace: core.setting("video.debugPark", "") !== ""
    readonly property real _vtStart: Date.now()
    function vt(text) {
        if (videoTrace) {
            console.warn("VT " + (Date.now() - _vtStart) + " ms " + text)
        }
    }
    property alias videoParking: videoParkingItem
    // (399) Last values of Settings > Downloads, shown while the page opens
    property var downloadStatsCache: null
    property var misplacedCache: null
    // (401b) The Sailfish folder picker of "Folder on the memory card" is open
    // (its sub-pages carry none of our names): no player bar over it
    property bool cardPickerOpen: false
    // (381, VIDEO-PLAN.md section 12) One video output for the whole app
    // that moves between the pages' hosts and the parking spot (no reload
    // when the page changes). (399, B4) The path of 1.3 (one output per
    // episode page, video.movingOutput = 0) is gone.
    // Hosts offered by the pages (picture area, full screen): the last one
    // registered that is still there shows the picture; none = parking spot
    property var _videoHosts: []
    function registerVideoHost(item) {
        if (!item) {
            return
        }
        if (_videoHosts.indexOf(item) < 0) {
            var hosts = _videoHosts.slice()
            hosts.push(item)
            _videoHosts = hosts
        }
        _applyVideoHost()
    }
    function unregisterVideoHost(item) {
        var at = _videoHosts.indexOf(item)
        if (at >= 0) {
            var hosts = _videoHosts.slice()
            hosts.splice(at, 1)
            _videoHosts = hosts
        }
        _applyVideoHost()
    }
    function _applyVideoHost() {
        // (review 381) A host that is gone (no parent any more) is dropped
        var hosts = []
        for (var i = 0; i < _videoHosts.length; ++i) {
            if (_videoHosts[i] && _videoHosts[i].parent) {
                hosts.push(_videoHosts[i])
            }
        }
        if (hosts.length !== _videoHosts.length) {
            _videoHosts = hosts
        }
        moveVideoTo(hosts.length > 0 ? hosts[hosts.length - 1] : null)
    }
    // (VIDEO-PLAN 10.1) Atomic move, never through "no parent"
    function moveVideoTo(item) {
        var target = item || videoParkingItem
        if (appVideo.parent === target) {
            return
        }
        appVideo.anchors.fill = undefined
        appVideo.parent = target
        appVideo.anchors.fill = target
        console.warn("Video: host " + (item ? (item.objectName || "page") : "parking spot"))
    }
    property alias sleepTimer: sleepTimerInstance

    // Height of the mini player while it is shown - the lists end above it
    // (0 in landscape: the player is a column on the right there)
    readonly property real playerBarHeight: playerBar.shown ? playerBar.height : 0

    // Landscape (54, as in Sailwave): the overlay layer follows the current
    // page's size and rotation; with an episode the player becomes a column
    // on the right (PlayerPanel) and the pages end left of it.
    readonly property bool landscapeLayout: uiLayer.width > uiLayer.height
    readonly property real playerPanelFullWidth: Math.round(uiLayer.width * 0.38)
    readonly property real playerPanelWidth: landscapeLayout && playerBar.wanted ? playerPanelFullWidth : 0

    cover: CoverPage {}
    // Portrait and landscape (54). allowedOrientations alone is not enough:
    // the pages take theirs from _defaultPageOrientations (portrait only on
    // phones) - both are needed, as in Sailwave and Sailfeed (55)
    allowedOrientations: Orientation.All
    _defaultPageOrientations: Orientation.All

    PlayerController {
        id: playerController
        onError: appWindow.showMessage(message)
        // (390, SD step 5) The card of the file playing went away: stopped,
        // position kept; the message offers to close the episode
        onCardUnavailable: {
            // (390, review) No fade-out for nothing; the close applies only to
            // the episode the message was about
            sleepTimerInstance.cancel()
            var cardEpisode = playerController.episodeId
            messageBanner.show(qsTr("The file is on the memory card, which is not available"),
                               qsTr("Close episode"), function() {
                                   if (playerController.episodeId === cardEpisode && playerController._needsLoad) {
                                       playerController.closeEpisode(true)
                                   }
                               })
        }
        // (390, PLAYER-CLOSE-DESIGN) Closing: no sleep timer for nothing, the bar folds in
        onClosing: {
            sleepTimerInstance.cancel()
            playerBar.expanded = false
            playerBar.sleepSelectorOpen = false
        }
        // (381) The output it attaches in its loads
        videoOutputItem: appVideo.output
    }

    SleepTimer {
        id: sleepTimerInstance
        mediaPlayer: playerController.mediaPlayer
        controller: playerController
        fadeOut: true
        onExpired: playerController.pause("sleep timer")
        // (409) Started by itself / switched off for the window: said, never silent
        onAutoStarted: appWindow.showMessage(why === "extend"
                                             ? qsTr("Sleep timer started again: %n min", "", minutes)
                                             : qsTr("Sleep timer started: %n min", "", minutes))
        onAutoDismissed: appWindow.showMessage(qsTr("No automatic sleep timer until %1")
                                               .arg(Qt.formatTime(until, Qt.DefaultLocaleShortDate)))
    }
    Connections {
        target: playerController
        onUserPlay: sleepTimerInstance.noteExplicitPlay()
    }

    // Lock screen and headset controls; a Loader so that a missing
    // Amber.Mpris plugin only disables them (as in Sailwave)
    Loader {
        id: mprisLoader
        source: "MprisIntegration.qml"
        onStatusChanged: {
            if (status === Loader.Error) {
                console.warn("Amber.Mpris not available - no lock screen controls")
            }
        }
    }

    // Pauses other MPRIS players when Sailcast starts, and decides what the
    // headset key means while Sailcast is paused (see MprisOthers.qml).
    // Optional, like the Loader above.
    Loader {
        id: mprisOthersLoader
        source: "MprisOthers.qml"
        asynchronous: false
        onStatusChanged: {
            if (status === Loader.Error) {
                console.warn("MprisOthers not available - other players are not paused")
            }
        }
    }

    // Pauses other playing MPRIS players; returns how many (0 if the
    // MprisOthers module is not available)
    function pauseOtherPlayers() {
        return mprisOthersLoader.item ? mprisOthersLoader.item.pauseOthers() : 0
    }

    // Continues another player that was paused after Sailcast
    function resumeOtherPlayer() {
        return mprisOthersLoader.item ? mprisOthersLoader.item.resumeLatestOther() : false
    }

    // Image for MPRIS / the lock screen: episode image with the podcast
    // cover as a badge, composed in C++ (works in the background too, see
    // src/artcomposer.h). Until it is ready, the plain image.
    readonly property string artKey: player.hasEpisode ? player.episodeImageUrl + "|" + player.coverUrl : ""
    property string _composedKey: ""
    property string _composedPath: ""
    readonly property string mprisArtUrl: _composedKey === artKey && _composedPath.length > 0
                                          ? "file://" + _composedPath : covers.url(player.imageUrl)

    function _cached(url) {
        var local = covers.url(url)
        return local.length > 0 ? local : url
    }

    onArtKeyChanged: artTimer.restart()

    // Bundles the changes of one episode switch into one job
    Timer {
        id: artTimer
        interval: 150
        onTriggered: {
            if (appWindow.artKey.length === 0) {
                return
            }
            var episodeImage = appWindow.player.episodeImageUrl
            var cover = appWindow.player.coverUrl
            var album = episodeImage.length > 0 && episodeImage !== cover ? appWindow._cached(episodeImage) : ""
            var logos = cover.length > 0 ? [appWindow._cached(cover)] : []
            if (album.length === 0 && logos.length === 0) {
                return
            }
            artComposer.compose(album, logos, appWindow.artKey)
        }
    }

    ArtComposer {
        id: artComposer
        userAgent: "Sailcast"
        imageSize: 512
        onComposed: {
            appWindow._composedKey = key
            appWindow._composedPath = path
        }
    }

    function showMessage(text) {
        messageBanner.show(text)
    }
    function showActionMessage(text, action, callback) {
        messageBanner.show(text, action, callback)
    }

    // (390b) A page refresh after a data change, timed for debug.timing
    // (lines only from 20 ms on)
    readonly property bool _timingOn: core.setting("debug.timing", "0") === "1"
    function timed(name, work) {
        if (!_timingOn) {
            work()
            return
        }
        var start = Date.now()
        work()
        var ms = Date.now() - start
        if (ms >= 20) {
            console.warn("TIMING page refresh " + name + ": " + ms + " ms")
        }
    }

    // (398, TODO 12/14b) The phone stays awake while downloads are moved (a
    // long copy to a slow card); every end of the job ends it (moveStatus)
    KeepAlive {
        enabled: core.moveStatus.running === true
    }
    // (398) "Move downloads …": the confirmation for one podcast
    function askMove(podcastId) {
        pageStack.push(Qt.resolvedUrl("pages/MoveConfirmDialog.qml"), { podcastId: podcastId })
    }

    Connections {
        target: core
        onMessage: appWindow.showMessage(text)
        onMessageOver: messageBanner.drop(text)     // (473)
        onNextcloudOldHint: {
            // Not where the row with "Clean up …" stands anyway
            if (pageStack.currentPage && pageStack.currentPage.objectName === "settingsBackupPage") {
                return
            }
            appWindow.showHint("cloudOldCopies",
                qsTr("Backups are packed now. Older, larger copies in the Nextcloud can be cleaned up: Settings → Backup and restore"))
        }
        // (398) The end of a move, with the numbers; "Open" shows the
        // podcast's settings (the place and the button are there)
        onMoveFinished: {
            var movedId = podcastId
            // (401b, Thomas 27 Nov) No "Open" where it would only open the page
            // shown already (Settings -> Downloads, the podcast's settings)
            var current = pageStack.currentPage
            var here = current && (current.objectName === "settingsDownloadsPage"
                                   || ((current.objectName === "podcastSettingsPage" || current.objectName === "podcastFilesPage")
                                       && current.podcastId === movedId))
            if (movedId > 0 && !here) {
                messageBanner.show(text, qsTr("Open"), function() {
                    // (405) The page "Files" of the podcast: location, move, rescan
                    pageStack.push(Qt.resolvedUrl("pages/PodcastFilesPage.qml"), { podcastId: movedId })
                })
            } else {
                messageBanner.show(text)
            }
        }
        // (389) Files of a podcast are no longer on the memory card: the
        // Downloads page asks what to do (rescan or remove the entries)
        onCardNoticeAppeared: {
            var text = podcasts > 1
                ? qsTr("%n podcasts have files that are no longer on the memory card", "", podcasts)
                : (folderGone
                   ? qsTr("The folder of %1 on the memory card is gone").arg(title)
                   : qsTr("%n files of %1 are no longer on the memory card", "", missing).arg(title))
            messageBanner.show(text, qsTr("Open"), function() { appWindow.openDownloads() })
        }
        // (392) A different memory card where the card of the downloads was
        onNewCardInserted: {
            messageBanner.show(qsTr("A different memory card was inserted"), qsTr("Open"),
                               function() { appWindow.openNewCardDialog() })
        }
        // (392) A card download asked for while that is undecided
        onCardDecisionNeeded: {
            messageBanner.show(qsTr("New memory card – tap to decide"), qsTr("Open"),
                               function() { appWindow.openNewCardDialog() })
        }
        // (385) A new subscription: opens its page from the message
        onSubscribedMessage: {
            var id = podcastId
            messageBanner.show(qsTr("%1 subscribed").arg(title), qsTr("Open"), function() {
                pageStack.push(Qt.resolvedUrl("pages/EpisodesPage.qml"), { podcastId: id })
            })
        }
    }

    // --- Countdowns started from context menus (25) ---
    // A function created inside a ContextMenu loses its QML context when the
    // menu is destroyed after closing; when the countdown ended, "core" could
    // not be reached any more and nothing happened (unsubscribing and
    // deleting downloads from lists, 11-24). These functions and their
    // callbacks belong to the window, which lives as long as the app.
    CountdownPopup {
        id: windowRemorse
        z: 200
        onCanceled: appWindow._countdownId = 0
    }
    // (466, review) The podcast whose unsubscribe countdown runs; choosing to keep it meanwhile
    // ("Unsubscribe …" stays open under the countdown) ends the countdown
    property int _countdownId: 0
    property string _countdownText: ""      // another countdown replaces the one running
    function cancelUnsubscribeCountdown(podcastId) {
        if (_countdownId === podcastId && windowRemorse.active && windowRemorse.text === _countdownText) {
            windowRemorse.cancel()
        }
    }

    // (314) Selection mode (Downloads): the bar at the bottom of the page
    // needs the room, so the player bar folds in (the user may open it again)
    function collapsePlayerBar() {
        playerBar.expanded = false
        playerBar.sleepSelectorOpen = false
    }

    // (435, device test) "Keep …" / "Stop keeping …" from an episode's context menu: as in
    // the pulley of the episode page; here because the menu is gone when the dialog answers
    function askKeep(episodeId) {
        if (!core.keepMovesFile(episodeId)) {
            core.keepEpisode(episodeId)
            return
        }
        var info = core.episode(episodeId)
        var dialog = pageStack.push(Qt.resolvedUrl("pages/KeepConfirmDialog.qml"),
                                    { podcastId: info.podcastId || 0, episodeId: episodeId })
        dialog.accepted.connect(function() {
            appWindow.withPlayerClosed(episodeId, function() { core.keepEpisode(episodeId) })
        })
    }
    function askStopKeeping(episodeId) {
        var info = core.episode(episodeId)
        var dialog = pageStack.push(Qt.resolvedUrl("pages/KeepConfirmDialog.qml"),
                                    { podcastId: info.podcastId || 0, episodeId: episodeId, stop: true })
        dialog.accepted.connect(function() {
            if (dialog.alsoDelete) {
                appWindow.stopKeepingSeveral([episodeId], true, dialog.deleteCount)
            } else {
                core.stopKeeping(episodeId)
            }
        })
    }
    // (489) "Stop keeping" of several downloads; with "Also delete the downloads" after the
    // countdown, as "Delete"
    function stopKeepingSeveral(episodeIds, alsoDelete, deleteCount) {
        if (!alsoDelete || deleteCount <= 0) {
            core.stopKeepingEpisodes(episodeIds, alsoDelete)
            return
        }
        windowRemorse.run(qsTr("Deleting %n downloads", "", deleteCount),
                          function() { core.stopKeepingEpisodes(episodeIds, true) },
                          undefined, "stop and delete " + episodeIds.join(","))
    }
    // (488) The actions of the countdowns on a row (ListItem.remorseAction). Made here: they
    // live as long as the app, with ids only - the row may be gone when they run
    function deleteDownloadAction(episodeId) {
        return function() { core.deleteDownload(episodeId) }
    }
    function deleteBookmarkAction(bookmarkId) {
        return function() { core.removeBookmark(bookmarkId) }
    }

    // (488) Kept: nothing to count down, deleteDownload says at once that the file stays
    function refuseKeptDelete(episodeId) {
        if (!core.canStopKeeping(episodeId)) {
            return false
        }
        core.deleteDownload(episodeId)
        return true
    }
    // (488) A countdown of a row (RemorseItem) that has not run yet: counting, or swiping away.
    // Lists with a JS array as model are not built anew meanwhile (the row would take it along)
    function rowCountdownBusy(countdown) {
        return !!countdown && (countdown.pending || (countdown.state === "active" && !countdown._triggered))
    }

    function remorseDeleteDownload(episodeId) {
        if (refuseKeptDelete(episodeId)) {
            return
        }
        // (390) The episode in the player: asked to close it first
        withPlayerClosed(episodeId, function() {
            windowRemorse.run(qsTr("Deleting download"), function() { core.deleteDownload(episodeId) },
                              undefined, "download " + episodeId)
        })
    }

    // Sharing an episode (83): link to its web page (AppCore::shareLink) in
    // the format of the browser's link sharing, so mail, messages and the
    // clipboard take it as a link. Here and not in a context menu (25).
    ShareAction {
        id: episodeShare
        mimeType: "text/x-url"
    }

    function shareEpisode(episodeId, seconds) {
        // (479) A text as for everything else that is shared
        var share = core.episodeShareText(episodeId, Math.floor(seconds || 0))
        if (!share.text) {
            showMessage(qsTr("This episode has no address that can be shared"))
            return
        }
        shareText(share, qsTr("Share episode"))
    }

    // (436) Bookmarks as text (AppCore::bookmarkShareText): subject for mail,
    // the text with the link in the format of episode sharing
    function shareText(share, title) {
        if (!share || !share.text) {
            return
        }
        episodeShare.title = title || qsTr("Share bookmark")
        // (437) No linkTitle: the share menu puts it into the text, so the
        // first line stood twice (the text starts with it anyway)
        episodeShare.resources = [{ "type": "text/x-url", "status": share.text }]
        episodeShare.trigger()
    }
    function shareBookmark(bookmarkId) {
        shareText(core.bookmarkShareText(bookmarkId))
    }
    // (446) A podcast or a folder as text (SharePodcastPage)
    function sharePodcastText(podcastId, lang) {
        shareText(core.podcastShareText(podcastId, lang || ""), qsTr("Share podcast"))
    }
    function shareFolderText(folderId, lang) {
        shareText(core.folderShareText(folderId, lang || ""), qsTr("Share folder"))
    }
    function shareEpisodeBookmarks(episodeId) {
        shareText(core.episodeBookmarksShareText(episodeId))
    }

    // (412) "By itself …" line of the sleep selector (bar and landscape panel):
    // Settings → Playback and playlist, scrolled to the sleep timer.
    function openSleepSettings() {
        pageStack.push(Qt.resolvedUrl("pages/SettingsPlaybackPage.qml"), { scrollToSleep: true })
    }

    // (417) "On again" in the sleep choices (bar, landscape panel) and on the
    // settings page: started now (its own banner) or said
    function resumeSleepAuto() {
        if (!sleepTimerInstance.resumeAuto()) {
            showMessage(qsTr("Automatic sleep timer on again"))
        }
    }

    // Sleep timer with an own duration (121): hours and minutes in the
    // time picker, started at once; remembered as the last duration
    function chooseSleepTime() {
        var last = parseInt(core.setting("player.sleepMinutes", "30"))
        if (isNaN(last) || last <= 0) {
            last = 30
        }
        var dialog = pageStack.push("Sailfish.Silica.TimePickerDialog", {
                                        hourMode: DateTime.TwentyFourHours,
                                        hour: Math.floor(last / 60),
                                        minute: last % 60
                                    })
        dialog.accepted.connect(function() {
            var minutes = dialog.hour * 60 + dialog.minute
            if (minutes <= 0) {
                return
            }
            core.setSetting("player.sleepMinutes", "" + minutes)
            appWindow.player.stopAtEnd = false
            appWindow.sleepTimer.start(minutes)
            showMessage(qsTr("Sleep timer: %n min", "", minutes))
        })
    }

    // Sharing the downloaded file (120), e.g. by mail or Bluetooth
    ShareAction {
        id: fileShare
    }

    function shareEpisodeFile(episodeId) {
        var path = core.downloadPath(episodeId)
        if (path.length === 0) {
            showMessage(qsTr("The episode is not downloaded"))
            return
        }
        fileShare.title = qsTr("Share file")
        fileShare.mimeType = core.mimeType(episodeId)
        fileShare.resources = [path]
        fileShare.trigger()
    }

    // (352) The app's log (About → Share log)
    function shareLogFile(path) {
        fileShare.title = qsTr("Share log")
        fileShare.mimeType = "text/plain"
        fileShare.resources = [path]
        fileShare.trigger()
    }

    // --- Sailcast as a share target (84) ---
    // .desktop: one share method "podcast" for links (text/x-url, from the
    // browser) and text (text/plain), ExecDBus so a share also starts the app; the
    // D-Bus name (OrganizationName.ApplicationName) is registered in main()
    // once this QML is loaded. Own adaptors instead of ShareProvider: the
    // browser shares a link as {type, linkTitle, status}, which
    // ShareProvider rejects (no "name"/"data"). Whatever arrives goes into
    // the field of "Search / add podcast": an address is checked, other
    // text searched.
    readonly property string dbusName: "harbour-sailcast.harbour-sailcast"

    // One entry in the sharing menu (85) for links and text: the path is
    // /share/<method of the .desktop file>
    DBusAdaptor {
        service: appWindow.dbusName
        path: "/share/podcast"
        iface: "org.sailfishos.share"
        function share(shareConfiguration) { appWindow.receiveShare(shareConfiguration) }
    }

    // (440) The same for files (an OPML list): share method "opml"
    DBusAdaptor {
        service: appWindow.dbusName
        path: "/share/opml"
        iface: "org.sailfishos.share"
        function share(shareConfiguration) { appWindow.receiveShare(shareConfiguration) }
    }

    // Links like podcast://, pcast://, itpc:// (113): the .desktop file names
    // this method (X-Maemo-Service/-Object-Path/-Method), lipstick calls it
    // with the link when one is tapped - with ExecDBus also when the app is
    // closed. The interface name has no "-" (not allowed in D-Bus interface
    // names, unlike bus names).
    DBusAdaptor {
        service: appWindow.dbusName
        path: "/ui"
        iface: "harbour_sailcast.ui"
        function openUrl(urls) { appWindow.openPodcastLinks(urls) }
    }

    // Sailplay (car screen, see src/sailplaybridge.h): an episode chosen in
    // the car plays here; the car's player itself goes through MPRIS
    Connections {
        target: sailplay
        onPlayRequested: {
            // Choosing the episode that is playing does not pause it
            if (episodeId === playerController.episodeId && playerController.playing) {
                return
            }
            // (1.6.1) From the car nothing is asked on the phone: a question
            // (stream a card file over mobile data, play a video over mobile
            // data) becomes a refusal, and the car is told why (its status
            // line shows the text)
            appWindow._sailplayRefusal = ""
            playerController.remoteRequest = true
            var started = false
            try {
                started = playerController.playOrToggle(episodeId, fromPlaylist) === true
            } catch (e) {
                console.warn("Sailplay: play request failed: " + e)
                started = false
            } finally {
                playerController.remoteRequest = false
            }
            if (!started) {
                sailplay.refusePlay(appWindow._sailplayRefusal !== ""
                                    ? appWindow._sailplayRefusal
                                    : qsTr("This episode cannot be played right now"))
            }
        }
    }
    // The reason of a refusal while a car request is handled
    property string _sailplayRefusal: ""
    Connections {
        target: playerController
        onError: if (playerController.remoteRequest) appWindow._sailplayRefusal = message
        onCardUnavailable: if (playerController.remoteRequest)
            appWindow._sailplayRefusal = qsTr("The file is on the memory card, which is not available")
    }
    Connections {
        target: playerController
        onEpisodeIdChanged: appWindow._sailplayPlayback()
        onPlayingChanged: appWindow._sailplayPlayback()
    }
    function _sailplayPlayback() {
        sailplay.setPlayback(playerController.episodeId, playerController.playing)
    }

    // podcast://host/feed -> https://host/feed; pcast://https://host/feed
    // and podcast:https://host/feed -> https://host/feed
    function podcastLinkAddress(link) {
        var text = ("" + link).trim()
        var m = text.match(/^(podcast|pcast|itpc|feed):(\/\/)?(.*)$/i)
        if (!m) {
            return text
        }
        var rest = m[3]
        // An inner scheme, also as the system hands it over: the link
        // "pcast://https://host/feed" arrives as "pcast://https//host/feed"
        // (the inner "https:" read as host and an empty port, 114)
        var inner = rest.match(/^(https?)(:\/*|\/\/+)(.*)$/i)
        if (inner) {
            return inner[1].toLowerCase() + "://" + inner[3]
        }
        return "https://" + rest
    }

    function openPodcastLinks(urls) {
        appWindow.activate()
        var list = []
        if (typeof urls === "string") {
            list = [urls]
        } else if (urls && urls.length > 0) {
            list = urls
        }
        // No link: a plain start (from the icon, should lipstick use this
        // method for it) - nothing to open
        if (list.length === 0 || ("" + list[0]).length === 0) {
            return
        }
        // (440) A file (the file manager: "open with Sailcast" for an OPML list)
        if (localFileOf(list[0]).length > 0) {
            _openFile = localFileOf(list[0])
            shareTimer.restart()
            return
        }
        _sharedText = podcastLinkAddress(list[0])
        // Same path as a shared link: "Search / add podcast" checks it
        shareTimer.restart()
    }

    // (440) The local path of file:///… or /… (empty for a web address or text)
    property string _openFile: ""
    function localFileOf(text) {
        var t = ("" + text).trim()
        if (t.indexOf("file://") === 0) {
            try {
                return decodeURIComponent(t.substring(7))
            } catch (e) {
                return t.substring(7)
            }
        }
        // (444, review 1.7.3) A plain path only when the last part looks like a file name
        // ("/r/podcasts" shared as text is text, not a file)
        return (t.indexOf("/") === 0 && t.indexOf("://") < 0 && t.indexOf("\n") < 0
                && /\/[^\/]+\.[A-Za-z0-9]{1,6}$/.test(t)) ? t : ""
    }

    // Only used to read a share configuration
    ShareAction {
        id: shareReader
    }

    property string _sharedText: ""

    // The text of the first resource: a link ({status}), raw data ({data})
    // or plain text; from longer text the first web address
    function sharedTextOf(configuration) {
        var resources = []
        try {
            shareReader.loadConfiguration(configuration)
            resources = shareReader.resources
        } catch (e) {
            console.warn("Share: " + e)
        }
        if ((!resources || resources.length === 0) && configuration && configuration.resources) {
            resources = configuration.resources
        }
        if (!resources || resources.length === 0) {
            return ""
        }
        var r = resources[0]
        var text = typeof r === "string" ? r : (r.status || r.data || r.linkTitle || "")
        text = ("" + text).trim()
        var url = text.match(/(https?|feed|podcast|pcast|itpc):\/\/[^\s"'<>]+/i)
        if (url) {
            // Podcast app schemes are web addresses: podcast://x -> https://x
            // (without punctuation that ends the sentence around it)
            return podcastLinkAddress(url[0].replace(/[.,;:!?)\]]+$/, ""))
        }
        return text.length > 200 ? text.substring(0, 200) : text
    }

    function receiveShare(configuration) {
        var text = sharedTextOf(configuration)
        // Without this the sharing menu keeps waiting and the app stays
        // in the background
        appWindow.activate()
        if (text.length === 0) {
            showMessage(qsTr("The shared content has nothing to add"))
            return
        }
        // (440) A file in the sharing menu (an OPML list from a mail or chat)
        if (localFileOf(text).length > 0) {
            _openFile = localFileOf(text)
            shareTimer.restart()
            return
        }
        _sharedText = text
        // The page stack may still be starting (app started by the share)
        shareTimer.restart()
    }

    Timer {
        id: shareTimer
        interval: 600
        onTriggered: {
            if (pageStack.depth === 0 || pageStack.busy) {
                restart()
                return
            }
            if (appWindow._openFile.length > 0) {
                var file = appWindow._openFile
                appWindow._openFile = ""
                var dialog = pageStack.push(Qt.resolvedUrl("pages/OpmlOpenDialog.qml"),
                                            { path: file, info: core.opmlInfo(file) })
                dialog.accepted.connect(function() { core.importOpml(file, 0, dialog.markOlder) })
                return
            }
            var text = appWindow._sharedText
            appWindow._sharedText = ""
            pageStack.push(Qt.resolvedUrl("pages/SearchPage.qml"), { initialText: text })
        }
    }

    function remorseUnsubscribe(podcastId, title) {
        askUnsubscribe(podcastId, title)
    }

    // (366, forum 19 Nov) Every single unsubscribe (podcast menu, podcast
    // settings): with downloads that would be deleted a page says so and
    // offers to move them to the archive first; without, the countdown as
    // before. Afterwards the podcast's own pages (podcast page, its
    // settings) are popped, then it is unsubscribed.
    function askUnsubscribe(podcastId, title) {
        // (390, PLAYER-CLOSE-DESIGN §8) Instead of the refusal: the question
        // to close the episode first; the unsubscribe goes on once the
        // question has gone (plain values in properties, see below)
        if (core.podcastInPlayer(podcastId)) {
            // (480, review) The page offers to keep the podcast, too: it comes first and its
            // button asks to close the episode, so playing does not end for nothing
            if (!core.isLocalPodcast(podcastId)
                    && ((core.deletableDownloads(podcastId, true).count || 0) > 0
                        || core.favoriteCountOf(podcastId) > 0 || core.bookmarkCountOf(podcastId) > 0)) {
                pageStack.push(Qt.resolvedUrl("pages/UnsubscribeDialog.qml"),
                               { podcastId: podcastId, podcastTitle: title, way: "unsubscribe" })
                return
            }
            var question = askClosePlayer()
            if (!question) {
                return
            }
            question.accepted.connect(function() {
                // (391) Closing frees the heard episode for "delete right after
                // listening": held until the unsubscribe is done (or 10 minutes)
                core.holdCleanup(true)
                // (390, review) Still an episode of this podcast (the playlist may have moved on)
                if (core.podcastInPlayer(podcastId)) {
                    playerController.closeEpisode(true)
                }
                appWindow._afterCloseId = podcastId
                appWindow._afterCloseTitle = title
                afterCloseTimer.restart()
            })
            return
        }
        var d = core.deletableDownloads(podcastId)
        // (445) Its favorites go with it, (466) its bookmarks, too: the page says so, also
        // without downloads; the plain countdown only when nothing of that is lost
        var hearts = core.favoriteCountOf(podcastId)
        var marks = core.bookmarkCountOf(podcastId)
        if ((d.count || 0) === 0 && hearts === 0 && marks === 0) {
            windowRemorse.run((core.isLocalPodcast(podcastId) ? qsTr("Removing %1 from Sailcast")      // (478)
                                                                 : qsTr("Unsubscribing %1")).arg(title), function() {
                appWindow._countdownId = 0
                appWindow._startUnsubscribe(podcastId, false)
            }, undefined, "unsubscribe " + podcastId)
            _countdownId = podcastId
            _countdownText = windowRemorse.text
            return
        }
        pageStack.push(Qt.resolvedUrl("pages/UnsubscribeDialog.qml"),
                       { podcastId: podcastId, podcastTitle: title, way: "unsubscribe" })
    }

    // (480) The button on the page "Unsubscribe?": no second question, except that an episode of
    // the podcast in the player has to be closed first
    function unsubscribeChosen(podcastId, keep) {
        cancelUnsubscribeCountdown(podcastId)
        if (!core.podcastInPlayer(podcastId)) {
            _startUnsubscribe(podcastId, keep)
            return
        }
        var question = askClosePlayer()
        if (!question) {
            return
        }
        question.accepted.connect(function() {
            core.holdCleanup(true)      // as in askUnsubscribe
            if (core.podcastInPlayer(podcastId)) {
                playerController.closeEpisode(true)
            }
            appWindow._startUnsubscribe(podcastId, keep)
        })
    }

    // (390) The question "close the episode in the player?" before an action
    // the episode in the player would block (unsubscribe, delete download,
    // save in Music). Returns the dialog; the caller connects accepted.
    function askClosePlayer() {
        return pageStack.push(Qt.resolvedUrl("pages/MobileDataDialog.qml"), {
            aboutMobileData: false,
            heading: qsTr("Episode in the player"),
            acceptLabel: qsTr("Close"),
            message: qsTr("The episode in the player will be closed (position saved; the playlist is not changed). Continue?")
        })
    }
    // An action on the episode in the player: asked first, closed, then done
    function withPlayerClosed(episodeId, action) {
        if (!(playerController.hasEpisode && playerController.episodeId === episodeId)) {
            action()
            return
        }
        // (390, review) Kept, or on a missing card: the core refuses anyway
        // (with its message) - no question, nothing closed for nothing
        var e = core.episode(episodeId)
        if (e.kept === true || e.cardMissing === true) {
            action()
            return
        }
        var question = askClosePlayer()
        if (!question) {
            return
        }
        question.accepted.connect(function() {
            // (390, review) Closing frees the episode for "delete right after
            // listening": held until the action ran (Save in Music must not
            // find its file deleted)
            core.holdCleanup(true)
            if (playerController.episodeId === episodeId) {
                playerController.closeEpisode(true)
            }
            action()
            core.holdCleanup(false)
        })
    }
    property int _afterCloseId: 0
    property string _afterCloseTitle: ""
    Timer {
        id: afterCloseTimer
        interval: 100
        repeat: true
        onTriggered: {
            if (pageStack.busy) {
                return      // the question is still going away
            }
            stop()
            var id = appWindow._afterCloseId
            appWindow._afterCloseId = 0
            if (id > 0 && !core.podcastInPlayer(id)) {
                appWindow.askUnsubscribe(id, appWindow._afterCloseTitle)
            }
        }
    }

    // Plain values, no function in a property (Qt 5.6, see unsubscribe())
    property int _unsubscribeId: 0
    property bool _unsubscribeKeep: false
    function _startUnsubscribe(podcastId, keep) {
        _unsubscribeId = podcastId
        _unsubscribeKeep = keep
        unsubscribeTimer.restart()
    }
    Timer {
        id: unsubscribeTimer
        interval: 100
        repeat: true
        onTriggered: {
            if (pageStack.busy) {
                return      // the dialog is still going away
            }
            stop()
            var id = appWindow._unsubscribeId
            appWindow._unsubscribeId = 0
            if (id <= 0) {
                return
            }
            // (366, review) An episode of it started during the countdown:
            // the core would refuse - leave the pages where they are
            if (core.podcastInPlayer(id)) {
                showMessage(qsTr("Cannot unsubscribe while an episode of this podcast is loaded in the player"))
                return
            }
            if (appWindow._unsubscribeKeep) {
                core.keepPodcastDownloads(id)
                // Not all could be moved (message from the core): nothing is deleted
                if ((core.deletableDownloads(id).count || 0) > 0) {
                    return
                }
            }
            // The podcast's pages go first (lowest of them and above)
            var lowest = null
            var p = pageStack.find(function(pg) {
                return (pg.objectName === "episodesPage" || pg.objectName === "bookPage" || pg.objectName === "settingsBookPage" || pg.objectName === "podcastSettingsPage"
                        || pg.objectName === "podcastFilesPage" || pg.objectName === "unsubscribeDialog")
                       && pg.podcastId === id
            })
            while (p) {
                lowest = p
                var below = pageStack.previousPage(p)
                p = below && (below.objectName === "episodesPage" || below.objectName === "bookPage" || below.objectName === "settingsBookPage" || below.objectName === "podcastSettingsPage"
                              || below.objectName === "podcastFilesPage" || below.objectName === "unsubscribeDialog")
                    && below.podcastId === id ? below : null
            }
            if (lowest) {
                var target = pageStack.previousPage(lowest)
                if (target) {
                    pageStack.pop(target, PageStackAction.Immediate)
                }
            }
            appWindow.unsubscribe(id)
        }
    }

    // Covers of all podcasts into the image cache once the start-up update
    // is done (51): the podcast grid then shows them at once instead of
    // one after the other the first time
    property bool _coversPrefetched: false
    Connections {
        target: core
        onUpdatingChanged: {
            if (!core.updating && !appWindow._coversPrefetched) {
                appWindow._coversPrefetched = true
                var urls = core.coverUrls()
                for (var i = 0; i < urls.length; i++) {
                    covers.url(urls[i])
                }
            }
        }
    }

    // --- Mass "played" actions with a countdown (53) ---
    // (482) The countdowns name the number; nothing to mark: the action says so at once
    function remorseMarking(n, text, action, key) {
        if (n > 0) {
            windowRemorse.run(text, action, undefined, key)
        } else {
            action()
        }
    }

    function remorseMarkAllPlayed(podcastId, title) {
        var n = core.unplayedCount(podcastId)
        remorseMarking(n, (core.isLocalBook(podcastId) ? qsTr("Marking %n files of %1 as played", "", n)     // (484)
                                                       : qsTr("Marking %n episodes of %1 as played", "", n)).arg(title),
                       function() { core.markAllPlayed(podcastId) }, "played " + podcastId)
    }

    // (485) Here and not in the menu: it is gone before the countdown ends
    function remorseStopFilling(listId, name) {
        windowRemorse.run(qsTr("Deleting the rule of \"%1\"").arg(name),
                              function() { core.removeListRules(listId) },
                              undefined, "rule " + listId)
    }

    function remorseMarkFolderPlayed(folderId, name) {
        var n = core.folderUnplayedCount(folderId)
        remorseMarking(n, qsTr("Marking %n episodes in %1 as played", "", n).arg(name),
                       function() { core.markFolderPlayed(folderId) }, "folder played " + folderId)
    }

    function remorseMarkEverythingPlayed(keepNewest, ids, n) {
        remorseMarking(n, qsTr("Marking %n episodes as played", "", n),
                       function() { core.markEverythingPlayed(keepNewest, ids) })
    }

    // (159) A group of a long podcast list
    function remorseMarkSectionPlayed(podcastId, section) {
        windowRemorse.run(qsTr("Marking %1 as played").arg(section),
                              function() { core.markSectionPlayed(podcastId, section) },
                              undefined, "section " + podcastId + " " + section)
    }

    // (159) Without Wi-Fi (setting "only on Wi-Fi") asked first, as single
    // downloads
    function requestSectionDownload(podcastId, section) {
        if (core.downloadAllowed()) {
            core.downloadSection(podcastId, section)
            return
        }
        var dialog = pageStack.push(Qt.resolvedUrl("pages/MobileDataDialog.qml"))
        dialog.accepted.connect(function() { core.downloadSection(podcastId, section) })
    }

    // (274) Several episodes at once ("Download unplayed" on the Downloads
    // page): without Wi-Fi (setting "only on Wi-Fi") asked first, with the size
    function requestEpisodesDownload(ids, bytes) {
        if (core.downloadAllowed()) {
            core.downloadEpisodes(ids)
            return
        }
        var dialog = pageStack.push(Qt.resolvedUrl("pages/MobileDataDialog.qml"))
        var megabytes = Math.round(bytes / 1048576)
        dialog.message = megabytes > 0
                ? qsTr("Download %n episodes over mobile data? (about %1 MB)", "", ids.length).arg(megabytes)
                : qsTr("Download %n episodes over mobile data?", "", ids.length)
        dialog.accepted.connect(function() { core.downloadEpisodes(ids) })
    }

    // (477) "Downloading · 3 of 7" of the playlist or an own list
    function askCancelListDownloads(listId, count) {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/MobileDataDialog.qml"), {
            acceptLabel: qsTr("Stop"),
            heading: qsTr("Stop downloading?"),
            message: qsTr("%n episodes are still loading or waiting.", "", count) + " "
                     + qsTr("All episodes stay in the list, and those already loaded stay on the phone.")
        })
        dialog.accepted.connect(function() { core.cancelListDownloads(listId) })
    }

    // (431, code review 412) "Only the newest" (the offer of a new podcast): all
    // but the newest as played - with a countdown, 400 episodes at one tap
    // (433, review) The answer of the offer is stored only when the countdown
    // runs out: after "Cancel" the offer stays on the podcast page
    function remorseKeepOnlyNewest(podcastId) {
        var n = core.unplayedCount(podcastId, true)
        remorseMarking(n, qsTr("Marking %n older episodes as played", "", n), function() {
            core.setSetting("podcast." + podcastId + ".newestOffer", "1")
            core.markEverythingPlayed(true, [podcastId])
        }, "newest " + podcastId)
    }

    // (431, code review 412) "Keep a log" off deletes the log: a countdown first
    function remorseLogOff() {
        windowRemorse.run(qsTr("Deleting the log"), function() {
            core.logEnabled = false
            appWindow.showMessage(qsTr("Log deleted"))
        })
    }

    // (431, code review 412) "Remove old card from Sailcast": its download entries go
    function remorseRemoveOldCard(entries) {
        windowRemorse.run(qsTr("Removing %n entries", "", entries), function() { core.decideNewCard(true) })
    }

    function remorseMarkOlderPlayed(episodeId) {
        var n = core.olderUnplayedCount(episodeId)
        remorseMarking(n, qsTr("Marking %n older episodes of %1 as played", "", n).arg(core.podcastTitleOfEpisode(episodeId)),
                       function() { core.markOlderPlayed(episodeId) }, "older " + episodeId)
    }

    // --- Bookmarks (47) - called from context menus, so the dialog and the
    // countdown live here ---
    // Name (50) and note of a bookmark
    function editBookmark(bookmark) {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/BookmarkNoteDialog.qml"),
                                    { bookmarkTitle: bookmark.title || "", note: core.bookmarkNote(bookmark.bookmarkId),    // (412) the whole note, the lists have 300 characters
                                      timeText: TimeFormat.clock(bookmark.position || 0) })
        var id = bookmark.bookmarkId
        dialog.accepted.connect(function() { core.editBookmark(id, dialog.bookmarkTitle, dialog.note) })
    }

    // (171) A bookmark at the current position, then its name and note in
    // the docked panel (player bar, landscape player column)
    function addBookmarkNow() {
        if (!player.hasEpisode) {
            return
        }
        var seconds = player.position
        var id = core.addBookmark(player.episodeId, seconds)
        if (id > 0) {
            windowBookmarkPanel.show(id, seconds)
        }
    }

    // (348) "Bookmark chapter": a bookmark at the chapter's start, named
    // after the chapter (stored right away), then the panel for a note
    function addChapterBookmark(episodeId, seconds, title) {
        var id = core.addBookmark(episodeId, Math.round(seconds))
        if (id > 0) {
            if ((title || "").length > 0) {
                core.editBookmark(id, title, "")
            }
            windowBookmarkPanel.show(id, Math.round(seconds), title || "")
        }
    }

    // (469) A bookmark at a paragraph of the transcript, the paragraph as its note (stored right
    // away; it can be changed in the panel)
    function addTranscriptBookmark(episodeId, seconds, text) {
        var note = text.substring(0, 10000)
        var id = core.addBookmark(episodeId, seconds)
        if (id > 0) {
            core.editBookmark(id, "", note)
            windowBookmarkPanel.show(id, seconds, "", note)
        }
    }

    // (470) What was selected in a transcript
    function shareTranscript(episodeId, seconds, text) {
        // More goes through no sharing menu
        if (text.length > 20000) {
            showMessage(qsTr("Too long to share. Copy it or save the transcript as a file."))
            return
        }
        shareText(core.transcriptShareText(episodeId, seconds, "", text), qsTr("Share paragraphs"))
    }

    // (469) From the player (bar and landscape panel). On that page already: to what is spoken
    function openPlayingTranscript() {
        if (!player.hasEpisode || Qt.application.state !== Qt.ApplicationActive) {
            return
        }
        var top = pageStack.currentPage
        if (top && top.objectName === "transcriptPage" && top.episodeId === player.episodeId) {
            top.followAgain()
            return
        }
        pageStack.push(Qt.resolvedUrl("pages/TranscriptPage.qml"), { episodeId: player.episodeId })
    }

    // (297) Statistics page: countdowns here, as the page itself may be left
    function remorseResetStatistics() {
        windowRemorse.run(qsTr("Resetting statistics"), function() { core.resetListeningStatistics() })
    }
    function remorseResetListeningOf(podcastId) {
        windowRemorse.run(qsTr("Deleting listening history"), function() { core.resetListeningOf(podcastId) },
                          undefined, "listening " + podcastId)
    }

    // (458) "Add all to playlist" of a folder on the Saved page (context menu of its header: the
    // countdown lives here); from 10 episodes on with a countdown, so a slip does not flood the playlist
    function addFolderToPlaylist(key, scope, count) {
        if (count >= 10) {
            windowRemorse.run(qsTr("Adding %n episodes to the playlist", "", count),
                                  function() { core.queueAddFolder(key, scope) },
                                  undefined, "add folder " + key + " " + scope)
        } else {
            core.queueAddFolder(key, scope)
        }
    }

    // (475) Own lists: the name dialogs live here (context menus and pulleys close)
    // (477) "Fill automatically": the dialog replaces itself with the page for that; canceled there,
    // the list stays, filled by hand
    function newList(done) {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/ListNameDialog.qml"),
                                    { offerRules: true, acceptDestinationAction: PageStackAction.Replace })
        dialog.fillsItselfChanged.connect(function() {
            dialog.acceptDestination = dialog.fillsItself ? Qt.resolvedUrl("pages/ListRulesDialog.qml") : null
        })
        dialog.accepted.connect(function() {
            var target = dialog.fillsItself ? dialog.acceptDestinationInstance : null
            var id = core.createList(dialog.listName)
            if (id > 0 && target) {
                target.listName = dialog.listName.trim()
                target.listId = id
            }
            if (id > 0 && done) {
                done(id)
            }
        })
    }
    function renameList(id, name) {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/ListNameDialog.qml"),
                                    { title: qsTr("Rename list"), initialName: name, exceptId: id })
        dialog.accepted.connect(function() { core.renameList(id, dialog.listName) })
    }
    // (475) What the playlist page shows: 0 the playlist, else an own list
    property int shownList: parseInt(core.setting("ui.playlistList", "0")) || 0
    function showList(listId) {
        if (listId !== shownList) {
            shownList = listId
            core.setSetting("ui.playlistList", "" + listId)
        }
    }
    Connections {
        target: core
        onListsChanged: if (appWindow.shownList > 0 && core.listName(appWindow.shownList) === "") appWindow.showList(0)
    }
    // (475) The episode whose row offers "Other list …" for a few seconds after ＋
    property int addedHintEpisode: 0
    function showAddedBanner(episodeId, title) {      // where there is no row (episode page)
        if (core.listCount > 0) {
            showActionMessage(qsTr("In playlist"), qsTr("Other list …"), function() { chooseList(episodeId, title) })
        }
    }
    function showAddedHint(episodeId) {
        if (core.listCount > 0) {
            addedHintEpisode = episodeId
            addedHintTimer.restart()
        }
    }
    function chooseList(episodeId, title) {
        addedHintEpisode = 0
        pageStack.push(Qt.resolvedUrl("pages/ListChoicePage.qml"), { episodeId: episodeId, episodeTitle: title || "" })
    }
    Timer {
        id: addedHintTimer
        interval: 6000
        onTriggered: appWindow.addedHintEpisode = 0
    }

    // (458, review) Rename a folder for saved items: called from context menus, so the dialog and
    // its callback live here (the menu is destroyed when it closes)
    function renameSavedFolder(id, name) {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/FolderNameDialog.qml"), {
            favoriteScope: true,
            exceptId: id,
            title: qsTr("Rename folder"),
            initialName: name,
            info: qsTr("This folder is for saved items (favorites and bookmarks) alone; the Podcasts page does not show it. It stays on this phone and is part of the database backup.")
        })
        dialog.accepted.connect(function() { core.renameFavoriteFolder(id, dialog.folderName) })
    }

    // (458) A new folder for saved items (pulley of the page Saved)
    function newSavedFolder() {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/FolderNameDialog.qml"), {
            favoriteScope: true,
            title: qsTr("New folder for saved items"),
            info: qsTr("This folder is for saved items (favorites and bookmarks) alone; the Podcasts page does not show it. It stays on this phone and is part of the database backup.")
        })
        dialog.accepted.connect(function() { core.createFavoriteFolder(dialog.folderName) })
    }

    // (490) All bookmarks of an episode or a podcast (from a menu of the page Saved)
    function remorseDeleteBookmarks(bookmarkIds, name) {
        if (bookmarkIds.length === 0) {
            return
        }
        windowRemorse.run(qsTr("Deleting %n bookmarks", "", bookmarkIds.length) + " · " + name,
                          function() { core.removeBookmarks(bookmarkIds) },
                          undefined, "bookmarks " + bookmarkIds.join(","))
    }

    function remorseDeleteBookmark(bookmarkId) {
        windowRemorse.run(qsTr("Deleting bookmark"), function() { core.removeBookmark(bookmarkId) },
                          undefined, "bookmark " + bookmarkId)
    }

    // (478) The page of a podcast: a folder of the user (audiobook) has its own
    function podcastPage(podcastId) {
        return core.isLocalBook(podcastId) ? Qt.resolvedUrl("pages/BookPage.qml")
                                           : Qt.resolvedUrl("pages/EpisodesPage.qml")
    }
    function podcastSettingsPage(podcastId) {
        return core.isLocalPodcast(podcastId) ? Qt.resolvedUrl("pages/BookSettingsPage.qml")
                                              : Qt.resolvedUrl("pages/PodcastSettingsPage.qml")
    }
    // The line under the title of a local folder
    function localFolderText(podcast) {
        if (podcast.away === true) {
            return qsTr("Folder not reachable")
        }
        return qsTr("Local folder") + ((podcast.readAt || 0) > 0
               ? " \u00b7 " + qsTr("read %1").arg(Qt.formatDateTime(new Date(podcast.readAt), Qt.locale().dateTimeFormat(Locale.ShortFormat))) : "")
    }

    // (478) "Add local folder": the picker of the system, then the dialog with what is in the folder
    property string _localFolder: ""
    function addLocalFolder() {
        var component = Qt.createComponent(Qt.resolvedUrl("pages/LocalFolderPicker.qml"))
        if (component.status !== Component.Ready) {
            console.warn("Folder picker not available: " + component.errorString())
            showMessage(qsTr("The folder picker is not available on this phone"))
            return
        }
        cardPickerOpen = true
        var picker = pageStack.push(component)
        picker.picked.connect(function(folder) {
            var path = String(folder)
            if (path.indexOf("file://") === 0) {
                path = decodeURIComponent(path.substring(7))
            }
            appWindow._localFolder = path
            localFolderTimer.restart()
        })
    }
    Timer {
        // The picker leaves the page stack first
        id: localFolderTimer
        interval: 100
        repeat: true
        onTriggered: {
            if (pageStack.busy || (pageStack.currentPage && pageStack.currentPage.ringMember !== true)) {
                return
            }
            stop()
            appWindow.cardPickerOpen = false
            pageStack.push(Qt.resolvedUrl("pages/AddLocalFolderDialog.qml"), { path: appWindow._localFolder })
        }
    }

    // --- Folders (45) - called from context menus, so dialogs, callbacks
    // and countdowns live here (see remorseUnsubscribe) ---
    function newFolder() {
        // After the name: straight on to choosing its podcasts (46) - the
        // dialog replaces itself with that page, which gets the new id
        var dialog = pageStack.push(Qt.resolvedUrl("pages/FolderNameDialog.qml"),
                                    { acceptDestination: Qt.resolvedUrl("pages/FolderPodcastsPage.qml"),
                                      acceptDestinationAction: PageStackAction.Replace })
        dialog.accepted.connect(function() {
            var id = core.createFolder(dialog.folderName)
            var target = dialog.acceptDestinationInstance
            if (target) {
                target.folderId = id
                target.folderName = dialog.folderName.trim()
            }
        })
    }

    function renameFolder(folderId, name) {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/FolderNameDialog.qml"),
                                    { title: qsTr("Rename folder"), initialName: name })
        dialog.accepted.connect(function() { core.renameFolder(folderId, dialog.folderName) })
    }

    function movePodcastToFolder(podcastId) {
        var podcast = core.podcast(podcastId)
        var dialog = pageStack.push(Qt.resolvedUrl("pages/FolderPickerDialog.qml"),
                                    { folderId: podcast.folderId || 0, podcastTitle: podcast.title || "" })
        dialog.accepted.connect(function() { core.setPodcastFolder(podcastId, dialog.folderId) })
    }

    // (170) Subscribing a podcast listened to without a subscription: with
    // folders, choose one first (as in "Add podcast")
    function subscribeWithFolder(url, title) {
        if (core.folders().length === 0) {
            core.subscribe(url, 0)
            return
        }
        var dialog = pageStack.push(Qt.resolvedUrl("pages/FolderPickerDialog.qml"),
                                    { folderId: 0, podcastTitle: title || "",
                                      headerTitle: qsTr("Subscribe"), acceptLabel: qsTr("Subscribe") })
        dialog.accepted.connect(function() { core.subscribe(url, dialog.folderId) })
    }

    function askDeleteFolder(folderId, name, podcastCount) {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/FolderDeleteDialog.qml"),
                                    { folderName: name, podcastCount: podcastCount, folderId: folderId })
        dialog.accepted.connect(function() { appWindow.remorseDeleteFolder(folderId, name, dialog.withPodcasts) })
    }

    // withPodcasts: unsubscribe its podcasts too (also their feed secrets)
    function remorseDeleteFolder(folderId, name, withPodcasts) {
        windowRemorse.run(withPodcasts ? qsTr("Removing %1 and its contents from Sailcast").arg(name)
                                           : qsTr("Deleting folder %1").arg(name), function() {
            if (withPodcasts) {
                core.unsubscribeMany(core.podcastIdsInFolder(folderId))     // (482)
            }
            core.deleteFolder(folderId)
        }, undefined, "folder " + folderId + " " + withPodcasts)
    }

    // Unsubscribing also forgets the password of a feed with login.
    // Called directly from the page-level countdowns (19/21). Until 20 a
    // Timer with interval 0 and an array in a "property var" deferred the
    // call - on Qt 5.6 the unsubscribe never arrived.
    function unsubscribe(podcastId) {
        core.unsubscribe(podcastId)
    }
    // (391) The removal runs in slices (and may be finished at the next start):
    // the feed password goes when the podcast is really gone
    Connections {
        target: core
        onPodcastRemoved: secretStore.remove("feed-" + podcastId)
    }
    Connections {
        target: core
        onPodcastForgotten: secretStore.remove("feed-" + podcastId)
    }

    // Downloads started by the user: without Wi-Fi (setting "only on
    // Wi-Fi") the user is asked first
    function requestDownload(episodeId) {
        // (245) A video file without Wi-Fi: always asked, with its size
        var e = core.episode(episodeId)
        var video = ("" + (e.mimeType || "")).indexOf("video/") === 0
        // (246) A video version in the feed: the download is the audio
        if (e.hasVideoAlternate === true && !video) {
            showMessage(qsTr("Downloads the audio version – the video is only streamed"))
        }
        if (core.downloadAllowed() && !(video && !core.onWifi())) {
            core.downloadByUser(episodeId)
            return
        }
        var dialog = pageStack.push(Qt.resolvedUrl("pages/MobileDataDialog.qml"))
        if (video && !core.onWifi()) {
            dialog.message = e.fileSize > 0
                    ? qsTr("Download this video over mobile data? (about %1 MB)").arg(Math.round(e.fileSize / 1048576))
                    : qsTr("Download this video over mobile data?")
        }
        dialog.accepted.connect(function() { core.downloadByUser(episodeId) })
    }

    // (245) Before streaming a video without Wi-Fi ("video.mobile" = ask)
    // (274) audioMegabytes >= 0: the feed has an audio version, the dialog
    // offers "Sound only" (about N MB, 0 = size unknown) - onAudio plays it
    // (390, SD step 5, rule 2) The file is on a memory card that is not
    // there, no Wi-Fi: stream it over mobile data? (asked once per episode)
    // (390b, Thomas 23 Nov: the dialog was too heavy) A message with a
    // "Stream" action instead: no tap, nothing happens
    function askCardStream(episodeId, title, megabytes, onAccept) {
        console.warn("Player: episode " + episodeId + " is on the missing memory card - asked to stream over mobile data")
        messageBanner.show(title !== "" ? qsTr("\"%1\" is on the memory card, which is not available").arg(title)
                                        : qsTr("The file is on the memory card, which is not available"),
                           megabytes > 0 ? qsTr("Stream (%1 MB)").arg(megabytes) : qsTr("Stream"),
                           function() {
                               console.warn("Player: streaming episode " + episodeId + " over mobile data accepted")
                               onAccept()
                           })
    }

    function askMobileVideo(megabytes, onAccept, audioMegabytes, onAudio) {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/MobileDataDialog.qml"))
        dialog.acceptLabel = qsTr("Play")
        dialog.message = megabytes > 0
                ? qsTr("Play the video over mobile data? (about %1 MB)").arg(megabytes)
                : qsTr("Play the video over mobile data?")
        if (audioMegabytes !== undefined && audioMegabytes >= 0 && onAudio) {
            dialog.alternateLabel = audioMegabytes > 0
                    ? qsTr("Sound only (about %1 MB)").arg(audioMegabytes)
                    : qsTr("Sound only")
            dialog.alternateChosen.connect(onAudio)
        }
        dialog.accepted.connect(onAccept)
    }

    // --- Feeds with login: passwords in Sailfish Secrets ("feed-<id>"),
    // handed to the core before the first update ---
    property int _feedSecretsPending: 0
    property bool _startUpdatePending: false

    function loadFeedPasswords() {
        var ids = core.feedsWithLogin()
        _feedSecretsPending = ids.length
        for (var i = 0; i < ids.length; i++) {
            secretStore.load("feed-" + ids[i])
        }
        return ids.length
    }

    function _startUpdate() {
        if (_startUpdatePending) {
            _startUpdatePending = false
            feedSecretsTimer.stop()
            core.updateAll()
        }
    }

    // If Secrets does not answer, the update starts anyway
    Timer {
        id: feedSecretsTimer
        interval: 5000
        onTriggered: appWindow._startUpdate()
    }

    // Login of a podcast set or removed on its page
    function setFeedLogin(podcastId, user, password) {
        core.setFeedLogin(podcastId, user, password)
        if (user.length > 0) {
            secretStore.store("feed-" + podcastId, password)
        } else {
            secretStore.remove("feed-" + podcastId)
        }
    }

    // --- Sync: the password lives in Sailfish Secrets ---
    property bool _syncInteractive: false
    property bool _syncWanted: false

    // interactive: ask for the password if none is stored (not on start-up)
    function startSync(interactive) {
        if (!core.syncConfigured || core.syncing) {
            return
        }
        // (464) After a restore: the saved password is the one of another account
        if (core.syncPasswordStale()) {
            if (interactive) {
                askSyncPassword()
            } else {
                _updateAfterSyncNow()
            }
            return
        }
        _syncInteractive = interactive
        _syncWanted = true
        secretStore.load("sync-password")
    }

    function askSyncPassword() {
        var dialog = pageStack.push(Qt.resolvedUrl("pages/PasswordDialog.qml"), { account: core.syncAccount })
        dialog.accepted.connect(function() {
            var password = dialog.password
            secretStore.store("sync-password", password)
            core.syncPasswordEntered()
            core.sync(password)
        })
        // No password, no sync - the feeds are still updated
        dialog.rejected.connect(function() { appWindow._updateAfterSyncNow() })
    }

    // --- "Update" in the pull-down menus (24): one entry for both - first
    // the sync (subscriptions and listening state from the server, new
    // podcasts loaded), then all feeds, as at app start. Without a sync
    // account only the feeds.
    property bool _updateAfterSync: false

    function updateEverything() {
        if (core.updating) {
            return
        }
        if (!core.syncConfigured) {
            core.updateAll()
            return
        }
        _updateAfterSync = true
        if (!core.syncing) {
            startSync(true)
        }
    }

    // "Sync und Update" (86, setting "sync.withUpdate", default on): one
    // pulley entry "Aktualisieren" for both; off: "Synchronisieren" and
    // "Aktualisieren" (feeds only) as two entries
    property bool syncWithUpdate: core.setting("sync.withUpdate", "1") === "1"
    readonly property bool separateSync: core.syncConfigured && !syncWithUpdate

    // Pulley "Synchronisieren" (86): only the sync, no feed update after it
    function syncOnly() {
        _updateAfterSync = false
        startSync(true)
    }

    // Pulley "Aktualisieren" as set: sync + feeds, or the feeds alone
    function updateFromPulley() {
        if (separateSync) {
            if (!core.updating) {
                core.updateAll()
            }
        } else {
            updateEverything()
        }
    }

    function _updateAfterSyncNow() {
        if (_updateAfterSync) {
            _updateAfterSync = false
            core.updateAll()
        }
    }

    // The sync is done (or failed): now the feeds
    Connections {
        target: core
        onSyncingChanged: {
            if (!core.syncing) {
                appWindow._updateAfterSyncNow()
            }
        }
    }

    Connections {
        target: secretStore
        onLoaded: {
            if (name.indexOf("feed-") === 0) {
                if (ok && value.length > 0) {
                    core.setFeedPassword(parseInt(name.substring(5)), value)
                }
                appWindow._feedSecretsPending -= 1
                if (appWindow._feedSecretsPending <= 0) {
                    appWindow._startUpdate()
                }
                return
            }
            if (name !== "sync-password" || !appWindow._syncWanted) {
                return
            }
            appWindow._syncWanted = false
            if (ok && value.length > 0) {
                core.sync(value)
            } else if (appWindow._syncInteractive) {
                appWindow.askSyncPassword()
            } else {
                appWindow._updateAfterSyncNow()
            }
        }
        onStored: {
            if ((name === "sync-password" || name.indexOf("feed-") === 0) && !ok) {
                appWindow.showMessage(qsTr("Could not store the password: %1").arg(error))
            }
        }
    }

    // (475) Once after the packing: the password for a look into the Nextcloud
    property bool _cloudLookWanted: false
    Connections {
        target: core
        onNextcloudLookWanted: {
            appWindow._cloudLookWanted = true
            secretStore.load("sync-password")
        }
    }
    Connections {
        target: secretStore
        onLoaded: {
            if (name === "sync-password" && appWindow._cloudLookWanted) {
                appWindow._cloudLookWanted = false
                if (ok && value.length > 0) {
                    core.lookForNextcloudOldOnce(value)
                }
            }
        }
    }

    // --- Ring navigation (as in Sailwave): new episodes -> podcasts ->
    // playlist -> new episodes. The pages exist once for the whole session.
    property Page ringHomePage: HomePage { ringMember: true }
    property Page ringPodcastsPage: PodcastsPage { ringMember: true }
    property Page ringPlaylistPage: PlaylistPage { ringMember: true }
    // Discover as a 4th ring page (setting "ui.discoverRing", default off,
    // since 229 on;
    // 139 between Playlist and New episodes, since 140 between New episodes
    // and Podcasts - next to the subscriptions): built when first needed; it
    // loads its lists when first shown
    property Page ringDiscoverPage: null
    // (301) Downloads as the last ring page (setting "ui.downloadsRing",
    // default off): between Playlist and New episodes; built when first needed
    property Page ringDownloadsPage: null

    Component {
        id: discoverRingComponent
        SearchPage { ringMember: true }
    }

    Component {
        id: downloadsRingComponent
        DownloadsPage { ringMember: true }
    }

    // (237) The same as a binding (pulley entries follow the setting at once)
    property int _settingsRevision: 0
    // (301) The ring pages the pages around were built for: when a setting
    // changes them, the stack is rebuilt the next time a ring page is shown
    // (the attached right neighbour is only set once)
    property string _ringSignature: core.setting("ui.discoverRing", "1") + core.setting("ui.downloadsRing", "0")
    property bool _ringStale: false
    Connections {
        target: core
        onSettingsChanged: {
            appWindow._settingsRevision++
            var sig = core.setting("ui.discoverRing", "1") + core.setting("ui.downloadsRing", "0")
            if (sig !== appWindow._ringSignature) {
                appWindow._ringSignature = sig
                appWindow._ringStale = true
            }
        }
    }
    readonly property bool discoverRingOn: _settingsRevision >= 0 && core.setting("ui.discoverRing", "1") === "1"
    readonly property bool downloadsRingOn: _settingsRevision >= 0 && core.setting("ui.downloadsRing", "0") === "1"
    // (329) Line "7 days: … listened ›" on the Podcasts page; on: no
    // "Listening statistics" in its pulley
    readonly property bool statsLineOn: _settingsRevision >= 0 && core.setting("ui.statsLine", "1") === "1"

    function downloadsInRing() {
        return core.setting("ui.downloadsRing", "0") === "1"
    }

    function downloadsRingPage() {
        if (!ringDownloadsPage) {
            ringDownloadsPage = downloadsRingComponent.createObject(appWindow)
        }
        return ringDownloadsPage
    }

    // (301) Opens the Downloads page: as the ring page after the playlist
    // (when set), else on top of the current page as before
    // (392) The dialog about a different memory card (once on the stack)
    // (465) A move asked for in a dialog starts once the dialog is gone: planning it takes a
    // moment and froze the page change half way. "moveStarting": the page says so meanwhile
    property bool moveStarting: false
    property var _moveJob: null
    function startMoveJob(kind, a, b) {
        if (_moveJob !== null) {
            return
        }
        _moveJob = { "kind": kind, "a": a, "b": b }
        moveStarting = true
        moveJobTimer.start()
    }
    Timer {
        id: moveJobTimer
        interval: 120
        repeat: true
        onTriggered: {
            if (pageStack.busy) {
                return
            }
            stop()
            var job = appWindow._moveJob
            appWindow._moveJob = null
            if (job !== null) {
                if (job.kind === "clear") {
                    core.startCardClear(job.a, job.b)
                } else if (job.kind === "back") {
                    core.startCardBack()
                } else if (job.kind === "take") {
                    core.startCardTake()
                } else if (job.kind === "gather") {
                    core.startGather()
                } else if (!core.startMove(job.a) && core.moveStatus.running !== true) {
                    // (465, review) e.g. a podcast started to download while the dialog was open
                    showMessage(qsTr("Nothing can be moved right now – open the move again to see why"))
                }
            }
            appWindow.moveStarting = false
        }
    }

    function openNewCardDialog() {
        if (pageStack.currentPage && pageStack.currentPage.objectName === "newCardDialog") {
            return
        }
        pageStack.push(Qt.resolvedUrl("pages/NewCardDialog.qml"))
    }

    // (398i, Thomas 26 Nov) A link from a sub page (Automatic clean-up): Downloads
    // opens on top, "back" returns to that page. openDownloads() rebuilds the
    // ring stack (the pages below are gone), which is right for the pulley
    // and the banners but not here. Downloads already below: back to it.
    function openDownloadsOnTop() {
        if (pageStack.busy) {
            return
        }
        var below = pageStack.find(function(pg) { return pg.objectName === "downloadsPage" })
        if (below) {
            pageStack.pop(below)
            return
        }
        pageStack.push(Qt.resolvedUrl("pages/DownloadsPage.qml"))
    }

    function openDownloads() {
        if (!downloadsInRing()) {
            pageStack.push(Qt.resolvedUrl("pages/DownloadsPage.qml"))
            return
        }
        var dp = downloadsRingPage()
        if (pageStack.currentPage === dp || pageStack.busy) {
            return
        }
        // (326, Thomas: the "downloaded" tile of the playlist opened New
        // episodes) Since 309 Downloads follows New episodes, not the
        // playlist - the left neighbour comes from the ring order itself
        var before = prevRingPage(dp)
        if (pageStack.currentPage === before && before.canNavigateForward
                && pageStack.nextPage(before) === dp && !_ringStale) {
            pageStack.navigateForward()
            return
        }
        pageStack.clear()
        pageStack.push(before, {}, PageStackAction.Immediate)
        pageStack.push(dp, {}, PageStackAction.Immediate)
        ringPageActivated(dp)
    }

    function discoverInRing() {
        return core.setting("ui.discoverRing", "1") === "1"
    }

    function discoverRingPage() {
        if (!ringDiscoverPage) {
            ringDiscoverPage = discoverRingComponent.createObject(appWindow)
        }
        return ringDiscoverPage
    }

    // (309, Thomas 13 Nov) Downloads as a ring page comes right after New
    // episodes (it was between the playlist and New episodes):
    // New episodes → Downloads → (Discover) → Podcasts → Playlist → New episodes
    function afterHomeOrDownloads() {
        return discoverInRing() ? discoverRingPage() : ringPodcastsPage
    }

    function nextRingPage(page) {
        if (page === ringHomePage) return downloadsInRing() ? downloadsRingPage() : afterHomeOrDownloads()
        if (ringDownloadsPage && page === ringDownloadsPage) return afterHomeOrDownloads()
        if (page === ringPodcastsPage) return ringPlaylistPage
        if (page === ringPlaylistPage) return ringHomePage
        if (ringDiscoverPage && page === ringDiscoverPage) return ringPodcastsPage
        return null
    }

    function prevRingPage(page) {
        if (page === ringHomePage) return ringPlaylistPage
        if (ringDownloadsPage && page === ringDownloadsPage) return ringHomePage
        if (page === ringPodcastsPage) return discoverInRing() ? discoverRingPage()
                                                           : (downloadsInRing() ? downloadsRingPage() : ringHomePage)
        if (page === ringPlaylistPage) return ringPodcastsPage
        if (ringDiscoverPage && page === ringDiscoverPage) return downloadsInRing() ? downloadsRingPage() : ringHomePage
        return null
    }

    function ringPageActivated(page) {
        _ringRetries = 0
        ringTimer.restart()
    }

    Connections {
        target: pageStack
        onCurrentPageChanged: {
            appWindow.ringPageActivated(pageStack.currentPage)
            // (391) For the "ui blocked" line (only with debug.timing)
            var cp = pageStack.currentPage
            core.noteUi("page " + (cp ? (cp.objectName !== "" ? cp.objectName : ("" + cp).split("_")[0]) : "none"))
        }
        onBusyChanged: {
            if (!pageStack.busy) {
                appWindow.ringPageActivated(pageStack.currentPage)
            }
        }
    }

    property int _ringRetries: 0

    Timer {
        id: ringTimer
        interval: 50
        onTriggered: appWindow._applyRingNavigation()
    }

    // Keeps the ring's left neighbour below the current ring page and its
    // right neighbour attached, so swiping works in both directions forever
    function _applyRingNavigation() {
        var page = pageStack.currentPage
        if (!page || !page.ringMember) {
            return
        }
        if (pageStack.busy || page.status !== PageStatus.Active) {
            if (_ringRetries < 40) {
                _ringRetries += 1
                ringTimer.restart()
            }
            return
        }
        var wantedPrev = prevRingPage(page)
        var prev = pageStack.previousPage(page)
        var prevIsBase = prev && !pageStack.previousPage(prev)
        // (301) The set of ring pages changed: build the stack again, the
        // right neighbour is attached anew afterwards
        var stale = _ringStale
        _ringStale = false
        if (stale || prev !== wantedPrev || !prevIsBase) {
            pageStack.clear()
            pageStack.push(wantedPrev, {}, PageStackAction.Immediate)
            pageStack.push(page, {}, PageStackAction.Immediate)
            return
        }
        if (!page.canNavigateForward) {
            pageStack.pushAttached(nextRingPage(page))
        }
    }

    // (183) Straight to the playlist page (player bar "Edit playlist"):
    // the ring rebuilt below it as _applyRingNavigation does
    // (475) "Full list" under "Up next": the playlist page with the list that runs
    // (479) "Show book" in the opened player
    function openPlayingBook() {
        if (pageStack.busy || !player.hasEpisode) {
            return
        }
        // (480) Already its page: the player closes, nothing more
        var here = pageStack.currentPage
        if (here && here.objectName === "bookPage" && here.podcastId === player.podcastId) {
            return
        }
        pageStack.push(podcastPage(player.podcastId), { podcastId: player.podcastId })
    }

    function showRunningList() {
        showList(core.contextList(player.episodeId))
        showPlaylist()
    }

    function showPlaylist() {
        if (pageStack.currentPage === ringPlaylistPage || pageStack.busy) {
            return
        }
        pageStack.clear()
        pageStack.push(prevRingPage(ringPlaylistPage), {}, PageStackAction.Immediate)
        pageStack.push(ringPlaylistPage, {}, PageStackAction.Immediate)
        ringPageActivated(ringPlaylistPage)
    }

    // Start page (setting "ui.startPage", 43): home, podcasts or playlist
    function _startPage() {
        var name = core.setting("ui.startPage", "home")
        if (name === "podcasts") return ringPodcastsPage
        if (name === "playlist") return ringPlaylistPage
        return ringHomePage
    }

    Component.onCompleted: {
        // (426) One short date format for all lists
        TimeFormat.setDatePatterns(qsTr("d MMM"), qsTr("d MMM yyyy"))
        pageStack.push(_startPage(), {}, PageStackAction.Immediate)
        ringPageActivated(pageStack.currentPage)
        playerController.restore()
        // Fresh data on start (setting "start.update", default on, 43):
        // feeds (after the passwords of feeds with login are loaded), then
        // (if a password is stored) the sync. The feed passwords are loaded
        // in any case - a later "Update" needs them too.
        var updateOnStart = core.setting("start.update", "1") === "1"
        if (core.podcastCount > 0) {
            _startUpdatePending = updateOnStart
            if (loadFeedPasswords() === 0) {
                _startUpdate()
            } else if (updateOnStart) {
                feedSecretsTimer.start()
            }
        }
        if (updateOnStart) {
            startSync(false)
        }
        ringHintTimer.start()
    }

    // The core outlives the QML engine (see main), so the position can
    // still be saved here
    // (290) The system may end an app in the background without a word:
    // save the position when the app leaves the foreground
    Connections {
        target: Qt.application
        onStateChanged: {
            core.noteUi("app state " + Qt.application.state)    // (391) for the "ui blocked" line
            if (Qt.application.state !== Qt.ApplicationActive) {
                playerController.save("app in the background")
            } else {
                // (377) A card inserted or taken out while the app was away:
                // scan again (background), entries are looked at after it
                core.checkRemovableCards()
            }
        }
    }

    Component.onDestruction: {
        playerController.save("app closed")
        playerController.countAsPlayedIfNearEnd()
    }

    // --- First-use hints (52) ---
    // Set once the swipe hint was started or found unnecessary (56)
    property bool _ringHintChecked: false

    // source: the item asking (66) - the hint waits until its page is the
    // current one (the three ring pages are all built at the start, so the
    // folder hint appeared on the start page and the playlist one never)
    // atTop (220): at the top of the screen instead of above the player bar
    function showHint(key, text, source, atTop) {
        onceHint.show(key, text, pageOf(source), atTop)
    }

    function pageOf(item) {
        while (item) {
            if (item.hasOwnProperty("status") && item.hasOwnProperty("allowedOrientations")) {
                return item
            }
            item = item.parent
        }
        return null
    }

    // All hints again (double tap on the icon of the About page)
    function resetHints() {
        core.resetHints()
        onceHint.reset()
        appWindow.showMessage(qsTr("The hints will be shown again"))
    }


    // Swipe hint on the first start, on the first ring page; ends after its
    // runs or on any page change - and never comes back

    // (233) 4 s after the start (1 s until 231 - the first swipe took the
    // user to Discover while still reading; 232 waited for podcasts, then
    // nobody learnt about the ring). The other hints wait until it ran -
    // "Discover is one of the swipe pages" needs it first.
    Timer {
        id: ringHintTimer
        // (234) 3 s
        interval: 3000
        onTriggered: {
            appWindow._ringHintWanted = core.setting("hint.ring", "0") !== "1"
            if (!appWindow._ringHintWanted) {
                appWindow._ringHintChecked = true
            }
        }
    }

    // Starts it on a ring page when no message or other hint is on screen
    // (it lay over "1032 new episodes"); checked again every second
    property bool _ringHintWanted: false
    Timer {
        id: ringHintCheck
        interval: 1000
        repeat: true
        triggeredOnStart: true
        running: appWindow._ringHintWanted
        onTriggered: {
            if (!ringHint.active && onceHint._key.length === 0 && !messageBanner.visible
                    && pageStack.currentPage && pageStack.currentPage.ringMember && !pageStack.busy) {
                appWindow._ringHintWanted = false
                appWindow._ringHintChecked = true
                ringHint.start()
            }
        }
    }

    Connections {
        target: pageStack
        onCurrentPageChanged: {
            if (ringHint.active) {
                ringHint.stop()
            }
        }
    }

    // The player bar the first time it appears - (231) when it is really
    // on screen ("shown": portrait, not on an episode page), not when
    // playback starts on the episode page where the bar is hidden
    Connections {
        target: playerBar
        onShownChanged: {
            if (playerBar.shown) {
                // (232) Back above the bar where it comes in (220-231 at the
                // top, overlooked while the bar moved in); the backing of
                // 230/231 keeps it readable over the list
                // (237) New key: users of 1.1 saw the old text - the
                // expandable bar is new in 1.2
                appWindow.showHint("playerBar12", qsTr("Player bar: tap for the episode page, ⏭ for the next episode, ˄ expands it: seeking, sleep timer, chapters, up next"))
            }
        }
    }

    // Overlay layer (54): same size and rotation as the current page, so
    // the player bar, panel, hints and messages turn with the page
    Item {
        id: uiLayer
        readonly property Item page: pageStack.currentPage
        anchors.centerIn: parent
        width: page ? page.width : parent.width
        height: page ? page.height : parent.height
        rotation: page ? page.rotation : 0
        z: 100

        // (391) Unsubscribing runs in slices: the app stays alive, but nothing
        // else may start while the episodes go (a second or two for big podcasts)
        Rectangle {
            id: removingOverlay
            anchors.fill: parent
            z: 90
            visible: core.removing
            color: Theme.rgba(Theme.overlayBackgroundColor, 0.85)
            MouseArea {
                anchors.fill: parent    // swallows every touch
            }
            Column {
                anchors.centerIn: parent
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingLarge
                BusyIndicator {
                    anchors.horizontalCenter: parent.horizontalCenter
                    size: BusyIndicatorSize.Large
                    running: removingOverlay.visible
                }
                Label {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.highlightColor
                    text: qsTr("Removing %1 …").arg(core.removingTitle)
                          + (core.removingCount > 1 ? "\n" + qsTr("%1 of %2").arg(Math.max(1, core.removingNumber)).arg(core.removingCount) : "")
                }
            }
        }

        // (488) Deleting many downloads goes on in portions: said once it takes a moment
        Rectangle {
            id: bulkOverlay
            anchors.fill: parent
            z: 90
            visible: core.bulkShown
            color: Theme.rgba(Theme.overlayBackgroundColor, 0.85)
            MouseArea {
                anchors.fill: parent    // swallows every touch
            }
            Column {
                anchors.centerIn: parent
                width: parent.width - 2 * Theme.horizontalPageMargin
                spacing: Theme.paddingLarge
                BusyIndicator {
                    anchors.horizontalCenter: parent.horizontalCenter
                    size: BusyIndicatorSize.Large
                    running: bulkOverlay.visible
                }
                Label {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.highlightColor
                    text: core.bulkText + "\n" + qsTr("%1 of %2").arg(core.bulkDone).arg(core.bulkTotal)
                }
            }
        }

        // (381) Where the app's video output waits while no page shows it:
        // 1x1 pixel in the corner under the PlayerBar, clipped (measured in
        // 379, VIDEO-PLAN section 7; the other variants went in 399)
        Item {
            id: videoParkingItem
            z: 50
            clip: true
            width: 1
            height: 1
            x: 0
            y: uiLayer.height - height
            onChildrenChanged: appWindow.vt("park children " + children.length)

            // (381) The app's one video output; starts here, moves to the
            // hosts of the pages (moveVideoTo)
            MovingVideo {
                id: appVideo
                anchors.fill: parent
            }
        }

        PlayerBar {
            id: playerBar
            anchors.bottom: parent.bottom
            width: parent.width
            z: 100
            // Not in landscape: shown is false there, the panel takes over
        }

        PlayerPanel {
            id: playerPanel
            anchors {
                top: parent.top
                bottom: parent.bottom
                right: parent.right
            }
            width: appWindow.playerPanelFullWidth
            shown: appWindow.playerPanelWidth > 0
            barColor: playerBar.color
            previousEpisode: playerBar.previousEpisode
            bookmarkList: playerBar.bookmarkList
            upNextList: playerBar.upNextList
            inBook: playerBar.inBook
            z: 100
        }

        OnceHint {
            id: onceHint
            // Above the player bar, or (220) at the top of the screen - then
            // also above the bookmark panel's shade (z 200)
            y: showTop ? 0 : parent.height - appWindow.playerBarHeight - height
            width: parent.width - appWindow.playerPanelWidth
            z: showTop ? 201 : 101
            barExpanded: playerBar.expanded && playerBar.shown
            // Not together with the swipe hint (55)
            // Not before the swipe hint was checked at the start, not with
            // the swipe hint, not under a message (55, 56)
            currentPage: pageStack.currentPage
            paused: !appWindow._ringHintChecked || ringHint.active || messageBanner.visible
        }

        RingHint {
            id: ringHint
            anchors.fill: parent
            anchors.rightMargin: appWindow.playerPanelWidth
            bottomMargin: appWindow.playerBarHeight
            z: 101
            onFinished: core.setSetting("hint.ring", "1")
        }

        // (171) Name and note of a bookmark set from the player bar or the
        // landscape player column - the same panel as on the episode page
        BookmarkPanel {
            id: windowBookmarkPanel
            width: parent.width
            z: 200
        }
        Connections {
            target: pageStack
            onCurrentPageChanged: if (windowBookmarkPanel.open) windowBookmarkPanel.open = false
        }

        MessageBanner {
            id: messageBanner
            anchors.bottom: parent.bottom
            // (305, Gemini 13 Nov: merged with the player bar) More room
            // above the bar, rounder
            anchors.bottomMargin: appWindow.playerBarHeight + 2 * Theme.paddingLarge
            width: parent.width - appWindow.playerPanelWidth - 2 * Theme.horizontalPageMargin
            z: 101
        }
    }
}
