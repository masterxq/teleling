// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// How to send: without a sound for the others, or later (a long press on a send button).
Item {
    id: root

    property bool canWhenOnline: false
    property bool ownChat: false

    // options: {silent}, {send_at} or {when_online}, as in the command "send"
    signal chosen(var options)

    function open() {
        sheet.open();
    }
    function openSchedule() {
        scheduleDialog.load().openAt(0);
    }
    function close() {
        sheet.close();
        scheduleDialog.close();
    }
    // Tells the time once something was scheduled: the chat does not show it.
    function confirm(options) {
        const win = applicationWindow();
        if (options.when_online)
            win.showConfirmation(i18n("Will be sent when the person is online"));
        else if (options.send_at > 0)
            win.showConfirmation(i18n("Will be sent: %1", Teleling.formatDateTime(options.send_at)));
    }

    visible: false

    LazyPopup {
        id: sheet
        objectName: "sendMenu"
        sourceComponent: ActionSheet {
            actions: [
                Kirigami.Action {
                    objectName: "sendSilent"
                    icon.name: "notifications-disabled"
                    text: i18nc("@action", "Send without sound")
                    onTriggered: root.chosen({ silent: true })
                },
                Kirigami.Action {
                    objectName: "sendLater"
                    icon.name: "clock"
                    text: root.ownChat ? i18nc("@action", "Set a reminder…") : i18nc("@action", "Send later…")
                    onTriggered: root.openSchedule()
                },
                Kirigami.Action {
                    objectName: "sendWhenOnline"
                    visible: root.canWhenOnline
                    icon.name: "user-online"
                    text: i18nc("@action", "Send when online")
                    onTriggered: root.chosen({ when_online: true })
                }
            ]
        }
    }
    LazyPopup {
        id: scheduleDialog
        objectName: "scheduleDialog"
        sourceComponent: ScheduleDialog {
            onChosen: ts => root.chosen({ send_at: ts })
        }
    }
}
