// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (478) Settings of a local folder (audiobook or podcast): what of PodcastSettingsPage makes sense
// without a feed and without downloads. Stored under the same names.
Page {
    id: page
    // "settings…": no player bar over it (PlayerBar.isHiddenPage)
    objectName: "settingsBookPage"

    property int podcastId: 0
    property string podcastTitle: ""
    property var podcast: core.podcast(podcastId)
    readonly property bool book: podcast.book === true

    readonly property var speeds: [0, 0.8, 0.9, 1.0, 1.1, 1.2, 1.3, 1.5, 1.75, 2.0]
    readonly property var skipTimes: [0, 5, 10, 15, 20, 30, 45, 60, 90, 120]

    function number(name) {
        var value = parseFloat(core.setting("podcast." + podcastId + "." + name, "0"))
        return isNaN(value) ? 0 : value
    }
    function indexOf(list, value) {
        for (var i = 0; i < list.length; i++) {
            if (Math.abs(list[i] - value) < 0.01) {
                return i
            }
        }
        return 0
    }
    function speedText(value) {
        var decimals = Math.round(value * 100) % 10 === 0 ? 1 : 2
        return Number(value).toLocaleString(Qt.locale(), "f", decimals) + "\u00d7"
    }
    function store(name, value) {
        core.setSetting("podcast." + podcastId + "." + name, value > 0 ? "" + value : "0")
        if (appWindow.player.podcastId === podcastId) {
            appWindow.player.reloadPodcastSettings()
        }
    }
    function saveName() {
        Qt.inputMethod.commit()
        core.setPodcastTitle(podcastId, nameField.text)
    }
    onStatusChanged: if (status === PageStatus.Deactivating) saveName()
    Connections {
        target: core
        onDataSettled: page.podcast = core.podcast(page.podcastId)
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: page.book ? qsTr("Settings of this book") : qsTr("Podcast settings")
                description: page.podcast.title || page.podcastTitle
            }

            SectionHeader { text: qsTr("Name") }

            TextField {
                id: nameField
                width: parent.width
                label: qsTr("Name")
                placeholderText: page.podcast.feedTitle || page.podcastTitle
                // Set once, not bound: a list reload (dataChanged) while typing
                // would otherwise replace the typed text
                Component.onCompleted: text = page.podcast.customTitle || ""
                inputMethodHints: Qt.ImhNoAutoUppercase
                EnterKey.iconSource: "image://theme/icon-m-enter-close"
                EnterKey.onClicked: {
                    page.saveName()
                    focus = false
                }
                onActiveFocusChanged: {
                    if (!activeFocus) {
                        page.saveName()
                    }
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: (page.podcast.customTitle || "").length > 0
                      ? qsTr("Name of the folder: %1").arg(page.podcast.feedTitle || "")
                      : qsTr("Empty: the name of the folder. The folder itself is not renamed.")
            }

            LocalKindBox {
                book: page.book
                onChosen: {
                    if (asBook !== page.book) {
                        core.setLocalBook(page.podcastId, asBook)
                        page.podcast = core.podcast(page.podcastId)
                    }
                }
            }

            FolderComboBox {
                folderId: core.podcast(page.podcastId).folderId || 0
                onFolderIdChanged: {
                    if ((core.podcast(page.podcastId).folderId || 0) !== folderId) {
                        core.setPodcastFolder(page.podcastId, folderId)
                    }
                }
            }

            // (334) Positive ("Show in statistics"); what is stored is
            // "hidden" (stats.hiddenPodcasts)
            TextSwitch {
                text: qsTr("Show in statistics")
                description: qsTr("Off: listening time is kept but excluded from statistics, the listening line and the shared web page.")
                checked: !core.hiddenFromStats(page.podcastId)
                automaticCheck: false
                onClicked: {
                    checked = !checked
                    core.setHiddenFromStats(page.podcastId, !checked)
                }
            }

            SectionHeader { text: qsTr("Playback") }

            ComboBox {
                label: qsTr("Speed")
                currentIndex: page.indexOf(page.speeds, page.number("rate"))
                menu: ContextMenu {
                    Repeater {
                        model: page.speeds
                        MenuItem {
                            text: modelData > 0
                                  ? page.speedText(modelData)
                                  : qsTr("As set globally (%1)").arg(page.speedText(appWindow.player.globalRate))
                            onClicked: page.store("rate", modelData)
                        }
                    }
                }
            }

            ComboBox {
                label: qsTr("Skip the start (intro)")
                currentIndex: page.indexOf(page.skipTimes, page.number("skipIntro"))
                menu: ContextMenu {
                    Repeater {
                        model: page.skipTimes
                        MenuItem {
                            text: modelData > 0 ? qsTr("%1 s").arg(modelData) : qsTr("Off")
                            onClicked: page.store("skipIntro", modelData)
                        }
                    }
                }
            }

            ComboBox {
                // (253, usability audit #15) "Skip outro" read as "skip over
                // the outro while it still plays" - it actually ends the
                // episode early, the hint text below says so
                label: qsTr("Skip the end (outro)")
                currentIndex: page.indexOf(page.skipTimes, page.number("skipOutro"))
                menu: ContextMenu {
                    Repeater {
                        model: page.skipTimes
                        MenuItem {
                            text: modelData > 0 ? qsTr("%1 s").arg(modelData) : qsTr("Off")
                            onClicked: page.store("skipOutro", modelData)
                        }
                    }
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: page.book ? qsTr("The skipped parts apply to every file of the book.")
                                : qsTr("The skipped parts apply to every episode.")
            }

            SectionHeader { text: qsTr("Files") }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: page.podcast.localPath || ""
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Not updated from the internet. New files are found when the folder is read again.") + "\n"
                      + qsTr("Sailcast only reads this folder. Removing it from Sailcast leaves all files where they are.")
            }
            Item { width: 1; height: Theme.paddingMedium }
            ActionPill {
                kind: "secondary"
                x: Theme.horizontalPageMargin
                text: qsTr("Remove from Sailcast")
                onClicked: appWindow.remorseUnsubscribe(page.podcastId, page.podcast.title || "")
            }
        }
        VerticalScrollDecorator {}
    }
}
