// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Conversation list. In wide windows it can shrink to a rail of avatars or disappear (see Main.listMode).
Kirigami.Page {
    id: page

    readonly property var win: applicationWindow()
    readonly property bool rail: win.twoColumns && win.listMode === "rail"
    readonly property bool hiddenColumn: win.twoColumns && win.listMode === "hidden"
    property bool searching: false
    property bool showArchive: false

    // Shows the topics of this group instead of the chats ("" for none), see Main.openForum. Archive and search wait below.
    property string forum
    readonly property bool inForum: forum.length > 0
    property var group: ({})
    onForumChanged: {
        group = forum ? Teleling.thread(forum) : {};
        if (forum)
            topicList.active = true;
        if (topicList.item)
            topicList.item.closePopups();
    }
    // For the preview program: opens the menu of a topic.
    function previewTopicMenu(row) {
        if (!inForum || !topicList.item)
            return false;
        topicList.item.openMenu(row);
        return true;
    }
    readonly property TopicListModel topics: TopicListModel {
        forum: page.forum
    }
    Connections {
        target: Teleling
        enabled: page.inForum
        function onCoreEvent(type, payload) {
            if (type === "thread_updated" && payload.thread && payload.thread.id === page.forum)
                page.group = Teleling.thread(page.forum);
        }
    }

    title: showArchive ? i18nc("@title", "Archived chats") : i18nc("@title", "Chats")
    padding: 0
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    // Column width in wide mode (DynamicColumns uses implicitWidth); animated when collapsing.
    property real columnWidth: !win.twoColumns ? win.listWidth : rail ? win.railWidth : hiddenColumn ? 0 : win.listWidth
    Behavior on columnWidth {
        enabled: page.win.twoColumns
        NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
    }

    onShowArchiveChanged: {
        searching = false;
        threads.archived = showArchive;
    }
    // A closed search starts empty the next time.
    onSearchingChanged: if (!searching) searchField.text = ""

    // Back (header button; back key or Escape in the search field): first the topics, then the search, then the archive.
    function goBack() {
        if (inForum)
            win.closeForum();
        else if (searching)
            searching = false;
        else if (showArchive)
            showArchive = false;
    }

    readonly property string searchText: searching ? searchField.text.trim() : ""

    // The system back (navigation bar of the shell) closes the search and the archive like the header's back arrow.
    SystemBack {
        objectName: "listSystemBack"
        active: (page.inForum || page.searching || page.showArchive) && page.isCurrentPage
        onTriggered: page.goBack()
    }

    // Search: matching chats (archived ones too), then people without a chat among them, then public
    // chats and channels, then messages.
    ThreadListModel {
        id: threads
        filterText: page.searchText
    }
    ContactModel {
        id: contactHits
        filterText: page.searchText
        excluded: page.searchText.length > 0 ? threads.users : []
    }
    readonly property int contactCount: searchText.length > 0 ? contactHits.count : 0
    MessageSearchModel {
        id: messageHits
        filterText: page.searchText
    }
    readonly property int messageCount: searchText.length > 0 ? messageHits.count : 0
    // Public chats the server found that are not in the list already.
    readonly property var publicHits: {
        threads.count; // re-evaluate when the list changes
        return searchText.length > 0 ? messageHits.threads.filter(t => threads.indexOf(t.id) < 0) : [];
    }

    // User name and size of a public chat
    function describe(thread) {
        return [thread.username ? "@" + thread.username : "",
                thread.kind === "channel" && thread.member_count > 0 ? i18np("%1 subscriber", "%1 subscribers", thread.member_count)
                : thread.kind === "group" && thread.member_count > 0 ? i18np("%1 member", "%1 members", thread.member_count)
                : thread.kind === "bot" ? i18nc("kind of chat", "Bot") : ""].filter(t => t).join(" · ");
    }

    // Sponsored chats. They come later than the rest: only while the list is at its beginning, so that nothing moves away
    // under the finger.
    property var ads: []
    function takeAds() {
        if (messageHits.ads.length === 0 || list.contentY <= list.originY + 1)
            ads = messageHits.ads;
    }
    Connections {
        target: messageHits
        function onAdsChanged() {
            page.takeAds();
        }
    }
    AdActions {
        id: adActions
        onGone: id => page.ads = id ? page.ads.filter(a => a.id !== id) : []
    }

    // Preview tool: search for text, or close the search (empty text).
    function previewSearch(text) {
        searching = text.length > 0;
        searchField.text = text;
    }

    function threadMenu(row) {
        const t = threads.get(row);
        threadSheet.thread = t;
        threadSheet.open();
    }

    header: QQC2.ToolBar {
        visible: !page.rail
        height: visible ? implicitHeight : 0
        leftPadding: Kirigami.Units.largeSpacing
        rightPadding: Kirigami.Units.smallSpacing

        contentItem: RowLayout {
            spacing: Kirigami.Units.smallSpacing

            QQC2.ToolButton {
                objectName: "listBackButton"
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                visible: page.inForum || page.showArchive || page.searching
                icon.name: "go-previous"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "Back")
                onClicked: page.goBack()
            }

            // Own profile picture leads to the profile.
            QQC2.AbstractButton {
                visible: !page.inForum && !page.showArchive && !page.searching
                // touch area of a finger, picture a bit smaller
                implicitWidth: Style.touchTarget
                implicitHeight: implicitWidth
                padding: Math.max(0, Math.round((Style.touchTarget - Kirigami.Units.gridUnit * 2) / 2))
                Accessible.name: i18nc("@action:button", "Profile")
                onClicked: applicationWindow().openLayer("pages/ProfilePage.qml")
                contentItem: ThreadAvatar {
                    key: Teleling.user
                    path: Teleling.profile.avatar || ""
                    name: Teleling.profile.name || ""
                }
            }

            // The forum whose topics are shown; leads to its details.
            QQC2.AbstractButton {
                objectName: "forumTitle"
                visible: page.inForum
                Layout.fillWidth: true
                implicitHeight: Style.touchTarget
                text: page.group.title || ""
                Accessible.name: text
                Accessible.description: i18nc("@action:button", "Chat details")
                onClicked: page.win.openDetails(page.forum)
                contentItem: RowLayout {
                    spacing: Kirigami.Units.largeSpacing
                    ThreadAvatar {
                        Layout.preferredWidth: Math.round(Kirigami.Units.gridUnit * 2)
                        Layout.preferredHeight: Layout.preferredWidth
                        key: page.forum
                        kind: "group"
                        path: page.group.avatar || ""
                        name: page.group.title || ""
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: page.group.title || ""
                            textFormat: Text.PlainText
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            visible: page.group.member_count > 0
                            text: i18np("%1 member", "%1 members", page.group.member_count || 0)
                            font.pointSize: Style.smallPt
                            color: Kirigami.Theme.disabledTextColor
                            elide: Text.ElideRight
                        }
                    }
                }
            }

            Kirigami.Heading {
                visible: !page.inForum && !page.searching
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.smallSpacing
                level: 1
                text: page.title
                elide: Text.ElideRight
            }

            // Its own clear button empties it; back closes it.
            Kirigami.SearchField {
                id: searchField
                objectName: "listSearchField"
                visible: page.searching && !page.inForum
                Layout.fillWidth: true
                onVisibleChanged: if (visible) forceActiveFocus()
                Keys.onEscapePressed: page.goBack()
                // The back key is a Kirigami shortcut that does nothing on the first page; here it closes the search.
                Keys.onShortcutOverride: event => event.accepted = event.key === Qt.Key_Back
                Keys.onBackPressed: page.goBack()
            }

            QQC2.ToolButton {
                objectName: "listSearchButton"
                visible: !page.inForum && !page.searching
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                icon.name: "search"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "Search")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                onClicked: page.searching = true
            }

            QQC2.ToolButton {
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                visible: win.twoColumns && win.chatPage !== null
                icon.name: "sidebar-collapse-left"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "Collapse list")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                onClicked: win.listMode = win.uiSettings.collapseTo === "hidden" ? "hidden" : "rail"
            }

            QQC2.ToolButton {
                visible: !page.inForum
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                icon.name: "overflow-menu"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "More")
                onClicked: mainMenu.open()
            }
        }
    }

    ActionSheet {
        id: mainMenu
        actions: [
            Kirigami.Action {
                icon.name: "archive-extract"
                text: page.showArchive ? i18nc("@action", "Back to chats") : i18nc("@action", "Archived chats (%1)", threads.otherCount)
                visible: page.showArchive || threads.otherCount > 0
                onTriggered: page.showArchive = !page.showArchive
            },
            Kirigami.Action {
                icon.name: "configure"
                text: i18nc("@action", "Settings")
                onTriggered: applicationWindow().openLayer("pages/SettingsPage.qml")
            }
        ]
    }

    ActionSheet {
        id: threadSheet
        objectName: "threadSheet"
        property var thread: ({})
        title: thread.title || ""
        actions: [
            Kirigami.Action {
                icon.name: "mail-mark-read"
                text: i18nc("@action", "Mark as read")
                visible: (threadSheet.thread.unread || 0) > 0 || !!threadSheet.thread.marked_unread
                onTriggered: {
                    // The mark of a forum may stand for its topics, which are read with the group.
                    if (threadSheet.thread.forum) {
                        Teleling.markRead(threadSheet.thread.id, threadSheet.thread.last_id);
                        return;
                    }
                    if (threadSheet.thread.marked_unread)
                        Teleling.markThreadUnread(threadSheet.thread.id, false);
                    if (threadSheet.thread.unread > 0)
                        Teleling.markRead(threadSheet.thread.id, threadSheet.thread.last_id);
                }
            },
            Kirigami.Action {
                icon.name: "mail-mark-unread"
                text: i18nc("@action", "Mark as unread")
                visible: !((threadSheet.thread.unread || 0) > 0 || threadSheet.thread.marked_unread)
                onTriggered: Teleling.markThreadUnread(threadSheet.thread.id, true)
            },
            Kirigami.Action {
                icon.name: threadSheet.thread.pinned ? "window-unpin" : "window-pin"
                text: threadSheet.thread.pinned ? i18nc("@action", "Unpin") : i18nc("@action", "Pin")
                onTriggered: Teleling.pinThread(threadSheet.thread.id, !threadSheet.thread.pinned)
            },
            Kirigami.Action {
                icon.name: threadSheet.thread.muted ? "notifications" : "notifications-disabled"
                text: threadSheet.thread.muted ? i18nc("@action", "Unmute") : i18nc("@action", "Mute…")
                onTriggered: {
                    if (threadSheet.thread.muted) {
                        Teleling.muteThread(threadSheet.thread.id, 0);
                    } else {
                        muteSheet.threadId = threadSheet.thread.id;
                        muteSheet.open();
                    }
                }
            },
            Kirigami.Action {
                icon.name: threadSheet.thread.archived ? "archive-extract" : "archive-insert"
                text: threadSheet.thread.archived ? i18nc("@action", "Unarchive") : i18nc("@action", "Archive")
                onTriggered: Teleling.archiveThread(threadSheet.thread.id, !threadSheet.thread.archived)
            },
            Kirigami.Action {
                icon.name: "edit-delete"
                icon.color: Kirigami.Theme.negativeTextColor
                text: ["group", "channel"].includes(threadSheet.thread.kind) && threadSheet.thread.joined !== false
                      ? i18nc("@action leave a group or channel", "Leave…") : i18nc("@action", "Delete chat…")
                onTriggered: applicationWindow().confirmDeleteThread(threadSheet.thread.id)
            }
        ]
    }

    MuteSheet {
        id: muteSheet
    }

    Watermark {
        visible: !page.rail
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        NewSessionBanner {
            Layout.fillWidth: true
            visible: wanted && !page.rail
        }

        // Connection: while connecting or fetching, and when offline although it should not be (in "save battery"
        // mode being offline between checks is normal; the settings show when the next check is).
        Rectangle {
            id: connBanner
            readonly property string state: Teleling.connectionState
            readonly property bool economical: !!Teleling.settings && Teleling.settings.syncMode === "economical"
            Layout.fillWidth: true
            visible: !page.rail && Teleling.registered && (state === "connecting" || state === "draining"
                                    || (state === "offline" && (Teleling.connectionError.length > 0 || !economical)))
            implicitHeight: Math.max(connRow.implicitHeight, Style.touchTarget)
            color: Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.neutralTextColor, 0.15)
            RowLayout {
                id: connRow
                anchors.fill: parent
                anchors.leftMargin: Kirigami.Units.largeSpacing
                QQC2.BusyIndicator {
                    visible: connBanner.state !== "offline"
                    running: visible
                    implicitWidth: Kirigami.Units.iconSizes.smallMedium
                    implicitHeight: implicitWidth
                }
                Kirigami.Icon {
                    visible: connBanner.state === "offline"
                    source: "network-disconnect"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: implicitWidth
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    font.pointSize: Style.smallPt
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    text: Teleling.connectionState === "connecting" ? i18n("Connecting…")
                        : Teleling.connectionState === "draining" ? i18n("Fetching messages…")
                        : Teleling.connectionError.length > 0 ? i18n("Offline: %1", Teleling.connectionError)
                        : i18n("Offline. Messages will be sent when the connection is back.")
                }
                QQC2.ToolButton {
                    visible: connBanner.state === "offline"
                    implicitWidth: Style.touchTarget
                    implicitHeight: Style.touchTarget
                    icon.name: "view-refresh"
                    display: QQC2.AbstractButton.IconOnly
                    text: i18nc("@action:button", "Fetch now")
                    onClicked: Teleling.fetchNow()
                }
            }
        }

        // ---- topics of a forum
        Loader {
            id: topicList
            Layout.fillWidth: true
            Layout.fillHeight: true
            // Built with the first forum, then kept.
            active: false
            visible: page.inForum && !page.rail
            sourceComponent: TopicList {
                topics: page.topics
                group: page.group
            }
        }

        // ---- full list
        QQC2.ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !page.rail && !page.inForum
            QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff

            ListView {
                id: list
                objectName: "threadList"
                model: threads
                clip: true
                currentIndex: -1
                reuseItems: true
                StayAtTop {
                    view: list
                }
                // More chats, or in a search more messages, when the end is near.
                function fillUp() {
                    if (contentY - originY + height * 2 < contentHeight)
                        return;
                    if (page.searchText.length === 0) {
                        if (threads.hasMore && !threads.loading)
                            threads.loadMore();
                    } else if (!messageHits.searching && messageHits.canFetchMore(messageHits.index(-1, -1))) {
                        messageHits.fetchMore(messageHits.index(-1, -1));
                    }
                }
                onContentYChanged: Qt.callLater(fillUp)
                onAtYBeginningChanged: if (atYBeginning && page.ads !== messageHits.ads && messageHits.ads.length > 0) page.takeAds()
                onContentHeightChanged: Qt.callLater(fillUp)
                Connections {
                    target: threads
                    function onLoadingChanged() {
                        Qt.callLater(list.fillUp);
                    }
                }
                delegate: ThreadDelegate {
                    objectName: "threadRow"
                    current: win.twoColumns && (Teleling.activeThread === threadId || win.openTopicOf === threadId)
                    onClicked: applicationWindow().openThread(threadId)
                    onLongPressed: page.threadMenu(index)
                }

                header: Kirigami.ListSectionHeader {
                    width: ListView.view.width
                    visible: list.count > 0 && (page.contactCount > 0 || page.messageCount > 0 || page.publicHits.length > 0 || page.ads.length > 0)
                    height: visible ? implicitHeight : 0
                    text: i18nc("@title:group search results", "Chats")
                }

                footer: ColumnLayout {
                    width: ListView.view.width
                    spacing: 0

                    QQC2.ItemDelegate {
                        Layout.fillWidth: true
                        visible: !page.showArchive && !page.searching && threads.otherCount > 0
                        implicitHeight: Style.touchTarget
                        leftPadding: Kirigami.Units.largeSpacing * 2
                        icon.name: "archive-insert"
                        text: i18nc("@action", "Archived chats (%1)", threads.otherCount)
                        onClicked: page.showArchive = true
                    }

                    // People found by name, number or user name who have no chat in the results; a tap opens
                    // (or starts) the chat with them.
                    Kirigami.ListSectionHeader {
                        Layout.fillWidth: true
                        visible: page.contactCount > 0
                        text: i18nc("@title:group search results", "Contacts")
                    }
                    Repeater {
                        model: page.contactCount > 0 ? contactHits : null
                        delegate: ContactDelegate {
                            required property string user
                            required property string avatar
                            required name
                            required subtitle
                            Layout.fillWidth: true
                            avatarKey: user
                            avatarPath: avatar
                            onClicked: applicationWindow().openChatWith(user)
                        }
                    }

                    Repeater {
                        model: page.ads
                        delegate: RowLayout {
                            id: adRow
                            required property var modelData
                            objectName: "adHit"
                            Layout.fillWidth: true
                            spacing: 0
                            ContactDelegate {
                                objectName: "adHitRow"
                                Layout.fillWidth: true
                                avatarKey: adRow.modelData.thread.id
                                avatarKind: adRow.modelData.thread.kind
                                avatarPath: adRow.modelData.thread.avatar || ""
                                name: adRow.modelData.thread.title
                                subtitle: page.describe(adRow.modelData.thread)
                                trailingText: i18nc("kind of advertisement", "Sponsored")
                                onClicked: {
                                    adActions.tell("ad_clicked", adActions.fields(adRow.modelData, { media: false }));
                                    applicationWindow().openThread(adRow.modelData.thread.id);
                                }
                                onPressAndHold: adActions.openMenu(adRow.modelData)
                                AdSeen {
                                    ad: adRow.modelData.id
                                    view: list
                                    shown: page.visible && !page.rail && (page.win.twoColumns || page.isCurrentPage)
                                    onSeen: adActions.viewed(adRow.modelData)
                                }
                            }
                            AdMenuButton {
                                ad: adRow.modelData
                                actions: adActions
                            }
                        }
                    }

                    // Public groups, channels and people of the server's search; joining is up to the chat page.
                    Kirigami.ListSectionHeader {
                        Layout.fillWidth: true
                        visible: page.publicHits.length > 0
                        text: i18nc("@title:group search results: chats found on the server", "Public")
                    }
                    Repeater {
                        model: page.publicHits
                        delegate: ContactDelegate {
                            required property var modelData
                            objectName: "publicHit"
                            Layout.fillWidth: true
                            avatarKey: modelData.id
                            avatarKind: modelData.kind
                            avatarPath: modelData.avatar || ""
                            name: modelData.title
                            subtitle: page.describe(modelData)
                            onClicked: applicationWindow().openThread(modelData.id)
                        }
                    }

                    // Messages with the text, newest first; a tap opens the chat at the message.
                    Kirigami.ListSectionHeader {
                        Layout.fillWidth: true
                        visible: page.messageCount > 0
                        text: i18nc("@title:group search results", "Messages")
                    }
                    Repeater {
                        model: page.messageCount > 0 ? messageHits : null
                        delegate: ThreadDelegate {
                            required property var messageId
                            Layout.fillWidth: true
                            objectName: "messageHit"
                            highlight: page.searchText
                            onClicked: applicationWindow().openMessage(threadId, messageId)
                        }
                    }
                    QQC2.BusyIndicator {
                        Layout.alignment: Qt.AlignHCenter
                        visible: running
                        running: page.searchText.length > 0 ? messageHits.searching : threads.loading
                    }
                }

                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.gridUnit * 4
                    visible: list.count === 0 && page.contactCount === 0 && page.messageCount === 0 && page.publicHits.length === 0 && page.ads.length === 0
                             && !messageHits.searching && !threads.loading
                    icon.name: page.searching ? "search" : "dialog-messages"
                    text: page.searching ? i18n("No matches") : page.showArchive ? i18n("No archived chats") : i18n("No chats yet")
                    explanation: page.searching || page.showArchive ? ""
                        : i18n("Start a conversation with the pencil button.")
                }
            }
        }

        // ---- rail: avatars only
        ListView {
            id: railList
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.rail
            model: !page.rail ? null : page.inForum ? page.topics : threads
            clip: true
            topMargin: Kirigami.Units.smallSpacing
            header: Item {
                width: ListView.view.width
                height: Style.touchTarget + Kirigami.Units.smallSpacing
                QQC2.ToolButton {
                    implicitWidth: Style.touchTarget
                    implicitHeight: Style.touchTarget
                    anchors.centerIn: parent
                    icon.name: "sidebar-expand-left"
                    display: QQC2.AbstractButton.IconOnly
                    text: i18nc("@action:button", "Show chat list")
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    onClicked: win.listMode = "full"
                }
            }
            delegate: QQC2.AbstractButton {
                id: railItem
                required property string threadId
                required property string kind
                required property string title
                required property string avatar
                required property int unread
                required property bool muted
                required property var topic
                width: ListView.view.width
                height: Math.round(Kirigami.Units.gridUnit * 3.4)
                Accessible.name: title
                QQC2.ToolTip.text: title
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: applicationWindow().openThread(threadId)
                onPressAndHold: win.listMode = "full"

                Rectangle {
                    anchors.centerIn: avatarItem
                    width: avatarItem.width + 6
                    height: width
                    radius: railItem.topic ? width * 0.3 : width / 2
                    color: "transparent"
                    border.width: 2
                    border.color: Style.accentText
                    visible: Teleling.activeThread === railItem.threadId || win.openTopicOf === railItem.threadId
                }
                ThreadAvatar {
                    id: avatarItem
                    anchors.centerIn: parent
                    width: Math.round(Kirigami.Units.gridUnit * 2.5)
                    height: width
                    key: railItem.threadId
                    kind: railItem.kind
                    path: railItem.avatar
                    name: railItem.title
                    topic: railItem.topic
                }
                UnreadBadge {
                    anchors.right: avatarItem.right
                    anchors.top: avatarItem.top
                    anchors.rightMargin: -Kirigami.Units.smallSpacing
                    anchors.topMargin: -Kirigami.Units.smallSpacing
                    count: railItem.unread
                    muted: railItem.muted
                }
            }
        }
    }

    // Rail: swipe right to open the list, left to hide it.
    DragHandler {
        enabled: page.rail
        target: null
        xAxis.enabled: true
        yAxis.enabled: false
        onActiveChanged: {
            if (active)
                return;
            if (activeTranslation.x > Kirigami.Units.gridUnit * 2)
                win.listMode = "full";
            else if (activeTranslation.x < -Kirigami.Units.gridUnit * 1.5)
                win.listMode = "hidden";
        }
    }

    FloatingActionButton {
        visible: !page.rail && !page.inForum && !page.showArchive && !page.searching && Teleling.registered
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Kirigami.Units.largeSpacing * 2
        icon.name: "document-edit"
        text: i18nc("@action:button", "New chat")
        onClicked: applicationWindow().openLayer("pages/NewChatPage.qml")
    }
}
