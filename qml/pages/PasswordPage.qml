// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// The password of the two-step verification and the e-mail addresses of the account.
AccountPage {
    id: page

    readonly property var password: result.password || ({})
    readonly property bool resetPending: (password.reset_at || 0) > 0

    title: i18nc("@title", "Password and e-mail")
    loadCommand: "password_load"

    function openForm(mode) {
        const form = applicationWindow().openLayer("pages/PasswordFormPage.qml", { mode: mode, password: password });
        if (form)
            form.finished.connect(changed);
    }
    // password: the new state, or undefined to ask for it.
    function changed(password) {
        if (password)
            patch({ password: password });
        else
            reload();
    }
    function forgotten() {
        if (password.has_email)
            run("password_recover", {}, data => {
                const form = applicationWindow().openLayer("pages/PasswordFormPage.qml", { mode: "recover", password: password, code: data });
                if (form)
                    form.finished.connect(changed);
            });
        else
            resetDialog.open();
    }
    function reset() {
        run("password_reset", {}, data => {
            if (data.state === "declined")
                problem = i18n("Telegram does not reset the password now. It can be tried again after %1.", Teleling.formatDateTime(data.at));
            else if (data.state === "done")
                applicationWindow().showConfirmation(i18n("The password is removed"));
            reload();
        });
    }

    // ---- an address that waits for its code
    FormCard.FormHeader {
        visible: pendingCard.visible
        title: i18nc("@title:group", "Confirm the recovery address")
    }
    FormCard.FormCard {
        id: pendingCard
        visible: !!page.password.email_pending
        FormCard.AbstractFormDelegate {
            background: null
            contentItem: CodeEntry {
                objectName: "pendingEmail"
                byEmail: true
                emailResend: true
                code: ({ email: page.password.email_pending, code_length: page.password.code_length })
                busy: page.busy
                onSubmitted: text => page.run("password_email_code", { code: text }, data => page.changed(data.password))
                onResend: page.run("password_email_resend", {}, data => {
                    page.changed(data.password);
                    applicationWindow().showConfirmation(i18n("Code sent"));
                })
            }
        }
        FormCard.FormButtonDelegate {
            icon.name: "dialog-cancel"
            text: i18nc("@action", "Do not use this address")
            enabled: !page.busy
            onClicked: page.run("password_email_cancel", {}, data => page.changed(data.password))
        }
    }

    // ---- password
    FormCard.FormHeader {
        visible: page.loaded
        title: i18nc("@title:group", "Two-step verification")
    }
    FormCard.FormCard {
        visible: page.loaded
        FormCard.FormTextDelegate {
            visible: !page.password.set
            text: page.password.email_pending ? i18n("Password not active yet") : i18n("No password set")
            description: page.password.email_pending ? i18n("It applies once the recovery address is confirmed.") : i18n("With a password, a stolen SMS code is not enough to get into your account. It is asked for when you log in on a new device.")
        }
        FormCard.FormButtonDelegate {
            objectName: "setPassword"
            visible: !!page.password.set || !page.password.email_pending
            icon.name: "lock"
            text: page.password.set ? i18nc("@action", "Change password") : i18nc("@action", "Set a password")
            description: page.password.set && page.password.hint ? i18n("Hint: %1", page.password.hint) : ""
            onClicked: page.openForm(page.password.set ? "change" : "set")
        }
        FormCard.FormButtonDelegate {
            objectName: "recoveryEmail"
            visible: !!page.password.set
            icon.name: "mail-message"
            text: i18nc("@action", "Recovery e-mail address")
            description: page.password.has_email ? i18n("Set. It helps when you forget the password.") : i18n("Not set. Without it, a forgotten password can only be reset after a week.")
            onClicked: page.openForm("email")
        }
        FormCard.FormButtonDelegate {
            objectName: "removePassword"
            visible: !!page.password.set
            icon.name: "edit-delete"
            text: i18nc("@action", "Remove password")
            onClicked: page.openForm("remove")
        }
        FormCard.FormButtonDelegate {
            objectName: "forgotPassword"
            visible: !!page.password.set && !page.resetPending
            icon.name: "question"
            text: i18nc("@action", "Forgot the password?")
            enabled: !page.busy
            onClicked: page.forgotten()
        }
        FormCard.FormButtonDelegate {
            objectName: "resetPending"
            visible: page.resetPending
            readonly property bool due: page.resetPending && Teleling.now() >= page.password.reset_at
            icon.name: "question"
            text: due ? i18nc("@action", "Remove the forgotten password now") : i18nc("@action", "Cancel the reset")
            description: due ? i18n("The waiting time is over.") : i18n("The password can be removed from %1.", Teleling.formatDateTime(page.password.reset_at || 0))
            enabled: !page.busy
            onClicked: due ? page.reset() : page.run("password_reset_cancel", {}, () => page.reload())
        }
    }

    // ---- login e-mail
    FormCard.FormHeader {
        visible: page.loaded && !!page.password.login_email
        title: i18nc("@title:group", "Codes for logging in")
    }
    FormCard.FormCard {
        visible: page.loaded && !!page.password.login_email
        FormCard.FormButtonDelegate {
            objectName: "loginEmailRow"
            icon.name: "mail-message"
            text: i18nc("@action", "Login e-mail address")
            description: page.password.login_email || ""
            onClicked: page.openForm("login_email")
        }
    }
    Item { implicitHeight: Kirigami.Units.gridUnit }

    ConfirmDialog {
        id: resetDialog
        objectName: "resetDialog"
        title: i18nc("@title:dialog", "Reset the password?")
        subtitle: i18n("There is no recovery e-mail address. Telegram removes the password after a waiting time of about a week, in which you can cancel this on every device.")
        actionText: i18nc("@action:button", "Reset")
        actionIcon: "edit-clear"
        onConfirmed: page.reset()
    }
}
