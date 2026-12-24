// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// The devices logged in to the account: look at them, log them out, link another one.
AccountPage {
    id: page

    readonly property bool isDevicesPage: true
    readonly property var sessions: result.sessions || []
    readonly property var current: sessions.find(s => s.current) || null
    readonly property var others: sessions.filter(s => !s.current)

    title: i18nc("@title", "Devices")
    loadCommand: "sessions_load"

    function appOf(s) {
        return [s.app, s.app_version].filter(t => t).join(" ") || i18n("Unknown app");
    }
    function deviceOf(s) {
        return [s.device, [s.platform, s.system].filter(t => t).join(" ")].filter(t => t).join(", ");
    }
    function iconOf(s) {
        return { phone: "smartphone", tablet: "tablet", desktop: "computer", web: "internet-web-browser" }[s.type] || "computer";
    }
    function end(s) {
        run("session_end", { id: s.id }, () => patch({ sessions: sessions.filter(o => o.id !== s.id) }));
    }

    Connections {
        target: Teleling
        function onCoreEvent(type, payload) {
            if (type === "sessions_changed")
                page.reload();
        }
    }

    component SessionDelegate: FormCard.FormButtonDelegate {
        required property var session
        icon.name: page.iconOf(session)
        text: page.appOf(session)
        description: {
            const lines = [page.deviceOf(session)];
            const last = session.current ? i18nc("a device", "This device") : session.active_ts > 0 ? i18n("Last used: %1", Teleling.formatDateTime(session.active_ts)) : "";
            lines.push([session.location, last].filter(t => t).join(" · "));
            if (session.unconfirmed)
                lines.push(i18n("New: was this you?"));
            else if (session.password_pending)
                lines.push(i18n("Has not entered the password yet"));
            return lines.filter(t => t).join("\n");
        }
        onClicked: {
            sheet.session = session;
            sheet.open();
        }
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.gridUnit
        FormCard.FormButtonDelegate {
            objectName: "linkDevice"
            icon.name: "view-barcode-qr"
            text: i18nc("@action", "Link a device")
            description: i18n("Log in to Telegram on a computer or another phone by scanning its code.")
            onClicked: applicationWindow().openLayer("pages/LinkDevicePage.qml")
        }
    }

    FormCard.FormHeader {
        visible: page.current !== null
        title: i18nc("@title:group", "This device")
    }
    FormCard.FormCard {
        visible: page.current !== null
        SessionDelegate {
            session: page.current || ({})
        }
    }

    FormCard.FormHeader {
        visible: page.others.length > 0
        title: i18nc("@title:group", "Other devices")
    }
    FormCard.FormCard {
        visible: page.others.length > 0
        Repeater {
            model: page.others
            delegate: SessionDelegate {
                required property var modelData
                objectName: "otherSession"
                session: modelData
            }
        }
        FormCard.FormButtonDelegate {
            objectName: "endOthers"
            icon.name: "system-log-out"
            icon.color: Kirigami.Theme.negativeTextColor
            text: i18nc("@action", "Log out all other devices")
            enabled: !page.busy
            onClicked: othersDialog.open()
        }
    }
    FormCard.FormSectionText {
        visible: page.loaded && page.others.length === 0
        text: i18n("No other device is logged in to your account.")
    }

    FormCard.FormHeader {
        visible: page.loaded
        title: i18nc("@title:group", "Unused devices")
    }
    FormCard.FormCard {
        visible: page.loaded
        DaysComboBox {
            text: i18nc("@label:listbox", "Log out automatically after")
            days: page.result.ttl_days || 0
            choices: [7, 30, 91, 182, 365]
            enabled: !page.busy
            onChosen: days => page.run("sessions_ttl_set", { days: days }, () => page.patch({ ttl_days: days }))
        }
    }
    Item { implicitHeight: Kirigami.Units.gridUnit }

    Kirigami.PromptDialog {
        id: sheet
        objectName: "sessionDialog"
        property var session: ({})
        title: page.appOf(session)
        subtitle: [page.deviceOf(session),
            session.official === false ? i18n("Not an official Telegram app") : "",
            session.location ? i18n("Place, from the address: %1", session.location) : "",
            session.ip ? i18n("Address: %1", session.ip) : "",
            session.login_ts > 0 ? i18n("Logged in: %1", Teleling.formatDateTime(session.login_ts)) : "",
            session.active_ts > 0 && !session.current ? i18n("Last used: %1", Teleling.formatDateTime(session.active_ts)) : ""].filter(t => t).join("\n")
        standardButtons: Kirigami.Dialog.Close
        customFooterActions: [
            Kirigami.Action {
                visible: !!sheet.session.unconfirmed
                icon.name: "dialog-ok"
                text: i18nc("@action:button", "This was me")
                onTriggered: {
                    sheet.close();
                    page.run("session_confirm", { id: sheet.session.id }, () => page.reload());
                }
            },
            Kirigami.Action {
                visible: !sheet.session.current
                icon.name: "system-log-out"
                text: i18nc("@action:button another device", "Log out device")
                onTriggered: {
                    sheet.close();
                    page.end(sheet.session);
                }
            }
        ]
    }
    ConfirmDialog {
        id: othersDialog
        objectName: "endOthersDialog"
        title: i18nc("@title:dialog", "Log out all other devices?")
        subtitle: i18n("Only this device stays logged in. The others need a new code to log in again.")
        actionText: i18nc("@action:button", "Log out all")
        actionIcon: "system-log-out"
        onConfirmed: page.run("sessions_end_others", {}, () => page.reload())
    }
}
