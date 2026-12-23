// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Members of a group (a list that loads more at its end, so large groups stay fast). A tap on a member shows them
// (ChatDetailsPage).
Kirigami.ScrollablePage {
    id: page

    property string threadId

    title: i18ncp("@title", "%1 member", "%1 members", members.memberCount)

    GroupMemberModel {
        id: members
        group: page.threadId
    }

    footer: BusyBar {
        running: members.loading
    }

    ListView {
        id: list
        objectName: "memberList"
        model: members
        onAtYEndChanged: if (atYEnd && members.hasMore && !members.loading) members.loadMore()
        delegate: ContactDelegate {
            required property string user
            required property string avatar
            required property string roleText
            required property bool isSelf
            required name
            required subtitle
            avatarKey: user
            avatarPath: avatar
            enabled: !isSelf
            trailingText: roleText
            onClicked: applicationWindow().openPerson(user, page.threadId)
        }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: list.count === 0 && !members.loading
            icon.name: "group"
            text: i18n("The members of this group are hidden.")
        }
    }
}
