// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Sailfish.Pickers 1.0

// (420) The folder picker of Sailfish OS for the folder with gPodder's files
// (GpodderFilesPage), the same way as ArchiveFolderPicker: loaded with
// Qt.createComponent only when asked, so a phone without the picker gets a
// message instead of a broken page.
FolderPickerPage {
    // "settings…": no player bar over it (PlayerBar.isHiddenPage)
    objectName: "settingsGpodderFolderPicker"
    signal picked(string folder)
    dialogTitle: qsTr("Folder with the gPodder files")
    showSystemFiles: false
    onSelectedPathChanged: {
        if (selectedPath) {
            picked(selectedPath)
        }
    }
}
