// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// The scheduled messages of a chat, the next one on top: a tap offers to send now, change or delete them.
Kirigami.Page {
    id: page

    property string threadId
    property bool canWhenOnline: false
    property bool ownChat: false
    readonly property bool isScheduledPage: true
    // Message the menu is open for (model row data); its id changes when it is moved.
    property var current: null

    title: ownChat ? i18nc("@title", "Reminders") : i18nc("@title", "Scheduled messages")
    padding: 0

    MessageModel {
        id: messages
        scheduled: true
        thread: page.threadId
    }
    PendingCommand {
        id: command
        property string done
        onSucceeded: if (done) applicationWindow().showConfirmation(done)
    }
    function run(id, done) {
        command.done = done || "";
        command.run(id);
    }

    ListView {
        id: list
        objectName: "scheduledList"
        anchors.fill: parent
        // As in the chat: the model's first row is the last message.
        verticalLayoutDirection: ListView.BottomToTop
        model: messages
        spacing: 0
        clip: true
        currentIndex: -1
        // Few messages stand at the top: the space below them is part of the list, as it is upside down.
        property real space: Kirigami.Units.largeSpacing
        function fit() {
            space = Math.max(Kirigami.Units.largeSpacing, height - (contentHeight - space));
        }
        onContentHeightChanged: Qt.callLater(fit)
        onHeightChanged: Qt.callLater(fit)
        header: Item {
            implicitHeight: list.space
        }
        delegate: MessageDelegate {
            objectName: "scheduledRow"
            maxBubbleWidth: Math.min(list.width * 0.8, Kirigami.Units.gridUnit * 30)
            onTapped: page.menuFor(index)
            onHeld: page.menuFor(index)
            onMediaClicked: attachment => page.menuFor(index)
            onDownloadRequested: attachment => Teleling.downloadAttachment(page.threadId, attachment.message_id, attachment.index)
            onCancelRequested: attachment => Teleling.cancelDownload(page.threadId, attachment.message_id, attachment.index)
        }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: messages.count === 0 && !messages.loading
            icon.name: messages.loadError ? "network-disconnect" : "clock"
            text: messages.loadError ? i18n("Messages could not be loaded") : i18n("Nothing is scheduled")
            explanation: messages.loadError || i18n("Hold the send button in the chat to send something later.")
            helpfulAction: messages.loadError ? retryAction : null
            Kirigami.Action {
                id: retryAction
                icon.name: "view-refresh"
                text: i18nc("@action:button", "Try Again")
                onTriggered: messages.retry()
            }
        }
        QQC2.BusyIndicator {
            anchors.centerIn: parent
            running: messages.loading && messages.count === 0
            visible: running
        }
    }

    footer: Composer {
        id: composer
        objectName: "scheduledComposer"
        visible: editing !== null
        height: visible ? implicitHeight : 0
        threadId: page.threadId
    }

    function menuFor(row) {
        current = messages.get(row);
        properties = {};
        propertiesCommand.run(Teleling.requestProperties(threadId, current.id));
    }
    property var properties: ({})
    PendingCommand {
        id: propertiesCommand
        handlesErrors: true
        onSucceeded: data => {
            page.properties = data;
            menu.open();
        }
        onFailed: menu.open()
    }

    ActionSheet {
        id: menu
        objectName: "scheduledMenu"
        actions: [
            Kirigami.Action {
                icon.name: "document-send"
                text: i18nc("@action", "Send now")
                onTriggered: page.run(Teleling.request("scheduled_send", { thread: page.threadId, ids: page.current.ids }), i18n("Sent"))
            },
            Kirigami.Action {
                visible: page.properties.can_reschedule !== false
                icon.name: "clock"
                text: i18nc("@action", "Change the time…")
                onTriggered: {
                    const s = page.current.scheduled || {};
                    scheduleDialog.openAt(s.when_online ? 0 : s.ts || page.current.ts);
                }
            },
            Kirigami.Action {
                visible: page.canWhenOnline && page.properties.can_reschedule !== false && !(page.current && page.current.scheduled && page.current.scheduled.when_online)
                icon.name: "user-online"
                text: i18nc("@action", "Send when online")
                onTriggered: page.run(Teleling.request("scheduled_move", { thread: page.threadId, id: page.current.id, when_online: true }))
            },
            Kirigami.Action {
                visible: !!page.properties.can_edit
                icon.name: "document-edit"
                text: i18nc("@action", "Edit")
                onTriggered: composer.startEdit(page.current)
            },
            Kirigami.Action {
                visible: !!page.current && (page.current.body || "").length > 0
                icon.name: "edit-copy"
                text: i18nc("@action", "Copy text")
                onTriggered: {
                    Teleling.copyToClipboard(page.current.body);
                    applicationWindow().showConfirmation(i18n("Copied"));
                }
            },
            Kirigami.Action {
                icon.name: "edit-delete"
                icon.color: Kirigami.Theme.negativeTextColor
                text: i18nc("@action", "Delete")
                onTriggered: deleteDialog.open()
            }
        ]
    }
    ScheduleDialog {
        id: scheduleDialog
        objectName: "rescheduleDialog"
        onChosen: ts => page.run(Teleling.request("scheduled_move", { thread: page.threadId, id: page.current.id, send_at: ts }), i18n("Will be sent: %1", Teleling.formatDateTime(ts)))
    }
    ConfirmDialog {
        id: deleteDialog
        objectName: "deleteScheduled"
        title: i18nc("@title:dialog", "Delete the scheduled message?")
        subtitle: i18n("It is not sent.")
        actionText: i18nc("@action:button", "Delete")
        actionIcon: "edit-delete"
        onConfirmed: page.run(Teleling.deleteMessages(page.threadId, page.current.ids, false))
    }
}
