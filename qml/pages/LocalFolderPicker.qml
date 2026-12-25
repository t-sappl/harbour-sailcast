// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0

// (478) The folder picker of Sailfish OS for "Add local folder": loaded with Qt.createComponent only
// when asked (as ArchiveFolderPicker), so a phone without the picker still starts the app.
FolderPickerPage {
    // "settings…": no player bar over it (PlayerBar.isHiddenPage)
    objectName: "settingsLocalFolderPicker"
    signal picked(string folder)
    dialogTitle: qsTr("Add folder")
    showSystemFiles: false
    onSelectedPathChanged: {
        if (selectedPath) {
            picked(selectedPath)
        }
    }
}
