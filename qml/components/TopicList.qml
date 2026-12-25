// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// The topics of a forum, in the place of the chat list.
ColumnLayout {
    id: root

    required property TopicListModel topics
    // The group (thread object).
    property var group: ({})
    readonly property var win: applicationWindow()

    function closePopups() {
        topicSheet.close();
        muteSheet.close();
    }

    function openMenu(row) {
        topicSheet.thread = topics.get(row);
        topicSheet.muted = !!Teleling.thread(topicSheet.thread.id).muted;
        topicSheet.open();
    }

    spacing: 0

    QQC2.ScrollView {
        Layout.fillWidth: true
        Layout.fillHeight: true
        QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff

        ListView {
            id: list
            objectName: "topicList"
            model: root.topics
            clip: true
            currentIndex: -1
            reuseItems: true
            StayAtTop {
                view: list
            }
            // The next page before the end is reached.
            function fillUp() {
                if (contentY - originY + height * 2 >= contentHeight)
                    root.topics.loadMore();
            }
            onContentYChanged: Qt.callLater(fillUp)
            onContentHeightChanged: Qt.callLater(fillUp)
            Connections {
                target: root.topics
                function onLoadingChanged() {
                    Qt.callLater(list.fillUp);
                }
            }
            delegate: ThreadDelegate {
                objectName: "topicRow"
                current: Teleling.activeThread === threadId && root.win.twoColumns
                onClicked: root.win.openThread(threadId)
                onLongPressed: root.openMenu(index)
            }
            footer: ColumnLayout {
                width: ListView.view.width
                QQC2.BusyIndicator {
                    Layout.alignment: Qt.AlignHCenter
                    visible: running
                    running: root.topics.loading
                }
                QQC2.Button {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.maximumWidth: parent.width - Kirigami.Units.largeSpacing * 2
                    Layout.margins: Kirigami.Units.largeSpacing
                    visible: list.count > 0 && root.topics.loadError.length > 0
                    implicitHeight: Style.touchTarget
                    icon.name: "view-refresh"
                    text: i18nc("@action:button %1 the reason", "More topics could not be loaded (%1). Try again", root.topics.loadError)
                    onClicked: root.topics.retry()
                }
            }
            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 4
                visible: list.count === 0 && !root.topics.loading
                icon.name: root.topics.loadError ? "network-disconnect" : "dialog-messages"
                text: root.topics.loadError ? i18n("Topics could not be loaded") : i18n("No topics yet")
                explanation: root.topics.loadError
                helpfulAction: root.topics.loadError ? again : null
                Kirigami.Action {
                    id: again
                    icon.name: "view-refresh"
                    text: i18nc("@action:button", "Try Again")
                    onTriggered: root.topics.retry()
                }
            }
        }
    }

    QQC2.ToolBar {
        Layout.fillWidth: true
        visible: root.group.joined === false
        position: QQC2.ToolBar.Footer
        contentItem: RowLayout {
            QQC2.Button {
                objectName: "joinForumButton"
                Layout.alignment: Qt.AlignHCenter
                implicitHeight: Style.touchTarget
                enabled: !joinCommand.busy
                icon.name: "list-add-user"
                text: i18nc("@action:button", "Join group")
                onClicked: joinCommand.run(Teleling.joinThread(root.group.id))
                PendingCommand {
                    id: joinCommand
                }
            }
        }
    }

    ActionSheet {
        id: topicSheet
        objectName: "topicSheet"
        property var thread: ({})
        property bool muted: false
        title: thread.title || ""
        actions: [
            Kirigami.Action {
                icon.name: "mail-mark-read"
                text: i18nc("@action", "Mark as read")
                // marked_unread: something unread that nobody can count.
                visible: (topicSheet.thread.unread || 0) > 0 || !!topicSheet.thread.marked_unread
                onTriggered: {
                    if (topicSheet.thread.unread > 0)
                        Teleling.markRead(topicSheet.thread.id, topicSheet.thread.last_id);
                    else
                        Teleling.markThreadUnread(topicSheet.thread.id, false);
                }
            },
            Kirigami.Action {
                icon.name: topicSheet.thread.pinned ? "window-unpin" : "window-pin"
                text: topicSheet.thread.pinned ? i18nc("@action", "Unpin") : i18nc("@action", "Pin")
                // Pinning a topic is for all members, so it needs the right.
                visible: root.group.can_manage_topics === true
                onTriggered: Teleling.pinThread(topicSheet.thread.id, !topicSheet.thread.pinned)
            },
            Kirigami.Action {
                icon.name: topicSheet.muted ? "notifications" : "notifications-disabled"
                text: topicSheet.muted ? i18nc("@action", "Unmute") : i18nc("@action", "Mute…")
                onTriggered: {
                    if (topicSheet.muted) {
                        Teleling.muteThread(topicSheet.thread.id, 0);
                    } else {
                        muteSheet.threadId = topicSheet.thread.id;
                        muteSheet.open();
                    }
                }
            }
        ]
    }
    MuteSheet {
        id: muteSheet
    }
}
