// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models

// Choice for one value of the settings object (Teleling.settings) from model [{text, value}]; hidden if the platform
// does not offer the setting.
FormCard.FormComboBoxDelegate {
    id: root

    required property string setting
    readonly property QtObject settings: Teleling.settings
    readonly property bool available: !!settings && settings[setting] !== undefined
    readonly property var current: available ? settings[setting] : undefined

    function sync() {
        currentIndex = Math.max(0, indexOfValue(current));
    }

    visible: available
    textRole: "text"
    valueRole: "value"
    onCurrentChanged: sync()
    Component.onCompleted: sync()
    onActivated: settings[setting] = currentValue
}
