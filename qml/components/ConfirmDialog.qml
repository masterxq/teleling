// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Asks before something is done that is not undone with a tap.
Kirigami.PromptDialog {
    id: root

    property string actionText
    property string actionIcon

    signal confirmed()

    standardButtons: Kirigami.Dialog.Cancel
    customFooterActions: [
        Kirigami.Action {
            text: root.actionText
            icon.name: root.actionIcon
            onTriggered: {
                root.close();
                root.confirmed();
            }
        }
    ]
}
