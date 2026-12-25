// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "TimeFormat.js" as TimeFormat

// (472) A backup on its way to or from the Nextcloud: how far it is, and "Stop". Used on the backup
// page, on "Move to a new phone" (upload) and on the restore page (download).
Column {
    id: transfer

    property bool download: false
    readonly property var transferState: download ? core.nextcloudDownload : core.nextcloudUpload
    readonly property string step: transferState.step || ""
    readonly property real done: transferState.done || 0
    readonly property real total: transferState.total || 0

    visible: step !== ""
    width: parent ? parent.width : Screen.width

    function sizeText(bytes) {
        var mb = bytes / (1024 * 1024)
        return mb < 10 ? qsTr("%1 MB").arg(Number(mb).toLocaleString(Qt.locale(), "f", 1)).replace(/ /g, "\u00a0")
                       : TimeFormat.size(bytes, qsTr("%1 MB"), qsTr("%1 GB"))
    }

    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.highlightColor
        text: transfer.step === "pack" ? qsTr("Is being packed for the Nextcloud …")
            : transfer.download ? qsTr("Is being loaded from the Nextcloud …")
            : qsTr("Is being copied to the Nextcloud …")
    }
    ProgressBar {
        width: parent.width
        indeterminate: transfer.total <= 0
        minimumValue: 0
        maximumValue: Math.max(1, transfer.total)
        value: transfer.done
        // Packing takes seconds: the megabytes are those that are sent
        label: transfer.step === "pack" || transfer.total <= 0 ? ""
               : qsTr("%1 of %2").arg(transfer.sizeText(transfer.done)).arg(transfer.sizeText(transfer.total))
    }
    ActionPill {
        x: Theme.horizontalPageMargin
        text: qsTr("Stop")
        // The last step (the finished file gets its name) takes a moment and is not interrupted
        enabled: transfer.step !== "finish"
        onClicked: transfer.download ? core.stopNextcloudDownload() : core.stopNextcloudUpload()
    }
}
