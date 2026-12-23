// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models

// Switch for one boolean of the settings object (Teleling.settings); hidden if the platform does not offer it.
FormCard.FormSwitchDelegate {
    id: root

    required property string setting
    readonly property QtObject settings: Teleling.settings
    readonly property bool available: !!settings && settings[setting] !== undefined

    visible: available
    checked: available && !!settings[setting]
    onToggled: settings[setting] = checked
}
