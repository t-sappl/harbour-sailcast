// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0

// (406, Forum wish) The folder picker of Sailfish OS for the archive folder
// (Settings → Downloads → Archive), the same way as CardFolderPicker for the
// folder on the memory card: loaded with Qt.createComponent by
// SettingsDownloadsPage only when asked, so a phone without the picker (or
// one of these properties) keeps the text field.
FolderPickerPage {
    // "settings…": no player bar over it (PlayerBar.isHiddenPage)
    objectName: "settingsArchiveFolderPicker"
    signal picked(string folder)
    dialogTitle: qsTr("Archive folder")
    showSystemFiles: false
    onSelectedPathChanged: {
        if (selectedPath) {
            picked(selectedPath)
        }
    }
}
