// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Not logged in: what this is, and the ways to log in.
Kirigami.ScrollablePage {
    id: page

    title: i18nc("@title", "Welcome")
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None

    function previewStep(state, arg) {
        if (state === "welcome")
            return true;
        const p = applicationWindow().pushPage("pages/LoginPage.qml");
        return p.previewStep(arg);
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Image {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Kirigami.Units.gridUnit * 3
            source: "qrc:/qt/qml/org/teleling/ui/images/teleling.svg"
            sourceSize.width: Kirigami.Units.gridUnit * 6
            sourceSize.height: Kirigami.Units.gridUnit * 6
        }
        Kirigami.Heading {
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.largeSpacing
            horizontalAlignment: Text.AlignHCenter
            text: i18nc("@title", "Teleling")
            level: 1
        }
        QQC2.Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: i18n("Your Telegram chats, made for Linux phones.")
        }
        Kirigami.InlineMessage {
            objectName: "sessionEnded"
            Layout.fillWidth: true
            Layout.maximumWidth: Kirigami.Units.gridUnit * 22
            Layout.alignment: Qt.AlignHCenter
            visible: ["session_ended", "deleted"].includes(Teleling.accountReason)
            type: Teleling.accountReason === "deleted" ? Kirigami.MessageType.Information : Kirigami.MessageType.Warning
            text: Teleling.accountReason === "deleted" ? i18n("Your Telegram account was deleted.")
                : i18n("This device was logged out from another one, or Telegram ended the session. Your chats are still on Telegram's servers; log in to see them again.")
        }

        QQC2.Button {
            objectName: "loginPhone"
            Layout.fillWidth: true
            Layout.maximumWidth: Kirigami.Units.gridUnit * 22
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Kirigami.Units.gridUnit
            implicitHeight: Style.touchTarget
            icon.name: "phone"
            text: i18nc("@action:button", "Log in with a phone number")
            highlighted: true
            onClicked: applicationWindow().pushPage("pages/LoginPage.qml")
        }
        QQC2.Button {
            objectName: "loginQr"
            Layout.fillWidth: true
            Layout.maximumWidth: Kirigami.Units.gridUnit * 22
            Layout.alignment: Qt.AlignHCenter
            implicitHeight: Style.touchTarget
            icon.name: "view-barcode-qr"
            text: i18nc("@action:button", "Log in with a QR code")
            onClicked: applicationWindow().pushPage("pages/LoginPage.qml", { way: "qr" })
        }

        QQC2.Label {
            Layout.fillWidth: true
            Layout.maximumWidth: Kirigami.Units.gridUnit * 22
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Kirigami.Units.gridUnit
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            font.pointSize: Style.smallPt
            color: Kirigami.Theme.disabledTextColor
            text: i18n("Teleling is an unofficial app. It uses the Telegram API and is not affiliated with Telegram.")
        }
    }
}
