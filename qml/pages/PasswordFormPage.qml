// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// One change of the password or an e-mail address. mode: "set", "change", "remove", "email" (recovery address),
// "recover" (code: the answer to password_recover) or "login_email" (address, then its code).
FormPage {
    id: page

    required property string mode
    property var password: ({})
    property var code: null

    // state: the password object after the change, undefined when the page before has to ask for it.
    signal finished(var state)

    readonly property bool asksOld: ["change", "remove", "email"].includes(mode)
    readonly property bool asksNew: ["set", "change", "recover"].includes(mode)
    readonly property bool asksCode: mode === "recover" || (mode === "login_email" && code !== null)
    readonly property bool asksEmail: mode === "set" || mode === "email" || (mode === "login_email" && code === null)

    title: ({ set: i18nc("@title", "Set a password"), change: i18nc("@title", "Change password"), remove: i18nc("@title", "Remove password"),
              email: i18nc("@title", "Recovery e-mail address"), recover: i18nc("@title", "New password"), login_email: i18nc("@title", "Login e-mail address") })[mode]
    firstField: asksOld ? oldField : mode === "set" ? newFields.field : mode === "login_email" ? emailField : codeField

    function done(state, text) {
        finished(state);
        close();
        applicationWindow().showConfirmation(text);
    }
    readonly property bool complete: (!asksOld || oldField.text.length > 0) && (!asksNew || newFields.complete)
                                     && (mode !== "recover" || codeField.text.trim().length > 0)
                                     && (mode === "set" ? emailField.text.trim().length === 0 || emailField.text.includes("@") : !asksEmail || emailField.text.includes("@"))
    function submit() {
        if (!complete || busy)
            return;
        const old = asksOld ? oldField.take() : "";
        const email = emailField.text.trim();
        switch (mode) {
        case "set": {
            const values = { old: "", "new": newFields.take(), hint: newFields.hint };
            if (email)
                values.email = email;
            run("password_set", values, data => done(data.password, data.password && data.password.email_pending ? i18n("Confirm the e-mail address") : i18n("Password set")));
            break;
        }
        case "change":
            run("password_set", { old: old, "new": newFields.take(), hint: newFields.hint }, data => done(data.password, i18n("Password changed")));
            break;
        case "remove":
            run("password_set", { old: old, "new": "", hint: "" }, data => done(data.password, i18n("The password is removed")));
            break;
        case "email":
            run("password_email_set", { password: old, email: email }, data => done(data.password, data.password && data.password.email_pending ? i18n("Confirm the e-mail address") : i18n("Address saved")));
            break;
        case "recover": {
            const text = codeField.text.trim();
            codeField.clear();
            run("password_recover_code", { code: text, "new": newFields.take(), hint: newFields.hint }, data => done(data.password, i18n("Password changed")));
            break;
        }
        case "login_email":
            run("login_email_set", { email: email }, data => code = data);
            break;
        }
    }

    QQC2.Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        visible: text.length > 0
        text: {
            switch (page.mode) {
            case "set": return i18n("Telegram asks for this password when you log in on a new device. Without it and without a recovery address you cannot get in: choose one you will remember.");
            case "remove": return i18n("Then the code Telegram sends is enough to log in to your account.");
            case "email": return i18n("If you forget the password, a code to this address lets you set a new one.");
            case "recover": return i18n("Telegram sent a code to %1. Enter it and choose a new password.", page.code ? page.code.email : "");
            case "login_email": return page.code ? "" : i18n("Telegram sends the codes for logging in to this address.");
            }
            return "";
        }
    }

    SecretField {
        id: oldField
        objectName: "oldPassword"
        visible: page.asksOld
        placeholderText: i18nc("@info:placeholder", "Current password")
        onAccepted: page.mode === "change" ? newFields.field.forceActiveFocus() : page.mode === "email" ? emailField.forceActiveFocus() : page.submit()
    }
    TouchField {
        id: codeField
        objectName: "recoverCode"
        visible: page.mode === "recover"
        placeholderText: i18nc("@label:textbox", "Code")
        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhDigitsOnly
        onAccepted: newFields.field.forceActiveFocus()
    }
    NewPasswordFields {
        id: newFields
        visible: page.asksNew
        onAccepted: page.mode === "set" ? emailField.forceActiveFocus() : page.submit()
    }
    TouchField {
        id: emailField
        objectName: "emailField"
        visible: page.asksEmail
        placeholderText: page.mode === "set" ? i18nc("@info:placeholder", "Recovery e-mail address (recommended)") : i18nc("@info:placeholder", "E-mail address")
        inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase
        onAccepted: page.submit()
    }
    MainButton {
        objectName: "formSubmit"
        visible: !(page.mode === "login_email" && page.code)
        enabled: page.complete && !page.busy
        text: page.mode === "remove" ? i18nc("@action:button", "Remove password") : page.mode === "login_email" ? i18nc("@action:button", "Continue") : i18nc("@action:button", "Save")
        onClicked: page.submit()
    }

    CodeEntry {
        visible: page.mode === "login_email" && page.code !== null
        byEmail: true
        emailResend: true
        code: page.code || ({})
        busy: page.busy
        onSubmitted: text => page.run("login_email_code", { code: text }, () => page.done(undefined, i18n("Address saved")))
        onResend: page.run("login_email_resend", {}, data => page.code = data)
    }
}
