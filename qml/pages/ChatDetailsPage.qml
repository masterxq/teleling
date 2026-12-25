// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// Details of a chat: picture, name, description, link, notifications, members, archive, block, leave, delete. With
// userId instead of threadId this is the view of a person, also when there is no chat with them; groupId adds their
// role in the group they were reached from.
FormCard.FormCardPage {
    id: page

    property string threadId
    property string userId
    // Group the person was reached from (member list, author in a group chat); "" otherwise.
    property string groupId
    property var thread: Teleling.thread(threadId)
    readonly property bool hasThread: thread.id !== undefined
    readonly property bool isGroup: thread.kind === "group"
    // Topic of a forum: only what concerns the topic itself; members, link and leaving are in the details of the group.
    readonly property var topic: thread.topic || null
    readonly property var forum: topic ? Teleling.thread(thread.parent) : ({})
    readonly property bool isChannel: thread.kind === "channel"
    readonly property bool shared: isGroup || isChannel
    readonly property bool isSelf: thread.kind === "self"
    readonly property bool isPerson: !shared && !isSelf
    readonly property string user: userId || thread.user || ""
    property var contact: Teleling.contact(user)
    readonly property string name: thread.title || (user ? Teleling.contactName(user, contact.name || membership.name || "") : "")
    readonly property string avatar: thread.avatar || (user ? Teleling.contactAvatar(user, contact.avatar || "") : "")
    readonly property bool blocked: !!(contact.blocked || thread.blocked)
    readonly property bool member: thread.joined !== false
    readonly property string username: shared ? info.username || thread.username || "" : contact.username || thread.username || ""
    // Entry of the person in groupId ({} when not known).
    readonly property var membership: isPerson && groupId ? ((Teleling.group(groupId) || {}).members || []).find(m => m.user === user) || {} : {}

    title: topic ? i18nc("@title", "Topic details") : isGroup ? i18nc("@title", "Group details") : isChannel ? i18nc("@title", "Channel details") : isPerson && !hasThread ? i18nc("@title", "Contact details") : i18nc("@title", "Chat details")

    Component.onCompleted: if (user) Teleling.loadUser(user)

    GroupMemberModel {
        id: info
        group: page.shared && !page.topic ? page.threadId : ""
    }

    Connections {
        target: Teleling
        function onCoreEvent(type, payload) {
            if (type === "thread_updated" && payload.thread && payload.thread.id === page.threadId)
                page.thread = Teleling.thread(page.threadId);
        }
        function onContactsChanged() {
            page.contact = Teleling.contact(page.user);
        }
    }

    // Block, archive, chat: failures are shown by the window.
    PendingCommand {
        id: command
    }

    // ---- header: picture, name, description or number, message button
    ColumnLayout {
        Layout.fillWidth: true
        Layout.topMargin: Kirigami.Units.gridUnit
        spacing: Kirigami.Units.smallSpacing

        ThreadAvatar {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: Kirigami.Units.gridUnit * 6
            Layout.preferredHeight: Layout.preferredWidth
            visible: !!page.topic
            key: page.threadId
            name: page.name
            topic: page.topic
        }
        AvatarPicker {
            id: picture
            visible: !page.topic
            Layout.alignment: Qt.AlignHCenter
            key: page.user || page.threadId
            path: page.avatar
            name: page.name
            editable: false
        }
        // The picker knows people only.
        Binding {
            target: picture.contentItem
            property: "kind"
            value: page.thread.kind || "contact"
        }
        Kirigami.Heading {
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.largeSpacing
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            level: 2
            text: page.name
        }
        VerifiedBadge {
            Layout.alignment: Qt.AlignHCenter
            visible: !!(page.thread.verified || page.contact.verified)
        }
        QQC2.Label {
            Layout.alignment: Qt.AlignHCenter
            visible: !!page.thread.scam
            text: i18nc("account or channel marked by Telegram", "Reported as fraud")
            color: Kirigami.Theme.negativeTextColor
            font.weight: Font.DemiBold
        }
        QQC2.Label {
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.gridUnit
            Layout.rightMargin: Kirigami.Units.gridUnit
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            visible: text.length > 0
            color: Kirigami.Theme.disabledTextColor
            text: page.topic ? (page.topic.closed ? i18nc("topic of a forum", "Closed topic") : i18nc("part of a forum", "Topic"))
                : page.isGroup ? i18np("Group with %1 member", "Group with %1 members", info.memberCount || page.thread.member_count || 0)
                : page.isChannel ? i18np("Channel with %1 subscriber", "Channel with %1 subscribers", info.memberCount || page.thread.member_count || 0)
                : page.contact.bot || page.thread.kind === "bot" ? i18nc("kind of chat", "Bot")
                : page.isSelf ? "" : Teleling.formatLastSeen(page.hasThread ? page.thread : page.contact)
        }
        // Description of the group, or what the person says about themselves.
        QQC2.Label {
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.gridUnit
            Layout.rightMargin: Kirigami.Units.gridUnit
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            visible: text.length > 0
            textFormat: Text.StyledText
            text: Style.linkify((page.shared ? info.description : page.contact.bio) || "")
            onLinkActivated: link => Teleling.openLink(link)
        }
        // A person reached from elsewhere (a group)
        QQC2.Button {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Kirigami.Units.largeSpacing
            implicitHeight: Style.touchTarget
            visible: page.isPerson && (!page.hasThread || Teleling.activeThread !== page.threadId)
            icon.name: "dialog-messages"
            text: i18nc("@action:button", "Send message")
            onClicked: page.hasThread ? applicationWindow().openThread(page.threadId) : applicationWindow().openChatWith(page.user)
        }
        BusyBar {
            Layout.fillWidth: true
            running: command.busy
        }
    }

    // ---- how to reach them: number, username, link; a tap copies
    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        visible: numberRow.visible || nameRow.visible || linkRow.visible
        FormCard.FormButtonDelegate {
            id: numberRow
            visible: !!page.contact.number && !page.shared
            icon.name: "phone"
            text: Teleling.formatPhone(page.contact.number || "")
            description: i18nc("@label", "Phone number")
            onClicked: page.copy(text)
        }
        FormCard.FormDelegateSeparator { visible: numberRow.visible && nameRow.visible }
        FormCard.FormButtonDelegate {
            id: nameRow
            visible: page.username.length > 0
            icon.name: page.shared ? "insert-link" : "user"
            text: page.shared ? "t.me/" + page.username : "@" + page.username
            description: page.shared ? i18nc("@label", "Public link") : i18nc("@label", "Username")
            onClicked: page.copy(page.shared ? "https://t.me/" + page.username : text)
        }
        FormCard.FormButtonDelegate {
            id: linkRow
            visible: page.username.length === 0 && info.inviteLink.length > 0
            icon.name: "insert-link"
            text: i18nc("@action", "Invite link")
            description: info.inviteLink
            onClicked: page.copy(info.inviteLink)
        }
    }
    function copy(text) {
        Teleling.copyToClipboard(text);
        applicationWindow().showConfirmation(i18n("Copied"));
    }

    // ---- the person in the group they were reached from
    FormCard.FormHeader {
        visible: !!page.membership.user
        title: i18nc("@title:group", "In this group")
    }
    FormCard.FormCard {
        visible: !!page.membership.user
        FormCard.FormTextDelegate {
            readonly property string role: page.membership.role || ""
            icon.name: role === "owner" || role === "admin" ? "user-group-properties" : "user"
            text: (role === "owner" ? i18nc("group role", "Owner") : role === "admin" ? i18nc("group role", "Admin")
                 : role === "restricted" ? i18nc("group role", "Restricted") : i18nc("group role", "Member"))
                 + (page.membership.tag ? " · " + page.membership.tag : "")
        }
    }

    // ---- the group of a topic
    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        visible: !!page.topic
        FormCard.FormButtonDelegate {
            objectName: "topicGroupButton"
            icon.name: "group"
            text: page.forum.title || ""
            description: i18nc("@action", "Group details")
            onClicked: applicationWindow().openDetails(page.thread.parent)
        }
    }

    // ---- notifications
    FormCard.FormHeader {
        visible: page.hasThread && !page.isSelf
        title: i18nc("@title:group", "Notifications")
    }
    FormCard.FormCard {
        visible: page.hasThread && !page.isSelf
        FormCard.FormButtonDelegate {
            icon.name: page.thread.muted ? "notifications-disabled" : "notifications"
            text: i18nc("@label", "Notifications")
            description: page.thread.muted ? Teleling.formatMuteUntil(page.thread.muted_until || 0) : i18nc("notifications of a chat", "On")
            onClicked: muteSheet.open()
        }
    }

    // ---- members
    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        visible: page.shared && !page.topic && info.canGetMembers
        FormCard.FormButtonDelegate {
            icon.name: "group"
            text: page.isChannel ? i18ncp("@action", "%1 subscriber", "%1 subscribers", info.memberCount) : i18ncp("@action", "%1 member", "%1 members", info.memberCount)
            onClicked: applicationWindow().openLayer("pages/GroupMembersPage.qml", { threadId: page.threadId })
        }
    }

    // ---- danger zone
    FormCard.FormHeader {
        visible: !page.topic
        title: page.hasThread ? i18nc("@title:group", "Chat") : i18nc("@title:group", "Contact")
    }
    FormCard.FormCard {
        visible: !page.topic
        FormCard.FormButtonDelegate {
            visible: page.hasThread
            icon.name: page.thread.archived ? "archive-extract" : "archive-insert"
            text: page.thread.archived ? i18nc("@action", "Unarchive chat") : i18nc("@action", "Archive chat")
            onClicked: command.run(Teleling.archiveThread(page.threadId, !page.thread.archived))
        }
        FormCard.FormDelegateSeparator { visible: page.hasThread }
        FormCard.FormButtonDelegate {
            visible: page.isPerson && page.user.length > 0 && page.user !== Teleling.user
            icon.name: "im-ban-user"
            icon.color: Kirigami.Theme.negativeTextColor
            enabled: !command.busy && Teleling.registered
            text: page.blocked ? i18nc("@action", "Unblock") : i18nc("@action", "Block contact")
            onClicked: page.blocked ? command.run(Teleling.setBlocked(page.user, false)) : blockDialog.open()
        }
        FormCard.FormButtonDelegate {
            visible: page.hasThread
            readonly property bool leaves: page.shared && page.member
            icon.name: leaves ? "system-log-out" : "edit-delete"
            icon.color: Kirigami.Theme.negativeTextColor
            text: !leaves ? i18nc("@action", "Delete chat") : page.isChannel ? i18nc("@action", "Leave channel") : i18nc("@action", "Leave group")
            onClicked: applicationWindow().confirmDeleteThread(page.threadId)
        }
    }

    Item { implicitHeight: Kirigami.Units.gridUnit }

    // ---- sheets and dialogs
    MuteSheet {
        id: muteSheet
        threadId: page.threadId
        muted: !!page.thread.muted
    }

    Kirigami.PromptDialog {
        id: blockDialog
        title: i18nc("@title:dialog", "Block %1?", page.name)
        subtitle: i18n("Blocked people cannot send you messages.")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: i18nc("@action:button", "Block")
                icon.name: "im-ban-user"
                onTriggered: {
                    blockDialog.close();
                    command.run(Teleling.setBlocked(page.user, true));
                }
            }
        ]
    }
}
