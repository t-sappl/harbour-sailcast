// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6

// (489) The selection mode of a list: press and hold starts it (menu), a tap marks a row,
// a long press marks everything from the last tapped row. Knows integer keys only (episode
// or bookmark ids, as the page says); the page gives the keys of the list and the actions
// (SelectionBar). (490) One selection for all actions: each takes of the marked ones what it
// can. `selected` is replaced as a whole so the rows see the change.
QtObject {
    id: state

    property bool active: false
    property string kind: ""            // what the selection is for, the page's word
    property var selected: ({})
    property int count: 0
    property int anchorId: -1

    // Set by the page: function() -> the keys that can be marked, in the order of the list
    property var allKeys
    // function(a, b) -> the keys between two of them, both ends; (490) not set: by allKeys()
    property var keysBetween
    signal marked()                     // after a mark was set (for a hint)

    function copy() {
        var map = {}
        for (var k in selected) {
            if (selected[k] === true) map[k] = true
        }
        return map
    }

    function apply(map) {
        var n = 0
        for (var k in map) {
            if (map[k] === true) n++
        }
        selected = map
        count = n
    }

    // The marked keys that are in the list now (a mark left over from an earlier search stays
    // out), (490) in the order of the list
    function visibleKeys() {
        var all = allKeys()
        var list = []
        for (var i = 0; i < all.length; i++) {
            if (selected[all[i]] === true) list.push(all[i])
        }
        return list
    }

    function between(a, b) {
        if (keysBetween) return keysBetween(a, b)
        var all = allKeys()
        var from = -1
        var to = -1
        for (var i = 0; i < all.length; i++) {
            if (all[i] === a) from = i
            if (all[i] === b) to = i
        }
        var list = []
        if (from < 0 || to < 0) return list
        for (var k = Math.min(from, to); k <= Math.max(from, to); k++) list.push(all[k])
        return list
    }

    // (490) Several rows with one tap (the header of an episode): all marked -> none, else all
    function toggleList(ids) {
        var map = copy()
        var all = true
        for (var i = 0; i < ids.length; i++) {
            if (map[ids[i]] !== true) all = false
        }
        for (var k = 0; k < ids.length; k++) {
            if (all) delete map[ids[k]]
            else map[ids[k]] = true
        }
        anchorId = !all && ids.length > 0 ? ids[ids.length - 1] : -1
        apply(map)
        if (count > 0) marked()
    }

    function begin(newKind, ids) {
        var map = {}
        for (var i = 0; i < ids.length; i++) map[ids[i]] = true
        kind = newKind
        anchorId = ids.length === 1 ? ids[0] : -1
        active = true
        apply(map)
        if (count > 0) marked()
    }

    function end() {
        active = false
        kind = ""
        anchorId = -1
        apply({})
    }

    function toggle(id) {
        var map = copy()
        if (map[id] === true) {
            delete map[id]
            // The anchor of a range only on a marked row
            if (anchorId === id) anchorId = -1
        } else {
            map[id] = true
            anchorId = id
        }
        apply(map)
        if (count > 0) marked()
    }

    // From the last tapped row to this one (all marked); without an anchor only this row
    function range(id) {
        var map = copy()
        var ids = anchorId >= 0 ? between(anchorId, id) : []
        if (ids.length === 0) ids = [id]
        for (var i = 0; i < ids.length; i++) map[ids[i]] = true
        anchorId = id
        apply(map)
    }

    function selectList(ids) {
        var map = {}
        for (var i = 0; i < ids.length; i++) map[ids[i]] = true
        anchorId = -1
        apply(map)
    }

    function selectAll() {
        selectList(allKeys())
    }

    function invert() {
        var all = allKeys()
        var map = {}
        for (var i = 0; i < all.length; i++) {
            if (selected[all[i]] !== true) map[all[i]] = true
        }
        anchorId = -1
        apply(map)
    }

    // Rows gone (deleted elsewhere, filter): their marks go
    function prune() {
        var all = allKeys()
        var map = {}
        for (var i = 0; i < all.length; i++) {
            if (selected[all[i]] === true) map[all[i]] = true
        }
        if (anchorId >= 0 && map[anchorId] !== true) anchorId = -1
        apply(map)
    }
}
