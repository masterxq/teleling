// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Somebody logged in to the account on another device: was that you? Takes no space otherwise.
Rectangle {
    id: root

    readonly property var session: Teleling.newSession
    readonly property bool wanted: Teleling.registered && !!session.id

    visible: wanted
    implicitHeight: wanted ? column.implicitHeight + 2 * Kirigami.Units.largeSpacing : 0
    color: Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.negativeTextColor, 0.15)

    PendingCommand {
        id: confirmCommand
        onSucceeded: applicationWindow().showConfirmation(i18n("Login confirmed"))
    }
    PendingCommand {
        id: endCommand
        onSucceeded: endedDialog.open()
    }

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.margins: Kirigami.Units.largeSpacing
        spacing: Kirigami.Units.smallSpacing
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.bold: true
            text: i18n("New login to your account. Was this you?")
        }
        QQC2.Label {
            objectName: "newSessionText"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: [[root.session.device, root.session.location, root.session.ts > 0 ? Teleling.formatDateTime(root.session.ts) : ""].filter(t => t).join(", "),
                   root.session.count > 1 ? i18np("One more new login is waiting.", "%1 more new logins are waiting.", root.session.count - 1) : ""].filter(t => t).join("\n")
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.largeSpacing
            QQC2.Button {
                objectName: "newSessionYes"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                implicitHeight: Style.touchTarget
                enabled: !confirmCommand.busy && !endCommand.busy
                text: i18nc("@action:button", "Yes, it was me")
                onClicked: confirmCommand.run(Teleling.account("session_confirm", { id: root.session.id }))
            }
            QQC2.Button {
                objectName: "newSessionNo"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                implicitHeight: Style.touchTarget
                enabled: !confirmCommand.busy && !endCommand.busy
                icon.name: "system-log-out"
                text: i18nc("@action:button", "No, log it out")
                onClicked: endCommand.run(Teleling.account("session_end", { id: root.session.id }))
            }
        }
    }

    Kirigami.PromptDialog {
        id: endedDialog
        objectName: "sessionEndedDialog"
        title: i18nc("@title:dialog", "The device was logged out")
        subtitle: i18n("Somebody else had the code to your account. Never pass on codes from Telegram. Set a password, or change it if you have one, so that a code alone is not enough.")
        standardButtons: Kirigami.Dialog.Close
        customFooterActions: [
            Kirigami.Action {
                icon.name: "lock"
                text: i18nc("@title", "Password and e-mail")
                onTriggered: {
                    endedDialog.close();
                    applicationWindow().openLayer("pages/PasswordPage.qml");
                }
            }
        ]
    }
}
