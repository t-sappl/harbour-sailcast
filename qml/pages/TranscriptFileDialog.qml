// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import "../"
import "../TimeFormat.js" as TimeFormat

// (470) A file of the user as the transcript of an episode: what is in it, before it is taken.
// Beginning and end of the text and how far the times go show whether it is the right episode and
// the whole file (Speech Note writes it while it still listens).
Dialog {
    id: dialog
    objectName: "transcriptFileDialog"
    readonly property bool hidesPlayerBar: true

    property int episodeId: -1
    property string path: ""
    property var info: ({})         // core.transcriptInfo() of the episode

    property int number: 0          // of the reading
    property var file: null         // null = still reading
    readonly property bool usable: file !== null && file.error === ""
    readonly property var fit: usable && file.timed ? core.transcriptFileFit(episodeId, file.last) : ({})

    canAccept: usable
    onAccepted: core.useTranscriptFile(number, episodeId)
    onRejected: core.dropTranscriptFile(number)

    Component.onCompleted: {
        number = core.readTranscriptFile(path)
        if (number === 0) {
            file = { error: qsTr("The file cannot be opened.") }
        }
    }
    Connections {
        target: core
        onTranscriptFileRead: if (number === dialog.number) dialog.file = file
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            DialogHeader {
                acceptText: qsTr("Use")
                title: qsTr("Transcript from a file")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: core.episode(dialog.episodeId).title || ""
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: {
                    var parts = [dialog.path.substring(dialog.path.lastIndexOf("/") + 1)]
                    if (dialog.usable) {
                        parts.push(dialog.file.format)
                        if (dialog.file.speakers > 1) parts.push(qsTr("%n speakers", "", dialog.file.speakers))
                    }
                    return parts.join(" · ")
                }
            }

            Label {
                visible: dialog.file !== null && !dialog.usable
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                color: Theme.errorColor
                text: visible ? dialog.file.error : ""
            }

            // How far the times go, against the length of the episode
            Label {
                visible: dialog.usable
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.primaryColor
                text: !visible ? ""
                      : !dialog.file.timed ? qsTr("Without times: you can read and search it, but it does not follow the playback.")
                      : dialog.fit.duration > 0
                        ? qsTr("The text goes up to %1, the episode lasts %2.").arg(TimeFormat.clock(dialog.file.last))
                                                                               .arg(TimeFormat.clock(dialog.fit.duration))
                        : qsTr("The text goes up to %1.").arg(TimeFormat.clock(dialog.file.last))
            }
            Label {
                visible: dialog.usable && (dialog.fit.fit === "short" || dialog.fit.fit === "long")
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.errorColor
                text: dialog.fit.fit === "long" ? qsTr("That is longer than the episode. Is it the right file?")
                                                : qsTr("The end is missing, or it belongs to another episode. Was the file finished?")
            }
            Label {
                visible: dialog.usable && dialog.file.timed === false
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("SRT and WebVTT files have times. In Speech Note, switch on the support for subtitles in the settings first, then transcribe and export as SRT.")
            }
            Label {
                visible: dialog.usable && dialog.info.stored === true
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryHighlightColor
                text: dialog.info.own === true ? qsTr("It replaces your own transcript of this episode.")
                                               : qsTr("It is shown instead of the one from the podcast. Delete it to load that one again.")
            }

            SectionHeader {
                visible: dialog.usable
                text: qsTr("Beginning")
            }
            Repeater {
                model: dialog.usable ? dialog.file.first : []
                delegate: pieceView
            }
            SectionHeader {
                visible: dialog.usable && dialog.file.end.length > 0
                text: qsTr("End")
            }
            Repeater {
                model: dialog.usable ? dialog.file.end : []
                delegate: pieceView
            }
        }
        VerticalScrollDecorator {}
    }

    Component {
        id: pieceView
        Column {
            width: column.width
            Label {
                visible: text !== ""
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                truncationMode: TruncationMode.Fade
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: {
                    var parts = []
                    if (modelData.seconds >= 0) parts.push(TimeFormat.clock(modelData.seconds))
                    if (modelData.speaker !== "") parts.push(modelData.speaker)
                    return parts.join(" · ")
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                maximumLineCount: 5
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSizeSmall
                textFormat: Text.PlainText
                text: modelData.text
            }
        }
    }

    BusyIndicator {
        anchors.centerIn: parent
        size: BusyIndicatorSize.Large
        running: dialog.file === null
    }
}
