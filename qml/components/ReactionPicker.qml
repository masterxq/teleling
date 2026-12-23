// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.teleling.ui

// All reactions that a message allows, to choose one.
Kirigami.Dialog {
    id: root
    objectName: "reactionPicker"

    property var emojis: []

    signal picked(string emoji)

    title: i18nc("@title:dialog", "React")
    preferredWidth: Kirigami.Units.gridUnit * 20
    standardButtons: Kirigami.Dialog.NoButton
    padding: Kirigami.Units.largeSpacing

    Flow {
        Repeater {
            model: root.emojis
            delegate: QQC2.ToolButton {
                required property string modelData
                objectName: "reactionChoice"
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                text: modelData
                font.pointSize: Kirigami.Theme.defaultFont.pointSize * 1.5
                onClicked: {
                    root.close();
                    root.picked(modelData);
                }
            }
        }
    }
}
