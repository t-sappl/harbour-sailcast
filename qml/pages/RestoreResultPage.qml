// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"

// (464) After a backup was restored: how many of its downloads are on this phone, the missing
// ones with "Download again" and "Look again" (files copied afterwards), and the passwords
// that are not part of a backup.
Page {
    id: page
    objectName: "restoreResultPage"
    // No player bar here (settings-like page, PlayerBar.isHiddenPage)
    readonly property bool hidesPlayerBar: true

    property var result: core.restoreResult()
    readonly property bool running: result.running === true
    readonly property int missing: result.missing || 0
    property bool showMissing: false

    // Passwords: asked from Sailfish Secrets once the search is done; a login is listed when the
    // answer was "none", or at once when a saved password would be the one of another podcast
    property var answers: ({})      // name -> true (saved) / false
    readonly property bool syncMissing: result.sync === true
                                        && (result.syncMayBeSaved === false || answers["sync-password"] === false)
    readonly property var missingLogins: {
        var list = []
        var all = page.result.logins ? page.result.logins : []
        for (var i = 0; i < all.length; i++) {
            if (!all[i].mayBeSaved || page.answers["feed-" + all[i].id] === false) {
                list.push(all[i])
            }
        }
        return list
    }

    // (467) For the row on "Backup and restore": known once all answers are there
    readonly property bool passwordsKnown: {
        if (page.running || (page.result.sync === true && page.result.syncMayBeSaved && page.answers["sync-password"] === undefined)) {
            return false
        }
        var all = page.result.logins ? page.result.logins : []
        for (var i = 0; i < all.length; i++) {
            if (all[i].mayBeSaved && page.answers["feed-" + all[i].id] === undefined) {
                return false
            }
        }
        return true
    }
    readonly property bool passwordsMissing: page.syncMissing || page.missingLogins.length > 0
    function notePasswords() {
        if (page.passwordsKnown) {
            core.setRestorePasswordsMissing(page.passwordsMissing)
        }
    }
    onPasswordsKnownChanged: notePasswords()
    onPasswordsMissingChanged: notePasswords()
    Component.onCompleted: {
        askPasswords()
        notePasswords()
    }

    function setAnswer(name, saved) {
        var list = {}
        for (var key in page.answers) {
            list[key] = page.answers[key]
        }
        list[name] = saved
        page.answers = list
    }

    // (467) The login of the podcast at once, not its settings page. Here and not in the row: the
    // row goes when the list is read again
    function enterLogin(id, title, user) {
        var dialog = pageStack.push(Qt.resolvedUrl("FeedLoginDialog.qml"),
                                    { podcastId: id, podcastTitle: title, user: user })
        dialog.accepted.connect(function() {
            appWindow.setFeedLogin(id, dialog.user.trim(), dialog.password)
            core.updatePodcast(id)
        })
    }

    function askPasswords() {
        if (page.running) {
            return
        }
        if (page.result.sync === true && page.result.syncMayBeSaved) {
            secretStore.load("sync-password")
        }
        var all = page.result.logins || []
        for (var i = 0; i < all.length; i++) {
            if (all[i].mayBeSaved) {
                secretStore.load("feed-" + all[i].id)
            }
        }
    }

    Timer {
        id: refreshTimer
        interval: 300
        onTriggered: page.result = core.restoreResult()
    }

    onRunningChanged: askPasswords()
    onStatusChanged: {
        // Back from a page where a password was entered
        if (status === PageStatus.Active) {
            page.result = core.restoreResult()
            askPasswords()
        }
    }

    Connections {
        target: core
        onRestoreResultChanged: page.result = core.restoreResult()
        // Many come in a row (downloads): one look after them
        onDataChanged: {
            if (!page.running) {
                refreshTimer.restart()
            }
        }
    }

    Connections {
        target: secretStore
        onLoaded: {
            if (name === "sync-password" || name.indexOf("feed-") === 0) {
                page.setAnswer(name, ok && value.length > 0)
            }
        }
        onStored: {
            if (ok && (name === "sync-password" || name.indexOf("feed-") === 0)) {
                page.setAnswer(name, true)
                page.result = core.restoreResult()
            }
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            PageHeader {
                title: qsTr("Backup restored")
            }

            Label {
                visible: page.result.foreign === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("The backup is from another phone. Its folders were adapted to this one.")
            }

            ProgressBar {
                visible: page.running
                width: parent.width
                indeterminate: !(page.result.total > 0) || page.result.step >= page.result.total
                minimumValue: 0
                maximumValue: Math.max(1, page.result.total || 1)
                value: page.result.step || 0
                label: qsTr("Looking for the downloaded files")
            }

            Label {
                visible: !page.running
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("%n podcasts", "", page.result.podcasts || 0)
                      + ((page.result.wanted || 0) > 0
                         ? "\n" + qsTr("%1 of %2 downloads found").arg(page.result.found || 0).arg(page.result.wanted || 0)
                         : "")
            }

            Label {
                visible: !page.running && (page.result.absent || 0) > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: qsTr("%n downloads are on a memory card that is not inserted. They are back as soon as the card is.", "", page.result.absent || 0)
            }

            Label {
                visible: !page.running && page.result.archiveReset === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: qsTr("The archive folder of the backup cannot be used on this phone. The default folder is set.")
            }

            SectionHeader {
                visible: !page.running && page.missing > 0
                text: qsTr("Missing downloads")
            }

            Label {
                visible: !page.running && page.missing > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: qsTr("If you copy the files to this phone now, look again. Old episodes may no longer be available from the podcast.")
            }

            Row {
                visible: !page.running && page.missing > 0
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Theme.paddingMedium
                Button {
                    width: Math.min(Theme.buttonWidthMedium, (column.width - 2 * Theme.horizontalPageMargin - Theme.paddingMedium) / 2)
                    text: qsTr("Look again")
                    onClicked: core.relinkAgain()
                }
                Button {
                    width: Math.min(Theme.buttonWidthMedium, (column.width - 2 * Theme.horizontalPageMargin - Theme.paddingMedium) / 2)
                    enabled: (page.result.loadable || 0) > 0
                    text: qsTr("Download again")
                    onClicked: core.downloadRestoreMissing()
                }
            }

            BackgroundItem {
                id: missingToggle
                visible: !page.running && page.missing > 0
                width: parent.width
                onClicked: page.showMissing = !page.showMissing
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    truncationMode: TruncationMode.Fade
                    color: missingToggle.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: (page.showMissing ? "▾ " : "▸ ") + qsTr("%n episodes", "", page.missing)
                }
            }

            Repeater {
                model: !page.running && page.showMissing ? page.result.list : []
                Column {
                    x: Theme.horizontalPageMargin
                    width: column.width - 2 * Theme.horizontalPageMargin
                    Label {
                        width: parent.width
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeSmall
                        color: Theme.highlightColor
                        text: modelData.title
                    }
                    Label {
                        width: parent.width
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryHighlightColor
                        text: modelData.podcast + (modelData.kept ? " · " + qsTr("kept") : "")
                              + (modelData.loading ? " · " + qsTr("downloading") : "")
                    }
                }
            }

            Label {
                visible: !page.running && page.showMissing && page.missing > (page.result.list || []).length
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("and %n more", "", page.missing - (page.result.list || []).length)
            }

            SectionHeader {
                visible: !page.running && (page.syncMissing || page.missingLogins.length > 0)
                text: qsTr("Passwords")
            }

            Label {
                visible: !page.running && (page.syncMissing || page.missingLogins.length > 0)
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: qsTr("Passwords are not part of a backup. Enter these again:")
            }

            BackgroundItem {
                id: syncItem
                visible: !page.running && page.syncMissing
                width: parent.width
                onClicked: pageStack.push(Qt.resolvedUrl("SettingsSyncPage.qml"))
                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    truncationMode: TruncationMode.Fade
                    color: syncItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: qsTr("Synchronization")
                }
            }

            Repeater {
                model: page.running ? [] : page.missingLogins
                BackgroundItem {
                    id: loginItem
                    width: column.width
                    onClicked: page.enterLogin(modelData.id, modelData.title, modelData.user || "")
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        truncationMode: TruncationMode.Fade
                        color: loginItem.highlighted ? Theme.highlightColor : Theme.primaryColor
                        text: modelData.title
                    }
                }
            }

            // (467) Without it the row on "Backup and restore" would stay for ever when an old
            // episode cannot be loaded any more
            SectionHeader {
                visible: doneButton.visible
                text: qsTr("Finish")
            }

            Label {
                visible: doneButton.visible
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: qsTr("While something is missing, this page stays available under Settings → Backup and restore → Last restore.")
            }

            ActionPill {
                id: doneButton
                visible: !page.running && (page.missing > 0 || page.passwordsMissing)
                x: Theme.horizontalPageMargin
                text: qsTr("Do not show it there any more")
                onClicked: {
                    core.dismissRestore()
                    pageStack.pop()
                }
            }
        }

        VerticalScrollDecorator {}
    }
}
