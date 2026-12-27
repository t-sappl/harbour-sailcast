// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (488) The countdown over the page ("... · Tap to undo"), used instead of RemorsePopup
// everywhere. Silica's execute() on a popup that is still counting only swaps its callback:
// the first action never ran and the time was not started again. run() carries the waiting
// one out first. The same action once more leaves its countdown alone (the undo would be lost):
// it is known by `key`, by the text when none is given - pass one where two targets share a text.
RemorsePopup {
    id: popup

    property string runningKey

    function run(text, callback, timeout, key) {
        var next = key === undefined ? text : key
        if (popup.active) {
            if (runningKey === next) {
                return
            }
            popup.trigger()
        }
        runningKey = next
        popup.execute(text, callback, timeout)
    }
}
