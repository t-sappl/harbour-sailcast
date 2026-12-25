// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// Settings (88, as in Sailfeed): a short main page with one entry per
// subject and a summary of its current values; the settings themselves are
// on sub-pages. Before 88 one long page (8 sections, about 30 controls).
// "Import and export" is an entry here since 88 (before in the Podcasts
// pulley) - not needed every day; while there are no podcasts the New
// episodes pulley still offers it (first steps).
Page {
    id: page
    objectName: "settingsPage"

    // Summaries are re-read when a setting changes or the page is shown again
    property int settingsVersion: 0
    onStatusChanged: if (status === PageStatus.Activating) settingsVersion++

    Connections {
        target: core
        onSettingsChanged: page.settingsVersion++
        onSyncingChanged: page.settingsVersion++
    }

    // (346) Icons of the entries - one place to change a name. (350, Thomas
    // 17 Nov: decided on the device - the icons stay; test switch removed)
    readonly property var icons: ({
        "general": "icon-m-home",
        "sync": "icon-m-sync",
        "playback": "icon-m-media-playlists",
        "downloads": "icon-m-cloud-download",
        "importExport": "icon-m-transfer",
        "backup": "icon-m-history",
        "about": "icon-m-about"
    })
    readonly property bool iconsOn: true

    // (350) "Sailcast 1.6 available" under About while there is a new version
    readonly property bool updateFound: core.appUpdateEnabled
                                        && (core.appUpdateState === "available" || core.appUpdateState === "ready"
                                            || core.appUpdateState === "downloading")

    function join(parts) {
        return parts.filter(function(p) { return p !== "" }).join(" · ")
    }

    // (350) Short, so the line fits next to the icon: "today 19:19",
    // "yesterday 08:12", "Monday 21:05", older ones only the date
    function dateText(ms) {
        return TimeFormat.dateTime(ms, qsTr("today"), qsTr("yesterday"), qsTr("never"))
    }

    function clockText(minutes) {
        return TimeFormat.clockOfDay(minutes)
    }

    // (412) "Sleep 22:00–06:00" while the sleep timer starts by itself (a part of the
    // summary of "Playback and playlist"; (448) no row of its own: Thomas 19 Dec)
    function sleepWindowText() {
        if (core.setting("sleep.auto", "0") !== "1"
                || appWindow.sleepTimer._windowFrom() === appWindow.sleepTimer._windowTo()) {
            return ""
        }
        return qsTr("Sleep %1–%2").arg(clockText(appWindow.sleepTimer._windowFrom()))
                                  .arg(clockText(appWindow.sleepTimer._windowTo()))
    }

    function startPageName(name) {
        return name === "podcasts" ? qsTr("Podcasts") : (name === "playlist" ? qsTr("Playlist") : qsTr("New episodes"))
    }

    function speedText(value) {
        var decimals = Math.round(value * 100) % 10 === 0 ? 1 : 2
        return Number(value).toLocaleString(Qt.locale(), "f", decimals) + "×"
    }

    function lockScreenName(prev, next) {
        return (next === "forward" ? qsTr("Lock screen: skip")
                : (next === "episodes" ? qsTr("Lock screen: episodes") : qsTr("Lock screen: chapters")))
    }

    function coverButtonName(name) {
        return name === "back" ? qsTr("Skip back") : name === "forward" ? qsTr("Skip forward")
             : name === "sleep" ? qsTr("Sleep timer") : name === "bookmark" ? qsTr("Bookmark") : qsTr("Next")
    }

    function cleanupName(days) {
        return days < 0 ? qsTr("Never delete") : (days === 0 ? qsTr("Delete right after listening")
                                                             : qsTr("Delete after %n days", "", days))
    }

    // (412) Where new downloads go
    function locationName(value) {
        return value === "music" ? qsTr("Music folder") : (value === "card" ? qsTr("Memory card") : qsTr("Phone"))
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        PullDownMenu {
            MenuItem {
                text: qsTr("About Sailcast")
                onClicked: pageStack.push(Qt.resolvedUrl("AboutPage.qml"))
            }
        }

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Settings")
            }

            // (326, settings restructured, SETTINGS-PLAN.md) Entries by purpose;
            // every setting in one place only.
            // (449) Seven entries without group heads (Gemini review, Thomas 19 Dec),
            // in the order of use; a one-line summary per entry: its parts in the
            // order of importance, the last ones are left out when the line does not
            // fit (any text size, any language)

            SettingsEntry {
                icon: page.icons.general
                showIcon: page.iconsOn
                title: qsTr("Pages and navigation")
                summaryParts: page.settingsVersion >= 0
                              ? [qsTr("Start: %1").arg(page.startPageName(core.setting("ui.startPage", "home"))),
                                 core.setting("ui.downloadsRing", "0") === "1" ? qsTr("Downloads as a swipe page") : ""]
                              : []
                target: Qt.resolvedUrl("SettingsGeneralPage.qml")
            }

            SettingsEntry {
                icon: page.icons.sync
                showIcon: page.iconsOn
                title: qsTr("Synchronization")
                // (254, usability audit #4) Before an account is set up,
                // "no account" alone didn't say what this is for
                summary: page.settingsVersion >= 0 && !core.syncConfigured
                         ? qsTr("Keeps subscriptions and listening state the same on all your devices") : ""
                summaryParts: page.settingsVersion >= 0 && core.syncConfigured
                              ? [core.setting("sync.backend", "nextcloud") === "nextcloud" ? "Nextcloud" : "gpodder.net",
                                 core.syncing ? qsTr("synchronizing …")
                                              : qsTr("Last sync %1").arg(page.dateText(parseInt(core.setting("sync.last_sync", "0")) * 1000))]
                              : []
                target: Qt.resolvedUrl("SettingsSyncPage.qml")
            }

            SettingsEntry {
                icon: page.icons.playback
                showIcon: page.iconsOn
                title: qsTr("Playback and playlist")
                summaryParts: page.settingsVersion >= 0
                              ? [page.speedText(appWindow.player.globalRate),
                                 qsTr("Skip %1/%2 s").arg(appWindow.player.skipBackSeconds).arg(appWindow.player.skipForwardSeconds),
                                 page.sleepWindowText(),
                                 core.setting("playlist.addTo", "end") === "next" ? qsTr("Add as next") : qsTr("Add to the end")]
                              : []
                target: Qt.resolvedUrl("SettingsPlaybackPage.qml")
            }

            SettingsEntry {
                icon: page.icons.downloads
                showIcon: page.iconsOn
                title: qsTr("Downloads and storage")
                summaryParts: page.settingsVersion >= 0
                              ? [core.setting("downloads.wifiOnly", "0") === "1" ? qsTr("Wi-Fi only") : "",
                                 page.locationName(core.locationOf(0)),
                                 page.cleanupName(parseInt(core.setting("cleanup.days", "7"))),
                                 core.setting("downloads.auto", "0") === "1" ? qsTr("New episodes automatically") : ""]
                              : []
                target: Qt.resolvedUrl("SettingsDownloadsPage.qml")
            }

            SettingsEntry {
                icon: page.icons.importExport
                showIcon: page.iconsOn
                title: qsTr("Import, export and sharing")
                // (437, Thomas 16 Dec: sharing belongs in the name); (448) short
                summaryParts: [qsTr("OPML"), qsTr("other apps"), qsTr("share")]
                target: Qt.resolvedUrl("ImportExportPage.qml")
            }

            SettingsEntry {
                icon: page.icons.backup
                showIcon: page.iconsOn
                title: qsTr("Backup and restore")
                summaryParts: {
                    var dummy = page.settingsVersion
                    var days = parseInt(core.setting("backup.days", "7"))
                    var onNextcloud = core.syncConfigured && core.setting("sync.backend", "nextcloud") === "nextcloud"
                                      && core.setting("backup.nextcloud", "1") === "1"
                    return [days === 0 ? qsTr("Off") : (days === 1 ? qsTr("Daily") : qsTr("Weekly")),
                            qsTr("Last %1").arg(page.dateText(core.lastBackup())),
                            onNextcloud ? qsTr("Phone and Nextcloud") : qsTr("Phone")]
                }
                target: Qt.resolvedUrl("SettingsBackupPage.qml")
            }

            SettingsEntry {
                icon: page.icons.about
                showIcon: page.iconsOn
                title: qsTr("About Sailcast")
                summary: page.updateFound ? qsTr("Sailcast %1 available").arg(core.appUpdateVersion)
                                          : qsTr("Version %1").arg(core.version)
                summaryHighlighted: page.updateFound
                target: Qt.resolvedUrl("AboutPage.qml")
            }
        }

        VerticalScrollDecorator {}
    }
}
