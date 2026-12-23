// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import org.kde.kirigami as Kirigami
import org.teleling.ui

// Telegram checked who is behind this account or channel.
Kirigami.Icon {
    source: "checkmark"
    implicitWidth: Kirigami.Units.iconSizes.small
    implicitHeight: implicitWidth
    color: Style.accentText
    isMask: true
    Accessible.name: i18nc("account or channel", "Verified")
}
