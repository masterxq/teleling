// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Asks before an address opens that the user has not seen, and shows all of it: behind an ad or the button of a bot.
Kirigami.Dialog {
    id: root

    property string url

    signal confirmed(string url)

    title: i18nc("@title:dialog", "Open this address?")
    standardButtons: Kirigami.Dialog.Cancel
    preferredWidth: Kirigami.Units.gridUnit * 20
    padding: Kirigami.Units.largeSpacing
    ColumnLayout {
        QQC2.Label {
            objectName: "linkAddress"
            Layout.fillWidth: true
            text: root.url
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
        }
    }
    customFooterActions: [
        Kirigami.Action {
            text: i18nc("@action:button an address", "Open")
            icon.name: "internet-services"
            onTriggered: {
                root.close();
                root.confirmed(root.url);
            }
        }
    ]
}
