// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Choosing the chat to which messages are forwarded; a tap on it sends them and opens it.
Kirigami.ScrollablePage {
    id: page

    property string fromThread
    property var ids: []

    signal forwarded()

    title: i18nc("@title", "Forward to…")
    QQC2.StackView.onActivated: if (!Kirigami.Settings.isMobile) searchField.forceActiveFocus()

    PendingCommand {
        id: command
        property string to
        onSucceeded: {
            const win = applicationWindow();
            page.forwarded();
            win.openThread(to);
            win.showConfirmation(i18n("Forwarded"));
        }
    }

    header: QQC2.Control {
        padding: Kirigami.Units.largeSpacing
        contentItem: Kirigami.SearchField {
            id: searchField
            objectName: "forwardSearch"
            placeholderText: i18nc("@info:placeholder", "Search chats")
        }
    }
    footer: BusyBar {
        running: command.busy
    }

    ListView {
        id: list
        objectName: "forwardList"
        currentIndex: -1
        StayAtTop {
            view: list
        }
        model: ThreadListModel {
            id: threads
            filterText: searchField.text.trim()
        }
        onAtYEndChanged: if (atYEnd && threads.hasMore && !threads.loading) threads.loadMore()
        delegate: ContactDelegate {
            required property string threadId
            required property string kind
            required property string title
            required property string avatar
            required property bool canSend
            required property bool joined
            visible: canSend && joined
            height: visible ? implicitHeight : 0
            enabled: !command.busy
            avatarKey: threadId
            avatarKind: kind
            avatarPath: avatar
            name: title
            onClicked: {
                command.to = threadId;
                command.run(Teleling.forwardMessages(page.fromThread, page.ids, threadId));
            }
        }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: list.count === 0 && !threads.loading
            icon.name: "search"
            text: i18n("No matches")
        }
    }
}
