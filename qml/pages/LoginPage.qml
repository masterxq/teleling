// SPDX-License-Identifier: AGPL-3.0-or-later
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

    // Start with the QR code instead of the phone number.
    property bool qr: false
    readonly property var auth: Teleling.auth
    readonly property string step: Teleling.authStep || "phone"
    property string problem
    property double now: Date.now()
    readonly property int resendIn: Math.max(0, Math.ceil(((auth.resend_at || 0) - now) / 1000))
    // The code is made of digits only (not a word or phrase).
    readonly property bool digits: step === "email_code" || !["word", "phrase"].includes(auth.code_type)
    readonly property bool busy: command.busy
    // Preview tool: what to answer the coming steps with.
    property var previewAnswers: ({})

    title: i18nc("@title", "Log in")

    Component.onCompleted: {
        if (qr)
            run(Teleling.authQr());
        else if (!Teleling.authStep)
            run(Teleling.authStart());
    }
    onStepChanged: {
        problem = "";
        codeField.text = "";
        passwordField.text = "";
        Qt.callLater(focusField);
        Qt.callLater(previewAnswer);
    }
    QQC2.StackView.onActivated: focusField()

    function focusField() {
        const field = { phone: numberField, code: codeField, email_code: codeField, email: emailField, password: passwordField, register: firstField }[step];
        if (field && page.isCurrentPage)
            field.forceActiveFocus();
    }
    function run(id) {
        problem = "";
        command.run(id);
    }
    function submitPhone() {
        if (!busy && numberField.text.replace(/\D/g, "").length > 3)
            run(Teleling.authPhone(Teleling.toE164(countryBox.currentValue, numberField.text)));
    }
    function submitCode() {
        const text = digits ? codeField.text.replace(/\D/g, "") : codeField.text.trim();
        if (!busy && text.length > 0)
            run(Teleling.authCode(text));
    }
    function submitEmail() {
        if (!busy && emailField.text.includes("@"))
            run(Teleling.authEmail(emailField.text.trim()));
    }
    function submitPassword() {
        if (!busy && passwordField.text.length > 0)
            run(Teleling.authPassword(passwordField.text));
    }
    function submitName() {
        if (!busy && firstField.text.trim().length > 0)
            run(Teleling.authRegister(firstField.text.trim(), lastField.text.trim()));
    }

    // Preview tool: goes to a step of the demo's login (its phone numbers choose what is asked for).
    function previewStep(arg) {
        const number = { code: "0151 23456780", wrongcode: "0151 23456780", password: "0151 23456782", register: "0151 23456783",
                         email: "0151 23456784", phone: "" }[arg];
        if (arg === "qr") {
            run(Teleling.authQr());
            return true;
        }
        if (number === undefined)
            return false;
        numberField.text = number;
        previewAnswers = { password: { code: "12345" }, register: { code: "12345" }, wrongcode: { code: "00000" } }[arg] || {};
        submitPhone();
        return true;
    }
    onBusyChanged: Qt.callLater(previewAnswer)
    function previewAnswer() {
        if (busy || step !== "code" || !previewAnswers.code)
            return;
        codeField.text = previewAnswers.code;
        previewAnswers = {};
        submitCode();
    }

    PendingCommand {
        id: command
        handlesErrors: true
        onFailed: (error, text) => {
            page.problem = text.charAt(0).toUpperCase() + text.slice(1) + (/[.!?]$/.test(text) ? "" : ".");
            if (error.startsWith("wrong_code"))
                codeField.text = "";
            else if (error.startsWith("wrong_password"))
                passwordField.selectAll();
        }
    }

    Timer {
        running: page.resendIn > 0
        interval: 1000
        repeat: true
        onTriggered: page.now = Date.now()
    }
    onAuthChanged: now = Date.now()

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
    component Field: QQC2.TextField {
        Layout.fillWidth: true
        implicitHeight: Style.touchTarget
    }
    component MainButton: QQC2.Button {
        Layout.fillWidth: true
        implicitHeight: Style.touchTarget
        highlighted: true
    }
    component SideButton: QQC2.Button {
        Layout.fillWidth: true
        implicitHeight: Style.touchTarget
        flat: true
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
            explanation: i18n("Telegram sends a code to this number, or to a device where you are already logged in.")
            RowLayout {
                Layout.fillWidth: true
                QQC2.ComboBox {
                    id: countryBox
                    implicitHeight: Style.touchTarget
                    model: Teleling.countryCodes()
                    textRole: "name"
                    valueRole: "code"
                    displayText: currentValue
                    Component.onCompleted: currentIndex = Math.max(0, indexOfValue(Teleling.defaultCountryCode()))
                    delegate: QQC2.ItemDelegate {
                        required property var modelData
                        required property int index
                        width: ListView.view ? ListView.view.width : implicitWidth
                        text: modelData.name + "  " + modelData.code
                        highlighted: countryBox.highlightedIndex === index
                    }
                }
                Field {
                    id: numberField
                    objectName: "loginNumber"
                    placeholderText: i18nc("@info:placeholder", "Phone number")
                    inputMethodHints: Qt.ImhDialableCharactersOnly
                    onAccepted: page.submitPhone()
                }
            }
            MainButton {
                objectName: "loginContinue"
                enabled: numberField.text.replace(/\D/g, "").length > 3 && !page.busy
                text: i18nc("@action:button", "Continue")
                onClicked: page.submitPhone()
            }
            SideButton {
                icon.name: "view-barcode-qr"
                enabled: !page.busy
                text: i18nc("@action:button", "Log in with a QR code")
                onClicked: page.run(Teleling.authQr())
            }
        }

        // ---- QR code
        Step {
            steps: ["qr"]
            heading: i18n("Scan with your other device")
            explanation: i18n("Open Telegram on a device where you are logged in, go to Settings, Devices, and scan this code there.")
            Rectangle {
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
            SideButton {
                icon.name: "phone"
                text: i18nc("@action:button", "Use the phone number instead")
                onClicked: page.run(Teleling.authStart())
            }
        }

        // ---- code
        Step {
            steps: ["code", "email_code"]
            heading: i18n("Enter the code")
            explanation: {
                const number = Teleling.formatPhone(page.auth.phone || "");
                if (page.step === "email_code")
                    return i18n("Telegram sent a code to your e-mail address.");
                switch (page.auth.code_type) {
                case "app": return i18n("Telegram sent the code as a message to the devices where you are already logged in with %1.", number);
                case "sms": return i18n("Telegram sent the code by SMS to %1.", number);
                case "call": return i18n("Telegram is calling %1. A voice reads the code to you.", number);
                case "flash_call": return i18n("Telegram is calling %1. The code is the number of the caller.", number);
                case "missed_call": return i18n("Telegram is calling %1 briefly. The code is the last digits of the caller's number.", number);
                case "fragment": return i18n("The code for %1 is on fragment.com, in the account that owns the number.", number);
                case "word": return i18n("Telegram sent an SMS to %1. Enter the word from it.", number);
                case "phrase": return i18n("Telegram sent an SMS to %1. Enter the phrase from it.", number);
                }
                return i18n("Telegram sent a code for %1.", number);
            }
            Field {
                id: codeField
                objectName: "loginCode"
                implicitHeight: Style.touchTarget * 1.2
                horizontalAlignment: Text.AlignHCenter
                font.pointSize: Kirigami.Theme.defaultFont.pointSize * (page.digits ? 1.8 : 1.2)
                font.letterSpacing: page.digits ? Kirigami.Units.smallSpacing : 0
                Accessible.name: i18nc("@label:textbox", "Code")
                inputMethodHints: page.digits ? Qt.ImhDigitsOnly : Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                // The last digit sends the code.
                onTextEdited: if (page.digits && page.auth.code_length > 0 && text.replace(/\D/g, "").length === page.auth.code_length) page.submitCode()
                onAccepted: page.submitCode()
            }
            MainButton {
                enabled: codeField.text.trim().length > 0 && !page.busy
                text: i18nc("@action:button", "Continue")
                onClicked: page.submitCode()
            }
            SideButton {
                objectName: "loginResend"
                visible: !!page.auth.next_type
                enabled: page.resendIn === 0 && !page.busy
                readonly property string what: page.auth.next_type === "sms" ? i18nc("@action:button", "Send the code by SMS")
                    : ["call", "flash_call", "missed_call"].includes(page.auth.next_type) ? i18nc("@action:button", "Call me instead")
                    : i18nc("@action:button", "Send the code another way")
                text: page.resendIn > 0 ? i18nc("%1 action, %2 time left", "%1 (%2)", what, Style.formatDuration(page.resendIn * 1000)) : what
                onClicked: page.run(Teleling.authResend())
            }
            SideButton {
                text: i18nc("@action:button", "Wrong number?")
                onClicked: page.run(Teleling.authStart())
            }
        }

        // ---- e-mail address
        Step {
            steps: ["email"]
            heading: i18n("Your e-mail address")
            explanation: i18n("Telegram asks for an e-mail address for this account. It receives the codes for logging in.")
            Field {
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
            heading: i18n("Enter your password")
            explanation: i18n("This account is protected by an additional password (two-step verification).")
                         + (page.auth.hint ? "\n" + i18n("Hint: %1", page.auth.hint) : "")
            Kirigami.PasswordField {
                id: passwordField
                objectName: "loginPassword"
                Layout.fillWidth: true
                implicitHeight: Style.touchTarget
                onAccepted: page.submitPassword()
            }
            MainButton {
                enabled: passwordField.text.length > 0 && !page.busy
                text: i18nc("@action:button", "Log in")
                onClicked: page.submitPassword()
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pointSize: Style.smallPt
                color: Kirigami.Theme.disabledTextColor
                text: page.auth.has_recovery ? i18n("Forgot it? You can reset it with your recovery e-mail address in an official Telegram app.")
                                             : i18n("Forgot it? It can only be reset in an official Telegram app.")
            }
        }

        // ---- new account
        Step {
            steps: ["register"]
            heading: i18n("Your name")
            explanation: i18n("There is no Telegram account with this number yet. Enter your name to create one.")
            Field {
                id: firstField
                objectName: "loginFirstName"
                placeholderText: i18nc("@info:placeholder", "First name (required)")
                maximumLength: 64
                onAccepted: lastField.forceActiveFocus()
            }
            Field {
                id: lastField
                placeholderText: i18nc("@info:placeholder", "Last name (optional)")
                maximumLength: 64
                onAccepted: page.submitName()
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: text.length > 0
                wrapMode: Text.Wrap
                font.pointSize: Style.smallPt
                color: Kirigami.Theme.disabledTextColor
                textFormat: Text.StyledText
                text: page.auth.terms ? i18n("By creating the account you agree to Telegram's terms of service:") + "<br>" + Style.linkify(page.auth.terms) : ""
                onLinkActivated: link => Teleling.openExternally(link)
            }
            MainButton {
                enabled: firstField.text.trim().length > 0 && !page.busy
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
                onClicked: page.run(Teleling.authQr())
            }
            SideButton {
                text: i18nc("@action:button", "Use another number")
                onClicked: page.run(Teleling.authStart())
            }
        }

        QQC2.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: page.busy || page.step === "ready"
            running: visible
        }
    }
}
