// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (471) One numbered step of "Move to a new phone": number (a check mark when done), title, and
// below it what belongs to the step. A step that has to wait is gray and says what for.
Column {
    id: step

    property int number: 1
    property string title: ""
    property bool done: false
    // What has to be done first, "" = nothing
    property string waitText: ""
    default property alias content: body.data

    width: parent ? parent.width : Screen.width

    Item {
        width: parent.width
        height: Math.max(Theme.itemSizeSmall, titleLabel.height + 2 * Theme.paddingMedium)

        Rectangle {
            id: circle
            x: Theme.horizontalPageMargin
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.fontSizeMedium * 1.7
            height: width
            radius: width / 2
            color: Theme.rgba(Theme.highlightBackgroundColor, step.done ? 0.2 : 0.4)
            opacity: step.waitText !== "" ? 0.5 : 1.0
            Label {
                visible: !step.done
                anchors.centerIn: parent
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.highlightColor
                text: step.number
            }
            Icon {
                visible: step.done
                anchors.centerIn: parent
                width: parent.width * 0.75
                height: width
                sourceSize.width: width
                source: "image://theme/icon-m-acknowledge"
                color: Theme.highlightColor
            }
        }
        Label {
            id: titleLabel
            anchors {
                left: circle.right
                leftMargin: Theme.paddingMedium
                right: parent.right
                rightMargin: Theme.horizontalPageMargin
                verticalCenter: parent.verticalCenter
            }
            wrapMode: Text.Wrap
            font.family: Theme.fontFamilyHeading
            color: step.waitText !== "" ? Theme.secondaryHighlightColor : Theme.highlightColor
            text: step.title
        }
    }

    Label {
        visible: step.waitText !== ""
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * Theme.horizontalPageMargin
        wrapMode: Text.Wrap
        font.pixelSize: Theme.fontSizeExtraSmall
        color: Theme.secondaryColor
        text: step.waitText
    }

    Column {
        id: body
        visible: step.waitText === ""
        width: parent.width
        spacing: Theme.paddingSmall
    }

    Item { width: 1; height: Theme.paddingLarge }
}
