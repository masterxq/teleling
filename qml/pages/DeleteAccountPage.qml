// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// When Telegram deletes an unused account, and deleting it now.
AccountPage {
    id: page

    property bool hasPassword: false
    // Came here because the new terms of service were not accepted.
    property bool refusedTerms: false

    title: i18nc("@title", "Delete account")
    loadCommand: "account_ttl_load"

    PendingCommand {
        id: passwordCommand
        handlesErrors: true
        onSucceeded: data => page.hasPassword = !!(data.password && data.password.set)
    }
    onLoadedChanged: if (loaded) passwordCommand.run(Teleling.account("password_load"))
    onFailed: error => {
        if (error.startsWith("password_required"))
            hasPassword = true;
    }

    FormCard.FormSectionText {
        visible: page.refusedTerms
        text: i18n("Without agreeing to its terms of service, Telegram does not let you keep the account. You can also decide later: go back to go on using it.")
    }
    FormCard.FormHeader {
        visible: page.loaded
        title: i18nc("@title:group", "If you stop using Telegram")
    }
    FormCard.FormCard {
        visible: page.loaded
        DaysComboBox {
            text: i18nc("@label:listbox", "Delete my account after")
            description: i18n("Counted from the last time you used it on any device.")
            days: page.result.days || 0
            choices: [30, 91, 182, 365, 548, 730]
            enabled: !page.busy
            onChosen: days => page.run("account_ttl_set", { days: days }, data => page.patch({ days: data.days || days }))
        }
    }
    FormCard.FormHeader {
        title: i18nc("@title:group", "Delete now")
    }
    FormCard.FormCard {
        FormCard.FormButtonDelegate {
            objectName: "deleteAccount"
            icon.name: "edit-delete"
            icon.color: Kirigami.Theme.negativeTextColor
            text: i18nc("@action", "Delete my account…")
            description: i18n("Deletes your messages, chats and contacts on Telegram for good. To leave only this device, log out instead.")
            enabled: !page.busy && !passwordCommand.busy
            onClicked: deleteDialog.open()
        }
    }
    Item { implicitHeight: Kirigami.Units.gridUnit }

    DeleteAccountDialog {
        id: deleteDialog
        askPassword: page.hasPassword
        onConfirmed: password => page.run("account_delete", { password: password })
    }
}
