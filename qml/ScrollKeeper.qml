// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (410, reworked 412) Keeps the scroll position of a page while another page
// (a time picker, a folder picker, "Files") is on top of it. Swiping back, the
// page was seen jumping: the shift happens while the other page is still
// leaving - before this page is Active - so the first version (restore when
// Active) came too late and could not even see it.
// Now (as the Sailwave station list since build 311):
//  - remember() right before the pageStack.push() saves contentY;
//  - while another page is on top, a change of contentY that nobody asked
//    for (the content is rebuilt, the height collapses, the Flickable clamps
//    contentY) is set back at once; the log tells it, with a stack trace;
//  - the position is set again at "Activating", and checked three times in
//    the first ~150 ms of "Active" (the content may still be rebuilding);
//  - never against the user: dragging, flicking or an open pulley menu end
//    it, and nothing is moved then.
// Use: id: keeper; flick: theFlickable; page: page; name: "…"; call
// keeper.remember() right before the push. The log lines start with "Scroll:".
Item {
    id: keeper

    property Flickable flick
    property Page page
    property string name: ""
    property real savedY: 0
    property bool armed: false
    property bool _setting: false
    property int _checks: 0

    function remember() {
        if (!flick) {
            return
        }
        // Not while the content is still collapsed after a return (a handler
        // of the page may push before this keeper has restored the position):
        // the saved one stays
        if (armed && flick.contentHeight - flick.height < savedY) {
            return
        }
        savedY = flick.contentY
        armed = true
        _log("remember")
    }

    function _statusName(status) {
        return status === PageStatus.Active ? "Active" : status === PageStatus.Activating ? "Activating"
             : status === PageStatus.Deactivating ? "Deactivating" : "Inactive"
    }

    function _log(what) {
        console.log("Scroll: " + name + " " + what + ": contentY " + Math.round(flick.contentY)
                    + " (saved " + Math.round(savedY) + "), content height " + Math.round(flick.contentHeight)
                    + ", height " + Math.round(flick.height))
    }

    function _userBusy() {
        var menu = flick.pullDownMenu
        return flick.dragging || flick.flicking || (menu !== undefined && menu !== null && menu.active === true)
    }

    // Sets the saved position (as far as the content reaches); true if it moved
    function _apply(why) {
        if (!armed || !flick) {
            return false
        }
        var maxY = flick.originY + Math.max(0, flick.contentHeight - flick.height)
        var target = Math.min(savedY, maxY)
        if (Math.abs(flick.contentY - target) <= 2) {
            return false
        }
        console.warn("Scroll: " + name + " was at " + Math.round(flick.contentY) + " instead of " + Math.round(target)
                     + " (" + why + ", content height " + Math.round(flick.contentHeight) + ") - set back")
        _setting = true
        flick.contentY = target
        _setting = false
        return true
    }

    function _pageOnTop() {
        return page && page.status !== PageStatus.Active
    }

    Connections {
        target: keeper.page
        onStatusChanged: {
            if (!keeper.armed) {
                return
            }
            var status = keeper.page.status
            keeper._log(keeper._statusName(status))
            if (status === PageStatus.Activating) {
                if (keeper._userBusy()) {
                    keeper.armed = false
                    return
                }
                keeper._apply("activating")
            } else if (status === PageStatus.Active) {
                keeper._checks = 0
                keeper._check()
                if (keeper.armed) {
                    checkTimer.restart()
                }
            }
        }
    }

    // The three checks of "Active"
    function _check() {
        if (!armed) {
            return
        }
        if (_userBusy()) {
            armed = false
            return
        }
        _apply("active, check " + (_checks + 1))
        _checks++
        if (_checks >= 3) {
            armed = false
            checkTimer.stop()
        }
    }

    Timer {
        id: checkTimer
        interval: 75
        repeat: true
        onTriggered: keeper._check()
    }

    // A change nobody asked for while another page is on top (or this one is
    // coming back): set back at once, and say where it came from
    Connections {
        target: keeper.flick
        onContentYChanged: {
            if (!keeper.armed || keeper._setting || !keeper._pageOnTop() || keeper._userBusy()) {
                return
            }
            if (Math.abs(keeper.flick.contentY - keeper.savedY) > 2 && keeper._apply("foreign change")) {
                console.trace()
            }
        }
        // The content comes back (rebuilt): the position can be kept again
        onContentHeightChanged: {
            if (keeper.armed && !keeper._setting && keeper._pageOnTop() && !keeper._userBusy()) {
                keeper._apply("content height changed")
            }
        }
    }
}
