// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0

// (400) The folder picker of Sailfish OS for "Folder on the memory card".
// Loaded with Qt.createComponent by CardFolderDialog only when asked: where
// the picker (or one of these properties) does not exist, the component
// fails to load and the text field stays the way (checked on the device and
// with the Harbour validator, test 4.354).
FolderPickerPage {
    // "settings…": no player bar over it (PlayerBar.isHiddenPage)
    objectName: "settingsCardFolderPicker"
    signal picked(string folder)
    dialogTitle: qsTr("Folder on the memory card")
    showSystemFiles: false
    onSelectedPathChanged: {
        if (selectedPath) {
            picked(selectedPath)
        }
    }
}
