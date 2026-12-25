// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (473) Settings → Backup → "Clean up …": the older copies in the Nextcloud that are not packed. Each is
// listed with what happens to it, and nothing is touched that is not chosen here. Where the backup is
// still on this phone its packed file is sent first; copies without a mark can be from another phone.
Page {
    id: page
    objectName: "nextcloudCleanPage"
    readonly property bool hidesPlayerBar: true      // (475) it covered "Clean up"

    property string password: ""
    property var copies: []
    property var chosen: ({})           // name -> true
    property bool loading: true
    property bool asked: false          // the password, once
    property string errorText: ""
    readonly property var job: core.cloudClean
    readonly property bool working: job.running === true

    readonly property var ownCopies: copies.filter(function(c) { return c.mine })
    readonly property var otherCopies: copies.filter(function(c) { return !c.mine })
    readonly property var picked: copies.filter(function(c) { return chosen[c.name] === true })
    readonly property int deletedCount: picked.filter(function(c) { return c.action === "delete" }).length
    readonly property real pickedBytes: picked.reduce(function(sum, c) { return sum + c.size }, 0)

    function look() {
        loading = true
        errorText = ""
        if (password.length === 0 && !asked && !core.syncPasswordStale()) {
            asked = true
            secretStore.load("sync-password")
            return
        }
        core.listNextcloudBackups(password)
    }
    function sizeText(bytes) {
        return TimeFormat.size(bytes, qsTr("%1 MB"), qsTr("%1 GB"))
    }
    function dateText(entry) {
        return entry.dayOnly ? TimeFormat.day(entry.modified, qsTr("today"), qsTr("yesterday"))
                             : TimeFormat.dateTime(entry.modified, qsTr("today"), qsTr("yesterday"), "")
    }
    function actionText(entry) {
        return entry.action === "replace" ? qsTr("Is also on this phone: a packed copy is sent first, then the old one is deleted")
             : entry.action === "packed" ? qsTr("A packed copy is there already, the old one is deleted")
             : qsTr("There is no copy of it on this phone: is deleted for good")
    }
    function toggle(name) {
        var next = {}
        for (var key in chosen) {
            next[key] = chosen[key]
        }
        next[name] = next[name] !== true
        chosen = next
    }
    function begin() {
        core.startCloudClean(picked, password)
    }

    Component.onCompleted: {
        if (!working) {
            look()
        } else {
            loading = false
        }
    }

    Connections {
        target: secretStore
        onLoaded: {
            if (name !== "sync-password" || !page.loading || page.password.length > 0) {
                return
            }
            if (ok) {
                page.password = value
            }
            core.listNextcloudBackups(page.password)
        }
    }
    Connections {
        target: core
        onNextcloudBackupsListed: {
            if (page.working) {
                return
            }
            page.loading = false
            page.errorText = ok ? "" : error
            page.copies = ok ? core.nextcloudOldCopies() : []
            // What is safe is chosen; the only copy of a backup, or one without a mark, never by itself
            var picks = {}
            for (var i = 0; i < page.copies.length; i++) {
                var entry = page.copies[i]
                picks[entry.name] = entry.mine && entry.action !== "delete"
            }
            page.chosen = picks
        }
        onCloudCleanEnded: page.look()
    }

    Component {
        id: copyRow
        TextSwitch {
            property var entry: ({})        // set by the loader
            width: parent ? parent.width : page.width
            automaticCheck: false
            checked: page.chosen[entry.name || ""] === true
            text: entry.name ? page.dateText(entry) + " · " + page.sizeText(entry.size) : ""
            description: entry.name ? page.actionText(entry) + "\n" + entry.name : ""
            onClicked: page.toggle(entry.name)
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader { title: qsTr("Older copies in the Nextcloud") }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: qsTr("Backups are packed now and need about a quarter of the space. These copies are from before. Only what you choose here is changed, and only over Wi-Fi.")
            }

            // --- At work ---
            Item { visible: page.working; width: 1; height: Theme.paddingLarge }
            Label {
                visible: page.working
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("Cleaning up: %1 of %2").arg(page.job.number || 0).arg(page.job.count || 0)
                      + "\n" + (page.job.step === "send" ? qsTr("The packed copy is being sent …") : qsTr("The large copy is being deleted …"))
            }
            ProgressBar {
                visible: page.working
                width: parent.width
                indeterminate: (page.job.total || 0) <= 0
                minimumValue: 0
                maximumValue: Math.max(1, page.job.total || 0)
                value: page.job.done || 0
                label: page.job.name || ""
            }
            ActionPill {
                visible: page.working
                x: Theme.horizontalPageMargin
                text: qsTr("Stop")
                onClicked: core.stopCloudClean()
            }

            BusyIndicator {
                visible: running
                running: page.loading && !page.working
                anchors.horizontalCenter: parent.horizontalCenter
                size: BusyIndicatorSize.Medium
            }
            Label {
                visible: !page.loading && !page.working && page.copies.length === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: page.errorText.length > 0 ? qsTr("Could not read the backups: %1").arg(page.errorText)
                                                : qsTr("There are no older copies any more.")
            }

            // --- The list ---
            Column {
                visible: !page.loading && !page.working
                width: parent.width

                SectionHeader {
                    visible: page.ownCopies.length > 0
                    text: qsTr("From this phone")
                }
                Repeater {
                    model: page.ownCopies
                    Loader {
                        width: column.width
                        sourceComponent: copyRow
                        onLoaded: item.entry = modelData
                    }
                }

                SectionHeader {
                    visible: page.otherCopies.length > 0
                    text: qsTr("Phone unknown")
                }
                Label {
                    visible: page.otherCopies.length > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.highlightColor
                    text: qsTr("Their names do not say which phone they are from. If you use Sailcast on another phone with this Nextcloud, they may be its backups. Choose them only if you do not need them.")
                }
                Repeater {
                    model: page.otherCopies
                    Loader {
                        width: column.width
                        sourceComponent: copyRow
                        onLoaded: item.entry = modelData
                    }
                }

                Item { visible: page.copies.length > 0; width: 1; height: Theme.paddingLarge }
                Label {
                    visible: page.copies.length > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeSmall
                    text: {
                        if (page.picked.length === 0) {
                            return qsTr("Nothing is chosen.")
                        }
                        var lines = [qsTr("%n copies are chosen", "", page.picked.length) + ", " + page.sizeText(page.pickedBytes)]
                        if (page.deletedCount > 0) {
                            lines.push(qsTr("%n of them are the only copy and cannot be brought back.", "", page.deletedCount))
                        }
                        return lines.join("\n")
                    }
                }
                Item { visible: page.copies.length > 0; width: 1; height: Theme.paddingMedium }
                ActionPill {
                    visible: page.copies.length > 0
                    x: Theme.horizontalPageMargin
                    kind: "primary"      // (475) also when the only copy of one is deleted (the remorse says it)
                    enabled: page.picked.length > 0 && !core.backupUploading && !remorse.active
                    text: qsTr("Clean up")
                    onClicked: {
                        if (page.deletedCount > 0) {
                            remorse.execute(qsTr("Deleting older copies"), function() { page.begin() })
                        } else {
                            page.begin()
                        }
                    }
                }
                Label {
                    visible: page.copies.length > 0
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * Theme.horizontalPageMargin
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("Your Nextcloud may keep deleted files in its trash for a while. They use space there until then.")
                }
            }
        }
        VerticalScrollDecorator {}
    }

    RemorsePopup { id: remorse }
}
