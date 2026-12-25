// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (475) "Manage lists": create, rename, order and delete the own lists. (476) A tap opens the
// rule that fills a list, press and hold the menu. (478) Dragged by the handle into order.
Page {
    readonly property bool hidesPlayerBar: true
    id: page
    objectName: "listsPage"

    property var lists: core.lists()
    // (478) The rows: a model of its own, so a row being dragged by its handle keeps its delegate
    ListModel { id: rows }
    property bool dragging: false
    function reload() {
        lists = core.lists()
        rows.clear()
        for (var i = 0; i < lists.length; i++) {
            rows.append({ listId: lists[i].listId, name: lists[i].name, count: lists[i].count,
                          hasRule: lists[i].hasRule === true,
                          summary: lists[i].hasRule ? core.listRuleSummary(lists[i].listId) : "" })
        }
    }
    Component.onCompleted: reload()
    readonly property int ruleCount: {
        var n = 0
        for (var i = 0; i < lists.length; i++) {
            if (lists[i].hasRule) {
                n++
            }
        }
        return n
    }
    function openRules(listId, name) {
        pageStack.push(Qt.resolvedUrl("ListRulesDialog.qml"), { listId: listId, listName: name })
    }
    Connections {
        target: core
        onListsChanged: if (!page.dragging) page.reload()
        onQueueChanged: if (!page.dragging) page.reload()
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        clip: true
        currentIndex: -1
        model: rows
        move: Transition { NumberAnimation { properties: "y"; duration: 150 } }
        moveDisplaced: Transition { NumberAnimation { properties: "y"; duration: 150 } }

        header: Column {
            width: list.width
            PageHeader {
                title: qsTr("Manage lists")
            }
            Label {
                visible: rows.count > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                height: implicitHeight + Theme.paddingMedium
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryHighlightColor
                text: page.ruleCount > 1
                      ? qsTr("Tap a list to fill it automatically. An episode that fits several lists goes into the upper one.")
                      : qsTr("Tap a list to fill it automatically with new episodes.")
            }
        }

        PullDownMenu {
            MenuItem {
                text: qsTr("New list …")
                onClicked: appWindow.newList()
            }
        }

        delegate: ListItem {
            id: row
            width: list.width
            contentHeight: Math.max(Theme.itemSizeMedium, rowColumn.height + 2 * Theme.paddingMedium)
            highlighted: down || menuOpen || handle.pressed
            onClicked: page.openRules(model.listId, model.name)
            menu: Component {
                ContextMenu {
                    MenuItem {
                        text: qsTr("Fill automatically …")
                        onClicked: page.openRules(model.listId, model.name)
                    }
                    MenuItem {
                        visible: model.hasRule      // (485) also one whose podcasts are gone
                        text: qsTr("Stop filling automatically")
                        onClicked: appWindow.remorseStopFilling(model.listId, model.name)
                    }
                    MenuItem {
                        text: qsTr("Rename")
                        onClicked: appWindow.renameList(model.listId, model.name)
                    }
                    MenuItem {
                        visible: index > 0
                        text: qsTr("Move up")
                        onClicked: core.moveList(model.listId, -1)
                    }
                    MenuItem {
                        visible: index < rows.count - 1
                        text: qsTr("Move down")
                        onClicked: core.moveList(model.listId, 1)
                    }
                    MenuItem {
                        text: qsTr("Delete")
                        onClicked: pageStack.push(Qt.resolvedUrl("ListDeleteDialog.qml"), {
                            listId: model.listId, listName: model.name, count: model.count
                        })
                    }
                }
            }
            // (478) Drag handle, as in the playlist: only here a drag starts
            MouseArea {
                id: handle
                visible: rows.count > 1
                width: Theme.horizontalPageMargin + Theme.iconSizeSmall + Theme.paddingMedium
                height: row.contentHeight
                preventStealing: true
                property int startIndex: -1
                property int draggedId: 0
                onPressed: {
                    page.dragging = true
                    startIndex = index
                    draggedId = model.listId
                    list.interactive = false
                }
                onPositionChanged: {
                    var y = mapToItem(list.contentItem, mouse.x, mouse.y).y
                    var target = list.indexAt(list.width / 2, y)
                    if (target < 0 || target === index) {
                        return
                    }
                    var item = list.itemAt(list.width / 2, y)
                    var middle = item.y + item.height / 2
                    if ((target > index && y > middle) || (target < index && y < middle)) {
                        rows.move(index, target, 1)
                    }
                }
                onReleased: drop()
                onCanceled: drop()
                function drop() {
                    list.interactive = true
                    page.dragging = false
                    var step = index - startIndex
                    if (step !== 0) {
                        core.moveList(draggedId, step)
                    } else {
                        page.reload()
                    }
                }
                Column {
                    anchors {
                        verticalCenter: parent.verticalCenter
                        left: parent.left
                        leftMargin: Theme.horizontalPageMargin
                    }
                    spacing: Math.round(Theme.paddingSmall * 0.8)
                    Repeater {
                        model: 3
                        Rectangle {
                            width: Theme.iconSizeSmall
                            height: Math.max(2, Math.round(Theme.paddingSmall / 2))
                            radius: height / 2
                            color: handle.pressed ? Theme.highlightColor : Theme.secondaryColor
                        }
                    }
                }
            }
            Column {
                id: rowColumn
                anchors {
                    left: parent.left
                    right: parent.right
                    leftMargin: rows.count > 1 ? handle.width : Theme.horizontalPageMargin
                    rightMargin: Theme.horizontalPageMargin
                    verticalCenter: parent.verticalCenter
                }
                Label {
                    width: parent.width
                    text: model.name
                    truncationMode: TruncationMode.Fade
                    color: row.highlighted ? Theme.highlightColor : Theme.primaryColor
                }
                Label {
                    width: parent.width
                    text: qsTr("%n episodes", "", model.count) + (model.hasRule ? " · " + model.summary : "")
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: row.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                }
            }
        }

        ViewPlaceholder {
            enabled: rows.count === 0
            text: qsTr("No lists yet")
            hintText: qsTr("Pull down to add one")
        }

        VerticalScrollDecorator {}
    }
}
