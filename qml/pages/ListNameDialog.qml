// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (475) Name of a new or renamed list. (477) For a new one the choice between adding episodes by
// hand and filling it automatically; then the page for that comes next (appWindow.newList).
Dialog {
    id: dialog
    objectName: "listNameDialog"
    readonly property bool hidesPlayerBar: true

    property string title: qsTr("New list")
    property string initialName: ""
    property alias listName: nameField.text
    property int exceptId: 0        // the list being renamed
    property bool offerRules: false
    property bool fillsItself: false
    readonly property int problem: core.listNameProblem(nameField.text, exceptId)

    canAccept: problem === 0

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: dlgColumn.height + Theme.paddingLarge
        Column {
            id: dlgColumn
            width: parent.width
            spacing: Theme.paddingMedium

            DialogHeader {
                title: dialog.title
                acceptText: dialog.fillsItself ? qsTr("Next") : qsTr("Save")
            }

            TextField {
                id: nameField
                width: parent.width
                text: dialog.initialName
                focus: true
                label: qsTr("List name")
                placeholderText: qsTr("e.g. Bedtime")
                // Without word prediction: see FolderNameDialog
                inputMethodHints: Qt.ImhNoPredictiveText
                errorHighlight: dialog.problem === 2
                EnterKey.iconSource: dialog.offerRules ? "image://theme/icon-m-enter-close"
                                                       : "image://theme/icon-m-enter-accept"
                EnterKey.enabled: dialog.canAccept
                EnterKey.onClicked: {
                    if (dialog.offerRules) {
                        focus = false       // the choice below comes into view
                    } else {
                        dialog.accept()
                    }
                }
            }

            Column {
                visible: dialog.offerRules
                width: parent.width
                TextSwitch {
                    automaticCheck: false
                    checked: !dialog.fillsItself
                    onClicked: dialog.fillsItself = false
                    text: qsTr("I add episodes myself")
                }
                TextSwitch {
                    automaticCheck: false
                    checked: dialog.fillsItself
                    onClicked: dialog.fillsItself = true
                    text: qsTr("Fill automatically with new episodes")
                    description: qsTr("You choose the podcasts, folders or words next.")
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: dialog.problem === 2
                      ? qsTr("A list with this name exists already")
                      : (dialog.offerRules ? qsTr("You can change this at any time in \"Manage lists\".") + " " : "")
                        + qsTr("A list is a second playlist of your own: it plays its episodes in turn and stops at its end.")
            }
        }
        VerticalScrollDecorator {}
    }
}
