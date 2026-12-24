// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Entering a code from Telegram: where it was sent, the field, and asking for it another way once that is allowed.
ColumnLayout {
    id: root

    // {code_type, code_length, resend_at (ms), next_type, phone} of the core's "auth" or "code" object; for a code by
    // e-mail {email, code_length}.
    property var code: ({})
    property bool byEmail: false
    property bool busy: false
    // Whether asking again is offered for codes by e-mail (they have no waiting time).
    property bool emailResend: false
    property double now: Date.now()
    readonly property int resendIn: Math.max(0, Math.ceil(((code.resend_at || 0) - now) / 1000))
    // The code is made of digits only (not a word or phrase).
    readonly property bool digits: byEmail || !["word", "phrase"].includes(code.code_type)
    property alias field: codeField

    signal submitted(string text)
    signal resend()

    // Empties the field as the code is sent.
    function submit() {
        const text = digits ? codeField.text.replace(/\D/g, "") : codeField.text.trim();
        if (busy || text.length === 0)
            return;
        codeField.clear();
        submitted(text);
    }

    Layout.fillWidth: true
    spacing: Kirigami.Units.largeSpacing
    onCodeChanged: now = Date.now()

    Timer {
        running: root.visible && root.resendIn > 0
        interval: 1000
        repeat: true
        onTriggered: root.now = Date.now()
    }

    QQC2.Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: {
            const number = Teleling.formatPhone(root.code.phone || "");
            if (root.byEmail)
                return root.code.email ? i18n("Telegram sent a code to %1.", root.code.email) : i18n("Telegram sent a code to your e-mail address.");
            switch (root.code.code_type) {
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
    }
    TouchField {
        id: codeField
        objectName: "loginCode"
        implicitHeight: Style.touchTarget * 1.2
        horizontalAlignment: Text.AlignHCenter
        font.pointSize: Kirigami.Theme.defaultFont.pointSize * (root.digits ? 1.8 : 1.2)
        font.letterSpacing: root.digits ? Kirigami.Units.smallSpacing : 0
        Accessible.name: i18nc("@label:textbox", "Code")
        inputMethodHints: Qt.ImhSensitiveData | (root.digits ? Qt.ImhDigitsOnly : Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase)
        // The last digit sends the code.
        onTextEdited: if (root.digits && root.code.code_length > 0 && text.replace(/\D/g, "").length === root.code.code_length) root.submit()
        onAccepted: root.submit()
    }
    MainButton {
        objectName: "codeContinue"
        enabled: codeField.text.trim().length > 0 && !root.busy
        text: i18nc("@action:button", "Continue")
        onClicked: root.submit()
    }
    SideButton {
        objectName: "loginResend"
        visible: root.byEmail ? root.emailResend : !!root.code.next_type
        enabled: root.resendIn === 0 && !root.busy
        readonly property string what: root.byEmail ? i18nc("@action:button", "Send the code again")
            : root.code.next_type === "sms" ? i18nc("@action:button", "Send the code by SMS")
            : ["call", "flash_call", "missed_call"].includes(root.code.next_type) ? i18nc("@action:button", "Call me instead")
            : i18nc("@action:button", "Send the code another way")
        text: root.resendIn > 0 ? i18nc("%1 action, %2 time left", "%1 (%2)", what, Style.formatDuration(root.resendIn * 1000)) : what
        onClicked: root.resend()
    }
}
