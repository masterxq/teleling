// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Moving the account to another phone number: the number, then the code sent to it.
FormPage {
    id: page

    property var code: null

    title: i18nc("@title", "Change number")
    firstField: numberField.field

    function start() {
        if (numberField.complete && !busy)
            run("phone_change", { phone: numberField.e164 }, sent);
    }
    function sent(data) {
        const c = data.code || {};
        code = Object.assign({}, c, { resend_at: c.resend_in > 0 ? Date.now() + c.resend_in * 1000 : 0 });
        Qt.callLater(() => codeEntry.field.forceActiveFocus());
    }

    QQC2.Label {
        visible: page.code === null
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: i18n("Your account, chats and contacts move to the new number. Your current number is %1.", Teleling.formatPhone(Teleling.phoneNumber))
    }
    PhoneNumberField {
        id: numberField
        visible: page.code === null
        onAccepted: page.start()
    }
    MainButton {
        objectName: "formSubmit"
        visible: page.code === null
        enabled: numberField.complete && !page.busy
        text: i18nc("@action:button", "Continue")
        onClicked: page.start()
    }
    CodeEntry {
        id: codeEntry
        visible: page.code !== null
        code: page.code || ({})
        busy: page.busy
        onSubmitted: text => page.run("phone_change_code", { code: text }, () => {
            page.close();
            applicationWindow().showConfirmation(i18n("Number changed"));
        })
        onResend: page.run("phone_change_resend", {}, page.sent)
    }
    SideButton {
        visible: page.code !== null
        enabled: !page.busy
        text: i18nc("@action:button", "Wrong number?")
        onClicked: page.code = null
    }
}
