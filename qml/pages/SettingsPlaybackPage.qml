// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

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

    function indexOf(list, value, fallback) {
        var i = list.indexOf(value)
        return i >= 0 ? i : fallback
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Playback and playlist")
            }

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
                description: qsTr("After the last episode the player bar goes away; starting any episode brings it back. Also at \"End of episode\" of the sleep timer.")
                checked: core.setting("player.autoClose", "1") === "1"
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setSetting("player.autoClose", checked ? "1" : "0")
                }
            }

            SectionHeader { text: qsTr("Finer points") }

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
