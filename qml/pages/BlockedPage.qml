// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// The blocked people, in steps of 50.
Kirigami.ScrollablePage {
    id: page

    property var entries: []
    property int total: 0
    property bool loaded: false
    property string problem

    title: i18nc("@title", "Blocked people")

    function load(offset) {
        if (!loadCommand.busy) {
            loadCommand.offset = offset;
            loadCommand.run(Teleling.account("blocked_load", { offset: offset, limit: 50 }));
        }
    }
    Component.onCompleted: load(0)

    PendingCommand {
        id: loadCommand
        property int offset: 0
        handlesErrors: true
        onSucceeded: data => {
            page.entries = (offset === 0 ? [] : page.entries).concat(data.entries || []);
            page.total = (data.entries || []).length > 0 ? data.total || 0 : page.entries.length;
            page.loaded = true;
            page.problem = "";
        }
        onFailed: (error, text) => page.problem = text
    }
    PendingCommand {
        id: unblockCommand
        property string user
        onSucceeded: {
            page.entries = page.entries.filter(e => (e.user || e.thread) !== user);
            page.total = Math.max(0, page.total - 1);
        }
    }

    Connections {
        target: Teleling
        function onConnectionChanged() {
            if (!page.loaded && Teleling.connectionState === "online")
                page.load(0);
        }
    }

    footer: BusyBar {
        running: loadCommand.busy || unblockCommand.busy
    }

    ListView {
        id: list
        objectName: "blockedList"
        currentIndex: -1
        model: page.entries
        onAtYEndChanged: if (atYEnd && page.loaded && page.entries.length < page.total) page.load(page.entries.length)
        delegate: ContactDelegate {
            required property var modelData
            objectName: "blockedRow"
            avatarKey: modelData.user || modelData.thread || ""
            avatarKind: modelData.user ? "contact" : "channel"
            avatarPath: modelData.avatar || ""
            name: modelData.user ? Teleling.contactName(modelData.user, modelData.name) : modelData.name
            enabled: !unblockCommand.busy
            onClicked: {
                unblockDialog.entry = modelData;
                unblockDialog.open();
            }
        }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: !loadCommand.busy && page.entries.length === 0
            icon.name: page.loaded ? "im-ban-user" : "network-disconnect"
            text: page.loaded ? i18n("Nobody is blocked") : i18n("The list could not be loaded")
            explanation: page.loaded ? i18n("You can block somebody in the details of the chat.") : page.problem
            helpfulAction: page.loaded ? null : retryAction
            Kirigami.Action {
                id: retryAction
                icon.name: "view-refresh"
                text: i18nc("@action:button", "Try Again")
                onTriggered: page.load(0)
            }
        }
    }

    ConfirmDialog {
        id: unblockDialog
        objectName: "unblockDialog"
        property var entry: ({})
        title: i18nc("@title:dialog", "Unblock %1?", entry.user ? Teleling.contactName(entry.user, entry.name || "") : entry.name || "")
        subtitle: entry.user ? i18n("This person can write to you again.") : i18n("Messages in the name of this group or channel reach you again.")
        actionText: i18nc("@action:button", "Unblock")
        actionIcon: "im-user"
        onConfirmed: {
            unblockCommand.user = entry.user || entry.thread;
            unblockCommand.run(Teleling.setBlocked(unblockCommand.user, false));
        }
    }
}
