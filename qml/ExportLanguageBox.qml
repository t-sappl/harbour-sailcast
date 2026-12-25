// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

// (454) Language of an export or a shared text: as the phone, English,
// Deutsch, Français. The last choice (ui.exportLang) is only the preset of
// these dialogs; the app itself keeps the language of the phone.
ComboBox {
    id: box
    readonly property var codes: ["", "en", "de", "fr"]
    readonly property string lang: codes[Math.max(0, Math.min(codes.length - 1, currentIndex))]
    property string hint: ""
    label: qsTr("Language")
    description: hint
    currentIndex: Math.max(0, codes.indexOf(core.setting("ui.exportLang", "")))
    menu: ContextMenu {
        MenuItem { text: qsTr("As the phone") }
        MenuItem { text: "English" }
        MenuItem { text: "Deutsch" }
        MenuItem { text: "Français" }
    }
    onCurrentIndexChanged: core.setSetting("ui.exportLang", box.lang)
}
