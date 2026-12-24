// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Deleting the account asks twice: what is lost, then the word DELETE typed in (and the password, if there is one).
Kirigami.PromptDialog {
    id: root

    // Asks for the password of the two-step verification as well.
    property bool askPassword: false
    property bool sure: false
    readonly property string word: i18nc("typed to confirm that the account is deleted; capital letters", "DELETE")
    readonly property bool complete: sure && wordField.text.trim().toUpperCase() === word && (!askPassword || passwordField.text.length > 0)

    signal confirmed(string password)

    function run() {
        if (!complete)
            return;
        const password = passwordField.take();
        close();
        confirmed(password);
    }

    objectName: "deleteAccountDialog"
    title: sure ? i18nc("@title:dialog", "Really delete the account?") : i18nc("@title:dialog", "Delete the account?")
    onOpened: {
        sure = false;
        wordField.clear();
        passwordField.clear();
    }
    onClosed: passwordField.clear()
    standardButtons: Kirigami.Dialog.Cancel
    customFooterActions: [
        Kirigami.Action {
            visible: !root.sure
            text: i18nc("@action:button", "Continue")
            onTriggered: {
                root.sure = true;
                wordField.forceActiveFocus();
            }
        },
        Kirigami.Action {
            visible: root.sure
            enabled: root.complete
            icon.name: "edit-delete"
            text: i18nc("@action:button", "Delete account")
            onTriggered: root.run()
        }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: root.sure ? i18n("This cannot be undone. Type %1 to confirm.", root.word)
                            : i18n("Your Telegram account is deleted for good, on all devices: your messages, chats and contacts. Groups and channels you made stay without you. Logging in again with the number starts a new, empty account.")
        }
        TouchField {
            id: wordField
            objectName: "deleteWord"
            visible: root.sure
            inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhUppercaseOnly
            placeholderText: root.word
            onAccepted: root.askPassword ? passwordField.forceActiveFocus() : root.run()
        }
        SecretField {
            id: passwordField
            objectName: "deletePassword"
            visible: root.sure && root.askPassword
            placeholderText: i18nc("@info:placeholder", "Password")
            onAccepted: root.run()
        }
    }
}
