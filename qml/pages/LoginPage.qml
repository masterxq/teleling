// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.prison as Prison
import org.teleling.models
import org.teleling.ui

// Logging in, one step at a time as the core asks for them (Teleling.auth): phone number or QR code, code, e-mail
// address, password of the two-step verification, name of a new account.
Kirigami.ScrollablePage {
    id: page

    // How it begins: with the phone number, unless a code or another answer is already waited for; with the QR code; or
    // where the login was, whatever that is ("resume").
    property string way: "phone"
    readonly property var auth: Teleling.auth
    // The page chosen by the user while the core is not there yet: leaving the QR code takes it some seconds.
    property string wanted
    readonly property string step: wanted || Teleling.authStep || "phone"
    property string problem
    // Password step: the ways out for somebody who does not know it.
    property bool forgotten: false
    readonly property bool recovering: step === "password" && !!auth.recovery_sent && !forgotten
    readonly property bool appOnly: step === "code" && auth.code_type === "app" && !auth.next_type
    readonly property bool busy: command.busy
    // Preview tool: what to answer the coming steps with.
    property var previewAnswers: ({})

    title: i18nc("@title", "Log in")

    Component.onCompleted: {
        if (way === "qr")
            askQr();
        else if (!Teleling.authStep || (Teleling.authStep === "qr" && way === "phone"))
            askNumber();
    }
    function askQr() {
        way = "qr";
        // Already there; or leaving since an earlier choice, then it is asked for again below.
        if (Teleling.authStep === "qr") {
            wanted = "";
            return;
        }
        wanted = "qr";
        run(Teleling.authQr());
    }
    function askNumber() {
        way = "phone";
        wanted = "phone";
        run(Teleling.authStart());
    }
    Connections {
        target: Teleling
        property string last
        Component.onCompleted: last = Teleling.authStep
        function onAuthChanged() {
            const now = Teleling.authStep;
            if (now === last)
                return;
            const left = last === "qr" && now === "phone";
            last = now;
            if (left && page.way === "qr")
                page.askQr();
            else if (now)
                page.wanted = "";
        }
    }
    onStepChanged: {
        problem = "";
        forgotten = false;
        codeEntry.field.clear();
        passwordField.clear();
        recoverCode.clear();
        recoverPassword.take();
        Qt.callLater(focusField);
        Qt.callLater(previewAnswer);
    }
    onRecoveringChanged: Qt.callLater(focusField)
    QQC2.StackView.onActivated: focusField()

    function focusField() {
        const field = { phone: numberField.field, code: codeEntry.field, email_code: codeEntry.field, email: emailField,
                        password: recovering ? recoverCode : passwordField, register: firstField }[step];
        if (field && page.isCurrentPage)
            field.forceActiveFocus();
    }
    function run(id) {
        problem = "";
        command.run(id);
    }
    function submitPhone() {
        if (!busy && numberField.complete)
            run(Teleling.authPhone(numberField.e164));
    }
    function submitEmail() {
        if (!busy && emailField.text.includes("@"))
            run(Teleling.authEmail(emailField.text.trim()));
    }
    function submitPassword() {
        if (!busy && passwordField.text.length > 0)
            run(Teleling.authPassword(passwordField.take()));
    }
    function submitRecovery() {
        if (busy || recoverCode.text.trim().length === 0 || !recoverPassword.complete)
            return;
        const text = recoverCode.text.trim();
        recoverCode.clear();
        run(Teleling.authRecoverCode(text, recoverPassword.take(), recoverPassword.hint));
    }
    readonly property bool nameComplete: firstField.text.trim().length > 0 && (!ageBox.visible || ageBox.checked)
    function submitName() {
        if (!busy && nameComplete)
            run(Teleling.authRegister(firstField.text.trim(), lastField.text.trim(), silentBox.checked));
    }

    // Preview tool: goes to a step of the demo's login (its phone numbers choose what is asked for).
    function previewStep(arg) {
        const number = { code: "0151 23456780", wrongcode: "0151 23456780", password: "0151 23456782", forgot: "0151 23456782", register: "0151 23456783",
                         email: "0151 23456784", apponly: "0151 23456787", phone: "" }[arg];
        if (arg === "qr") {
            askQr();
            return true;
        }
        if (number === undefined)
            return false;
        numberField.text = number;
        previewAnswers = { password: { code: "12345" }, forgot: { code: "12345", forgot: true }, register: { code: "12345" }, wrongcode: { code: "00000" } }[arg] || {};
        submitPhone();
        return true;
    }
    onBusyChanged: Qt.callLater(previewAnswer)
    function previewAnswer() {
        if (busy)
            return;
        if (step === "password" && previewAnswers.forgot) {
            previewAnswers = {};
            forgotten = true;
        } else if (step === "code" && previewAnswers.code) {
            codeEntry.field.text = previewAnswers.code;
            previewAnswers = previewAnswers.forgot ? { forgot: true } : {};
            codeEntry.submit();
        }
    }

    PendingCommand {
        id: command
        handlesErrors: true
        onFailed: (error, text) => {
            // Sending a number leaves the QR code as well.
            if (page.wanted === "qr")
                page.wanted = "";
            page.flickable.contentY = 0;
            page.problem = text.charAt(0).toUpperCase() + text.slice(1) + (/[.!?]$/.test(text) ? "" : ".");
        }
    }

    component Step: ColumnLayout {
        required property var steps
        property string heading
        property string explanation
        visible: steps.includes(page.step)
        Layout.fillWidth: true
        Layout.maximumWidth: Kirigami.Units.gridUnit * 24
        Layout.alignment: Qt.AlignHCenter
        spacing: Kirigami.Units.largeSpacing
        Kirigami.Heading {
            Layout.fillWidth: true
            level: 2
            wrapMode: Text.Wrap
            text: parent.heading
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: text.length > 0
            wrapMode: Text.Wrap
            text: parent.explanation
        }
    }
    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            objectName: "loginProblem"
            Layout.fillWidth: true
            visible: page.problem.length > 0
            type: Kirigami.MessageType.Error
            text: page.problem
        }

        // ---- phone number
        Step {
            steps: ["phone"]
            heading: i18n("Your phone number")
            explanation: i18n("Telegram sends you a code. If you are already logged in somewhere, it arrives there, in the chat “Telegram” of the app.")
            PhoneNumberField {
                id: numberField
                onAccepted: page.submitPhone()
            }
            MainButton {
                objectName: "loginContinue"
                enabled: numberField.complete && !page.busy
                text: i18nc("@action:button", "Continue")
                onClicked: page.submitPhone()
            }
            SideButton {
                icon.name: "view-barcode-qr"
                enabled: !page.busy
                text: i18nc("@action:button", "Log in with a QR code")
                onClicked: page.askQr()
            }
        }

        // ---- QR code
        Step {
            steps: ["qr"]
            heading: i18n("Scan with your other device")
            explanation: i18n("Open Telegram on a phone where you are already logged in, go to Settings, Devices, and scan this code there.")
            Rectangle {
                objectName: "loginQrCode"
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: Kirigami.Units.largeSpacing
                implicitWidth: Kirigami.Units.gridUnit * 15
                implicitHeight: implicitWidth
                radius: Kirigami.Units.largeSpacing
                // Readers need dark on light, also in a dark theme.
                color: "white"
                Prison.Barcode {
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.gridUnit
                    barcodeType: Prison.Barcode.QRCode
                    content: page.step === "qr" ? page.auth.url || "" : ""
                }
                QQC2.BusyIndicator {
                    anchors.centerIn: parent
                    running: page.step === "qr" && !page.auth.url
                    visible: running
                }
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: i18n("Only a device with a camera can scan it. Without one, use the phone number: the code then arrives as a message in your Telegram app, also on a computer.")
            }
            MainButton {
                objectName: "loginUsePhone"
                icon.name: "phone"
                text: i18nc("@action:button", "Use the phone number instead")
                onClicked: page.askNumber()
            }
        }

        // ---- code
        Step {
            steps: ["code", "email_code"]
            heading: i18n("Enter the code")
            CodeEntry {
                id: codeEntry
                code: page.auth
                byEmail: page.step === "email_code"
                busy: page.busy
                onSubmitted: text => page.run(Teleling.authCode(text))
                onResend: page.run(Teleling.authResend())
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: page.step === "email_code" && page.auth.email_reset === "pending"
                wrapMode: Text.Wrap
                font.pointSize: Style.smallPt
                color: Kirigami.Theme.disabledTextColor
                text: page.auth.email_reset_in > 0
                      ? i18n("The address is removed in %1. Then Telegram sends the codes by SMS again.", Teleling.formatSpan(page.auth.email_reset_in))
                      : i18n("The address is being removed. Then Telegram sends the codes by SMS again.")
            }
            SideButton {
                objectName: "loginEmailReset"
                visible: page.step === "email_code" && !!page.auth.email_reset
                enabled: !page.busy
                text: page.auth.email_reset === "pending" ? i18nc("@action:button", "Check again") : i18nc("@action:button", "I cannot read this address")
                onClicked: page.auth.email_reset === "pending" ? page.run(Teleling.authEmailReset()) : emailResetDialog.open()
            }
            // The code went to another Telegram app and there is no other way to get one.
            QQC2.Label {
                objectName: "loginAppOnly"
                Layout.fillWidth: true
                visible: page.appOnly
                wrapMode: Text.Wrap
                text: i18n("No other device with Telegram? Telegram does not send an SMS to Teleling. Log in to the official app first, and then here.")
            }
            SideButton {
                objectName: "loginCodeQr"
                visible: page.appOnly
                enabled: !page.busy
                icon.name: "view-barcode-qr"
                text: i18nc("@action:button", "Log in with a QR code")
                onClicked: page.askQr()
            }
            SideButton {
                objectName: "loginOtherNumber"
                enabled: !page.busy
                text: page.appOnly ? i18nc("@action:button", "Another number") : i18nc("@action:button", "Wrong number?")
                onClicked: page.askNumber()
            }
        }

        // ---- e-mail address
        Step {
            steps: ["email"]
            heading: i18n("Your e-mail address")
            explanation: i18n("Telegram asks for an e-mail address for this account. It receives the codes for logging in.")
            TouchField {
                id: emailField
                objectName: "loginEmail"
                placeholderText: i18nc("@info:placeholder", "E-mail address")
                inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase
                onAccepted: page.submitEmail()
            }
            MainButton {
                enabled: emailField.text.includes("@") && !page.busy
                text: i18nc("@action:button", "Continue")
                onClicked: page.submitEmail()
            }
        }

        // ---- password of the two-step verification
        Step {
            steps: ["password"]
            visible: page.step === "password" && !page.forgotten && !page.recovering
            heading: i18n("Enter your password")
            explanation: i18n("This account is protected by an additional password (two-step verification).")
                         + (page.auth.hint ? "\n" + i18n("Hint: %1", page.auth.hint) : "")
            SecretField {
                id: passwordField
                objectName: "loginPassword"
                placeholderText: i18nc("@info:placeholder", "Password")
                onAccepted: page.submitPassword()
            }
            MainButton {
                objectName: "loginSubmitPassword"
                enabled: passwordField.text.length > 0 && !page.busy
                text: i18nc("@action:button", "Log in")
                onClicked: page.submitPassword()
            }
            SideButton {
                objectName: "loginForgot"
                enabled: !page.busy
                text: i18nc("@action:button", "Forgot the password?")
                onClicked: page.forgotten = true
            }
        }
        Step {
            steps: ["password"]
            visible: page.step === "password" && page.forgotten
            heading: i18n("Forgot the password?")
            explanation: page.auth.has_recovery
                         ? i18n("Telegram can send a code to your recovery e-mail address, with which you choose a new password.")
                         : i18n("There is no recovery e-mail address. If you are still logged in on another device, reset the password there, in the settings for two-step verification.")
            MainButton {
                objectName: "loginRecover"
                visible: !!page.auth.has_recovery
                enabled: !page.busy
                icon.name: "mail-message"
                text: page.auth.email ? i18nc("@action:button", "Send a code to %1", page.auth.email) : i18nc("@action:button", "Send a code by e-mail")
                onClicked: {
                    page.forgotten = false;
                    page.run(Teleling.authRecover());
                }
            }
            SideButton {
                text: i18nc("@action:button", "Back to the password")
                onClicked: page.forgotten = false
            }
            QQC2.Label {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.gridUnit
                wrapMode: Text.Wrap
                font.pointSize: Style.smallPt
                color: Kirigami.Theme.disabledTextColor
                text: i18n("If nothing else works, you can delete the account and start again with the same number. All chats, messages and contacts on Telegram are lost.")
            }
            SideButton {
                objectName: "loginDeleteAccount"
                enabled: !page.busy
                icon.name: "edit-delete"
                icon.color: Kirigami.Theme.negativeTextColor
                text: i18nc("@action:button", "Delete the account…")
                onClicked: deleteDialog.open()
            }
        }
        Step {
            steps: ["password"]
            visible: page.recovering
            heading: i18n("Choose a new password")
            explanation: page.auth.email ? i18n("Telegram sent a code to %1.", page.auth.email) : i18n("Telegram sent a code to your e-mail address.")
            TouchField {
                id: recoverCode
                objectName: "recoverCode"
                placeholderText: i18nc("@label:textbox", "Code")
                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhDigitsOnly
                onAccepted: recoverPassword.field.forceActiveFocus()
            }
            NewPasswordFields {
                id: recoverPassword
                onAccepted: page.submitRecovery()
            }
            MainButton {
                objectName: "recoverSubmit"
                enabled: recoverCode.text.trim().length > 0 && recoverPassword.complete && !page.busy
                text: i18nc("@action:button", "Log in")
                onClicked: page.submitRecovery()
            }
            SideButton {
                enabled: !page.busy
                text: i18nc("@action:button", "No code arrived?")
                onClicked: page.forgotten = true
            }
        }

        // ---- new account
        Step {
            steps: ["register"]
            heading: i18n("Your name")
            explanation: i18n("There is no Telegram account with this number yet. Enter your name to create one.")
            TouchField {
                id: firstField
                objectName: "loginFirstName"
                placeholderText: i18nc("@info:placeholder", "First name (required)")
                maximumLength: 64
                onAccepted: lastField.forceActiveFocus()
            }
            TouchField {
                id: lastField
                objectName: "loginLastName"
                placeholderText: i18nc("@info:placeholder", "Last name (optional)")
                maximumLength: 64
                onAccepted: page.submitName()
            }
            TouchCheckBox {
                id: silentBox
                objectName: "loginSilent"
                text: i18nc("@option:check", "Do not tell my contacts that I am on Telegram")
            }
            TouchCheckBox {
                id: ageBox
                objectName: "loginAge"
                visible: page.auth.min_age > 0
                text: i18ncp("@option:check", "I am at least %1 year old", "I am at least %1 years old", page.auth.min_age || 0)
            }
            QQC2.Label {
                objectName: "loginTerms"
                Layout.fillWidth: true
                visible: text.length > 0
                wrapMode: Text.Wrap
                font.pointSize: Style.smallPt
                textFormat: Text.StyledText
                text: page.auth.terms ? i18n("By creating the account you agree to Telegram's terms of service:") + "<br>" + Style.richText(page.auth.terms, [], page.auth.terms_styles || [], true) : ""
                onLinkActivated: link => Teleling.openExternally(link)
            }
            MainButton {
                objectName: "loginRegister"
                enabled: page.nameComplete && !page.busy
                text: i18nc("@action:button", "Create account")
                onClicked: page.submitName()
            }
        }

        // ---- a step that cannot be done here
        Step {
            steps: ["unsupported"]
            heading: i18n("Logging in is not possible here")
            explanation: page.auth.reason === "premium_required"
                         ? i18n("Telegram asks for a paid subscription before it sends a code to this number. Log in with an official Telegram app first, then use the QR code here.")
                         : i18n("Telegram asks for something that Teleling does not support. Log in with an official Telegram app first, then use the QR code here.")
            MainButton {
                icon.name: "view-barcode-qr"
                enabled: !page.busy
                text: i18nc("@action:button", "Log in with a QR code")
                onClicked: page.askQr()
            }
            SideButton {
                visible: !!page.auth.support_email
                icon.name: "mail-message"
                text: i18nc("@action:button", "Write to %1", page.auth.support_email || "")
                onClicked: Teleling.openExternally("mailto:" + page.auth.support_email)
            }
            SideButton {
                text: i18nc("@action:button", "Use another number")
                onClicked: page.askNumber()
            }
        }

        QQC2.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: page.busy || page.step === "ready"
            running: visible
        }
    }

    ConfirmDialog {
        id: emailResetDialog
        objectName: "emailResetDialog"
        title: i18nc("@title:dialog", "Remove the login e-mail address?")
        subtitle: page.auth.email_reset_in > 0
                  ? i18n("After %1, Telegram sends the codes by SMS again. You are told on your other devices and can stop it there.", Teleling.formatSpan(page.auth.email_reset_in))
                  : i18n("Then Telegram sends the codes by SMS again.")
        actionText: i18nc("@action:button", "Remove address")
        actionIcon: "edit-delete"
        onConfirmed: page.run(Teleling.authEmailReset())
    }
    DeleteAccountDialog {
        id: deleteDialog
        onConfirmed: page.run(Teleling.authDeleteAccount())
    }
}
