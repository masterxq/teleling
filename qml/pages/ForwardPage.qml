// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Choosing the chat to which messages are forwarded; a tap on it sends them and opens it. A forum leads to a second page
// with its topics.
Kirigami.ScrollablePage {
    id: page

    property string fromThread
    property var ids: []
    // Offers the topics of this group instead of the chats.
    property string forum
    readonly property var rows: forum ? topics : threads

    signal forwarded()

    title: forum ? i18nc("@title %1 a group", "Topic in %1", Teleling.thread(forum).title || "") : i18nc("@title", "Forward to…")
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
        visible: !page.forum
        height: visible ? implicitHeight : 0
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

    ThreadListModel {
        id: threads
        filterText: searchField.text.trim()
    }
    TopicListModel {
        id: topics
        forum: page.forum
    }
    Connections {
        target: page.rows
        function onLoadingChanged() {
            Qt.callLater(list.fillUp);
        }
    }

    ListView {
        id: list
        objectName: "forwardList"
        currentIndex: -1
        StayAtTop {
            view: list
        }
        model: page.rows
        // Before the end is reached. Rows that cannot be written to have no height, so a page may add nothing to see.
        function fillUp() {
            if (contentY - originY + height * 2 >= contentHeight && page.rows.hasMore && !page.rows.loading)
                page.rows.loadMore();
        }
        onContentYChanged: Qt.callLater(fillUp)
        onContentHeightChanged: Qt.callLater(fillUp)
        delegate: ContactDelegate {
            objectName: "forwardRow"
            required property string threadId
            required property string kind
            required property string title
            required property string avatar
            required property bool canSend
            required property bool joined
            required property bool forum
            required property var topic
            visible: (canSend || forum) && joined
            height: visible ? implicitHeight : 0
            enabled: !command.busy
            avatarKey: threadId
            avatarKind: kind
            avatarPath: avatar
            avatarTopic: topic
            name: title
            onClicked: {
                if (forum) {
                    const layer = applicationWindow().openLayer("pages/ForwardPage.qml", { fromThread: page.fromThread, ids: page.ids, forum: threadId });
                    if (layer)
                        layer.forwarded.connect(page.forwarded);
                    return;
                }
                command.to = threadId;
                command.run(Teleling.forwardMessages(page.fromThread, page.ids, threadId));
            }
        }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: list.count === 0 && !page.rows.loading
            icon.name: topics.loadError ? "network-disconnect" : page.forum ? "dialog-messages" : "search"
            text: topics.loadError ? i18n("Topics could not be loaded") : page.forum ? i18n("No topics yet") : i18n("No matches")
            explanation: topics.loadError
        }
    }
}
