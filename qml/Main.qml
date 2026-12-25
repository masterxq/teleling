// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtCore as Core
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

Kirigami.ApplicationWindow {
    id: root

    title: i18nc("@title:window", "Teleling")
    // Shown by the application (after it applied the activation token), not while loading.
    visible: false
    width: Kirigami.Units.gridUnit * 24
    height: Kirigami.Units.gridUnit * 42
    minimumWidth: Kirigami.Units.gridUnit * 14
    minimumHeight: Kirigami.Units.gridUnit * 18

    // Two columns (list + chat) from this width on.
    readonly property bool wide: width >= Kirigami.Units.gridUnit * 38
    // Width of the list column in wide mode: "full" list, avatar "rail" or "hidden".
    property string listMode: "full"
    readonly property real railWidth: Kirigami.Units.gridUnit * 4
    readonly property real listWidth: Math.round(Math.min(Kirigami.Units.gridUnit * 21, width * 0.4))
    readonly property string currentThread: Teleling.activeThread

    property Kirigami.Page chatListPage
    property Kirigami.Page chatPage
    // By chat: the message whose keyboard (thread.keyboard) the user has put away.
    property var hiddenKeyboards: ({})
    // One column: the page of the chat that was left with Back, hidden behind the list and used for the next chat.
    property Kirigami.Page spareChatPage
    // A chat page built in the background once the chat list is shown, so that the first chat opens fast as well.
    property Kirigami.Page readyChatPage
    property var chatIncubator: null

    Core.Settings {
        id: uiSettings
        location: Teleling.uiSettingsLocation
        category: "ui"
        // Where the list goes when a chat is opened in wide mode: "rail", "hidden" or "full" (stay open).
        property string collapseTo: "rail"
        property var recentEmojis: []
    }
    property alias uiSettings: uiSettings

    // The forum whose topics the list shows instead of the chats, "" for none. While none of its topics is open it is the
    // active thread: the core then keeps the numbers of the topics right.
    readonly property string shownForum: chatListPage ? chatListPage.forum : ""
    // The forum the open topic belongs to.
    readonly property string openTopicOf: chatPage ? chatPage.thread.parent || "" : ""

    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.ToolBar
    // Kirigami sizes its page headers for Breeze desktop buttons (40 px); ours are finger-sized (avatar and buttons
    // in the chat header), so every page header is as tall as the chat list's own one.
    pageStack.globalToolBar.preferredHeight: Style.headerHeight
                                             + (pageStack.globalToolBar.safeArea ? pageStack.globalToolBar.safeArea.margins.top : 0)
    readonly property bool twoColumns: wide && Teleling.registered
    pageStack.globalToolBar.showNavigationButtons: twoColumns ? Kirigami.ApplicationHeaderStyle.NoNavigationButtons
                                                              : Kirigami.ApplicationHeaderStyle.ShowBackButton
    pageStack.columnView.columnResizeMode: twoColumns ? Kirigami.ColumnView.FixedColumns : Kirigami.ColumnView.SingleColumn
    // In two-column mode only the list column uses this width; the chat fills the rest.
    pageStack.defaultColumnWidth: chatListPage && twoColumns ? Math.max(1, chatListPage.columnWidth) : listWidth
    // No swipe forward to a chat that was left.
    pageStack.interactive: !twoColumns && !spareChatPage

    onWideChanged: if (!wide && Teleling.registered && pageStack.depth > 1 && !spareChatPage) pageStack.currentIndex = pageStack.depth - 1
    // Two columns would show the hidden page.
    onTwoColumnsChanged: {
        if (twoColumns && spareChatPage) {
            pageStack.pop();
            prebuildChat.restart();
        }
    }

    // A tap while a chat slides in does not close it.
    PageSlide {
        columnView: root.pageStack.columnView
    }

    // One column: the back button and the back swipe only scroll the row back to the list; the chat page would stay
    // beside it, still the active chat (no notifications for it, read receipts) and with whatever it showed (a
    // tooltip of the back button that a touch left "hovered"). Once it slid out, the chat is left and the page hidden;
    // the next chat opens in it, which is much faster than building a new page.
    Connections {
        target: root.pageStack
        function onCurrentIndexChanged() {
            if (root.twoColumns || !root.chatPage)
                return;
            if (root.pageStack.currentIndex === 0) {
                navTiming.begin("back to list");
                Teleling.activeThread = root.shownForum;
                leaveAfterBack.restart();
            } else {
                leaveAfterBack.stop();
                Teleling.activeThread = root.chatPage.threadId;
            }
        }
    }
    Timer {
        id: leaveAfterBack
        interval: Kirigami.Units.longDuration * 2
        onTriggered: if (!root.twoColumns && root.chatPage && root.pageStack.currentIndex === 0) root.leaveChat()
    }
    function leaveChat() {
        chatPage.leave();
        chatPage.visible = false;
        spareChatPage = chatPage;
        chatPage = null;
        listMode = "full";
    }

    // Time from a navigation step to its first frame on screen, logged with teleling.perf at level debug.
    NavigationTiming {
        id: navTiming
        window: root
    }

    // Diagnostics only (TELELING_PERF_OFF, see PerfDiagnostics.h), to find out on a device what makes navigation slow:
    // "slide" no page animation at all, "fade" Kirigami's cross-fade of the pages off (they only slide), "avatars" no
    // pictures in avatars, "prebuild" no chat page built in the background.
    readonly property bool perfNoFade: Teleling.perfOff("fade")
    Binding {
        when: Teleling.perfOff("slide")
        target: root.pageStack.columnView
        property: "scrollDuration"
        value: 0
    }
    // Kirigami fades the pages through a Translate with opacity bindings it puts on each page (PageRow).
    pageStack.onPageInserted: (position, page) => {
        if (!perfNoFade || !page)
            return;
        const t = page.transform.length > 0 ? page.transform[0] : null;
        for (const b of (t && t.__opacityBindings) || [])
            b.when = false;
        page.transform = [];
        for (const bar of [page.Kirigami.ColumnView.globalHeader, page.Kirigami.ColumnView.globalFooter]) {
            if (bar)
                bar.transform = [];
        }
    }

    onActiveChanged: Teleling.windowActive = active && visible
    onVisibleChanged: Teleling.windowActive = active && visible

    // What the stack shows at its root: "start" (core not running, account not known yet or being left), "chats" or
    // "onboarding".
    property string shownRoot
    function wantedRoot() {
        if (Teleling.coreState !== "running" || Teleling.accountState === "starting" || Teleling.accountState === "logging_out")
            return "start";
        return Teleling.registered ? "chats" : "onboarding";
    }

    Connections {
        target: Teleling
        // Compare against what the stack shows, not against a property bound to the account: such a binding may
        // already be updated when this handler runs, and the change would be missed.
        function onAccountChanged() {
            root.updateRoot();
            root.openRequestedDevices();
        }
        function onCoreStateChanged() {
            root.updateRoot();
            root.openRequestedDevices();
        }
        function onDevicesRequested() {
            root.openRequestedDevices();
        }
        function onCommandFailed(id, cmd, error, text) {
            root.showPassiveNotification(text, "long");
        }
        function onErrorOccurred(scope, message) {
            root.showPassiveNotification(message, "long");
        }
        function onLinkRequested() {
            root.openTelegramLink(Teleling.takeLink());
        }
    }

    Component.onCompleted: {
        resetStack();
        // A link that came in before the window existed.
        openTelegramLink(Teleling.takeLink());
        openRequestedDevices();
    }

    // The devices of the account, asked for from outside the window; waits until the chats are shown.
    function openRequestedDevices() {
        if (!Teleling.registered || shownRoot !== "chats" || !Teleling.takeDevicesRequest())
            return;
        const open = pageStack.layers.find(p => p && p.isDevicesPage === true);
        if (!open)
            openLayer("pages/DevicesPage.qml");
        else {
            while (pageStack.layers.currentItem !== open && pageStack.layers.depth > 1)
                pageStack.layers.pop();
            open.reload();
        }
    }

    // The other column while no chat is open.
    Item {
        z: -1
        anchors.fill: parent
        anchors.leftMargin: root.listWidth
        visible: root.twoColumns && !root.chatPage
        Watermark {}
    }

    // Pages are created here with an Item parent and then pushed; pushing URLs makes Kirigami create them
    // under a QtObject, which Qt reports as "not placed in the graphics scene".
    Item {
        id: pageHolder
        visible: false
    }
    // Pages this window created, in the column stack and in the layers; destroyed once they are removed.
    property var ownedPages: []
    property var ownedLayers: []

    function createPage(file, props) {
        const component = Qt.createComponent(Qt.resolvedUrl(file));
        if (component.status !== Component.Ready) {
            console.warn(component.errorString());
            return null;
        }
        return component.createObject(pageHolder, props || {});
    }

    function pushPage(file, props) {
        const page = createPage(file, props);
        navTiming.step("created");
        if (!page)
            return null;
        ownedPages = ownedPages.concat([page]);
        return pageStack.push(page);
    }

    // Kirigami's column view keeps a removed page as its own child, so the parent does not tell whose it is.
    pageStack.onPageRemoved: page => {
        if (page === spareChatPage)
            spareChatPage = null;
        if (!ownedPages.includes(page))
            return;
        ownedPages = ownedPages.filter(p => p !== page);
        page.destroy();
    }

    Connections {
        target: root.pageStack.layers
        function onDepthChanged() {
            Qt.callLater(root.cleanupLayers);
        }
    }

    function cleanupLayers() {
        const alive = [];
        for (const page of ownedLayers) {
            if (!page)
                continue;
            if (pageStack.layers.find(p => p === page))
                alive.push(page);
            else
                page.destroy();
        }
        ownedLayers = alive;
    }

    function updateRoot() {
        if (wantedRoot() !== shownRoot)
            resetStack();
    }

    function resetStack() {
        if (chatIncubator)
            chatIncubator.forceCompletion();
        if (readyChatPage) {
            readyChatPage.destroy();
            readyChatPage = null;
        }
        pageStack.layers.clear();
        pageStack.clear();
        chatPage = null;
        chatListPage = null;
        Teleling.activeThread = "";
        listMode = "full";
        shownRoot = wantedRoot();
        switch (shownRoot) {
        case "start":
            pushPage("pages/StartPage.qml");
            break;
        case "chats":
            chatListPage = pushPage("pages/ChatListPage.qml");
            prebuildChat.restart();
            break;
        default:
            pushPage("pages/WelcomePage.qml");
            // A login that still runs (the window was closed meanwhile) goes on where it was.
            if (Teleling.authStep.length > 0 && Teleling.authStep !== "phone")
                pushPage("pages/LoginPage.qml", { way: "resume" });
        }
    }

    Timer {
        id: prebuildChat
        // After the list is on screen and its pictures are loading.
        interval: 1500
        onTriggered: root.prebuildChatPage()
    }
    // Builds a chat page in time slices between frames (asynchronous incubation).
    function prebuildChatPage() {
        if (shownRoot !== "chats" || chatPage || spareChatPage || readyChatPage || chatIncubator || Teleling.perfOff("prebuild"))
            return;
        const component = Qt.createComponent(Qt.resolvedUrl("pages/ChatPage.qml"));
        if (component.status !== Component.Ready)
            return;
        const incubator = component.incubateObject(pageHolder, { threadId: "" }, Qt.Asynchronous);
        const done = () => {
            if (chatIncubator === incubator)
                chatIncubator = null;
            if (incubator.status !== Component.Ready)
                return;
            if (shownRoot === "chats" && !chatPage && !spareChatPage && !readyChatPage)
                readyChatPage = incubator.object;
            else
                incubator.object.destroy();
        };
        if (incubator.status !== Component.Loading) {
            done();
            return;
        }
        chatIncubator = incubator;
        incubator.onStatusChanged = status => {
            if (status !== Component.Loading)
                done();
        };
    }

    function openThread(thread) {
        if (!Teleling.registered || !thread)
            return;
        const info = Teleling.thread(thread);
        if (info.forum) {
            openForum(thread);
            return;
        }
        // Back leads from a topic to the topics of its forum.
        if (chatListPage)
            chatListPage.forum = info.parent || "";
        navTiming.begin(pageStack.depth < 2 || pageStack.get(1) !== chatPage ? "open chat" : "switch chat");
        pageStack.layers.clear();
        Teleling.activeThread = thread;
        if (spareChatPage && pageStack.depth === 2 && pageStack.get(1) === spareChatPage) {
            chatPage = spareChatPage;
            spareChatPage = null;
            chatPage.visible = true;
            chatPage.enter(thread);
            pageStack.currentIndex = 1;
        } else if (pageStack.depth < 2 || pageStack.get(1) !== chatPage) {
            while (pageStack.depth > 1)
                pageStack.pop();
            if (chatIncubator)
                chatIncubator.forceCompletion();
            if (readyChatPage) {
                chatPage = readyChatPage;
                readyChatPage = null;
                chatPage.enter(thread);
                ownedPages = ownedPages.concat([chatPage]);
                pageStack.push(chatPage);
            } else {
                chatPage = pushPage("pages/ChatPage.qml", { threadId: thread });
            }
        } else {
            chatPage.threadId = thread;
            pageStack.currentIndex = 1;
        }
        navTiming.step("shown");
        const autoCollapse = Teleling.settings && Teleling.settings.autoCollapseWindow !== undefined ? Teleling.settings.autoCollapseWindow : true;
        if (twoColumns && listMode === "full" && autoCollapse)
            listMode = uiSettings.collapseTo;
    }

    // Opens a chat at one of its messages (a search hit).
    function openMessage(thread, id) {
        openThread(thread);
        if (chatPage && chatPage.threadId === thread)
            chatPage.showMessage(id);
    }

    // Shows the topics of a group instead of the chats.
    function openForum(thread) {
        if (!chatListPage)
            return;
        // In two columns a topic of it stays open.
        if (chatPage && !(twoColumns && openTopicOf === thread))
            closeThread();
        pageStack.layers.clear();
        chatListPage.forum = thread;
        listMode = "full";
        if (!chatPage)
            Teleling.activeThread = thread;
    }
    // Back to the chats; in two columns an open topic stays.
    function closeForum() {
        const forum = shownForum;
        if (chatListPage)
            chatListPage.forum = "";
        if (forum && Teleling.activeThread === forum)
            Teleling.activeThread = "";
    }
    // A topic was deleted, or its group is no forum any more or was left: what showed it goes.
    Connections {
        target: Teleling
        function onCoreEvent(type, payload) {
            if (type === "thread_removed") {
                if (root.openTopicOf && [root.chatPage.threadId, root.openTopicOf].includes(payload.thread))
                    root.closeThread();
                if (root.shownForum && root.shownForum === payload.thread)
                    root.closeForum();
            } else if (type === "thread_updated" && payload.thread) {
                root.forumChanged(payload.thread);
            }
        }
    }
    // The shown forum or that of the open topic, once the user is a member of it.
    property string memberOf
    onShownForumChanged: noteMember(shownForum)
    onOpenTopicOfChanged: noteMember(openTopicOf)
    function noteMember(forum) {
        if (forum && Teleling.thread(forum).joined !== false)
            memberOf = forum;
    }
    function forumChanged(group) {
        if (group.id === shownForum || group.id === openTopicOf) {
            // The topics of a public group can also be read without joining it.
            if (!group.forum || (group.joined === false && memberOf === group.id)) {
                memberOf = "";
                if (openTopicOf === group.id)
                    closeThread();
                if (shownForum === group.id)
                    closeForum();
            } else if (group.joined !== false) {
                memberOf = group.id;
            }
        } else if (group.forum && Teleling.activeThread === group.id) {
            openForum(group.id);
        }
    }

    function closeThread() {
        pageStack.layers.clear();
        Teleling.activeThread = shownForum;
        while (pageStack.depth > 1)
            pageStack.pop();
        chatPage = null;
        listMode = "full";
        prebuildChat.restart();
    }

    // Asks before a chat is deleted, or a group or channel left; closes the chat if it is open.
    function confirmDeleteThread(thread) {
        deleteThreadDialog.thread = Teleling.thread(thread);
        deleteThreadDialog.open();
    }

    Kirigami.PromptDialog {
        id: deleteThreadDialog
        objectName: "deleteThreadDialog"
        property var thread: ({})
        readonly property bool channel: thread.kind === "channel"
        // Groups and channels are left, with or without their history on the server going away for us.
        readonly property bool leaves: (channel || thread.kind === "group") && thread.joined !== false
        readonly property bool person: thread.kind === "contact"
        function run(everyone) {
            close();
            if (Teleling.activeThread === thread.id || root.openTopicOf === thread.id)
                root.closeThread();
            if (root.shownForum === thread.id)
                root.closeForum();
            Teleling.deleteThread(thread.id, everyone);
        }
        title: !leaves ? i18nc("@title:dialog", "Delete chat?") : channel ? i18nc("@title:dialog", "Leave channel?") : i18nc("@title:dialog", "Leave group?")
        subtitle: leaves ? (channel ? i18n("You will no longer receive messages from “%1”.", thread.title || "")
                                    : i18n("You leave “%1”, and the chat is removed from your list.", thread.title || ""))
                : i18n("All messages of this chat will be deleted, on all your devices.")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: deleteThreadDialog.leaves ? i18nc("@action:button leave a group or channel", "Leave")
                    : deleteThreadDialog.person ? i18nc("@action:button", "Delete for me") : i18nc("@action:button", "Delete")
                icon.name: deleteThreadDialog.leaves ? "system-log-out" : "edit-delete"
                onTriggered: deleteThreadDialog.run(false)
            },
            Kirigami.Action {
                visible: deleteThreadDialog.person
                text: i18nc("@action:button", "Delete for both")
                icon.name: "edit-delete"
                onTriggered: deleteThreadDialog.run(true)
            }
        ]
    }

    // ---- links of Telegram (t.me, tg://): chats and messages open here, an invitation asks first, everything else
    // is left to the browser.
    function openTelegramLink(link) {
        resolveLink(link, false);
    }
    // The same for an address the user does not know yet: asks before it opens elsewhere.
    function openUnseenLink(link) {
        resolveLink(link, true);
    }
    function resolveLink(link, unseen) {
        if (!link)
            return;
        if (!Teleling.registered) {
            showPassiveNotification(i18n("Log in to Teleling first, then open the link again."), "long");
            return;
        }
        // Whoever sends a login link would get into this account.
        if (Teleling.isLoginLink(link)) {
            loginLinkDialog.open();
            return;
        }
        linkCommand.link = link;
        linkCommand.unseen = unseen;
        linkCommand.run(Teleling.resolveLink(link));
    }
    // Shows an address and opens it when the user agrees.
    function askToOpen(url) {
        linkQuestion.load().url = url;
        linkQuestion.open();
    }
    function closeLinkQuestion() {
        linkQuestion.close();
    }
    LazyPopup {
        id: linkQuestion
        objectName: "linkQuestion"
        sourceComponent: LinkDialog {
            onConfirmed: url => {
                if (/^https?:/i.test(url))
                    Teleling.openExternally(url);
                else
                    root.openTelegramLink(url);
            }
        }
    }
    PendingCommand {
        id: linkCommand
        property string link
        property bool unseen: false
        onSucceeded: data => {
            if (data.type === "thread" && data.thread) {
                if (data.id > 0)
                    root.openMessage(data.thread, data.id);
                else
                    root.openThread(data.thread);
                if (data.start && root.chatPage)
                    root.chatPage.startParameter = data.start;
            } else if (data.type === "join") {
                joinDialog.invitation = Object.assign({ link: link }, data);
                joinDialog.open();
            } else if (data.type === "login") {
                loginLinkDialog.open();
            } else if (data.type === "sticker_set" && data.title) {
                root.openLayer("pages/StickerSetPage.qml", { setName: data.title });
            } else if (/^https?:/i.test(data.url || link)) {
                if (unseen)
                    root.askToOpen(data.url || link);
                else
                    Teleling.openExternally(data.url || link);
            } else {
                root.showPassiveNotification(i18n("Teleling cannot open this kind of link."), "long");
            }
        }
    }
    Kirigami.PromptDialog {
        id: joinDialog
        objectName: "joinDialog"
        property var invitation: ({})
        title: i18nc("@title:dialog", "Join?")
        subtitle: invitation.member_count > 0
                  ? i18ncp("%2 a group or channel", "“%2”, %1 member", "“%2”, %1 members", invitation.member_count, invitation.title || "")
                  : i18nc("name of a group or channel", "“%1”", invitation.title || "")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: i18nc("@action:button", "Join")
                icon.name: "list-add-user"
                onTriggered: {
                    const v = joinDialog.invitation;
                    joinDialog.close();
                    joinCommand.thread = v.thread || "";
                    joinCommand.run(v.thread ? Teleling.joinThread(v.thread) : Teleling.joinLink(v.url || v.link));
                }
            }
        ]
    }
    PendingCommand {
        id: joinCommand
        property string thread
        onSucceeded: data => root.openThread(data.thread || thread)
    }

    Kirigami.PromptDialog {
        id: loginLinkDialog
        objectName: "loginLinkDialog"
        title: i18nc("@title:dialog", "This link logs somebody in")
        subtitle: i18n("Whoever gave you this link would get full access to your account. Teleling does not open it. To log in a device of your own, scan the code it shows under Settings, Devices.")
        standardButtons: Kirigami.Dialog.Close
    }

    // ---- notices of Telegram, one after the other: changed terms of service, then messages about the account.
    readonly property bool wantsTerms: Teleling.registered && visible && !!Teleling.terms.id
    onWantsTermsChanged: wantsTerms ? termsDialog.open() : termsDialog.close()
    Kirigami.PromptDialog {
        id: termsDialog
        objectName: "termsDialog"
        readonly property int minAge: Teleling.terms.min_age || 0
        title: i18nc("@title:dialog", "New terms of service")
        onClosed: if (root.wantsTerms && !termsCommand.busy) Teleling.dismissTerms()
        ColumnLayout {
            spacing: Kirigami.Units.largeSpacing
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: Text.StyledText
                text: Style.richText(Teleling.terms.body || "", [], Teleling.terms.styles || [], true)
                onLinkActivated: link => Teleling.openExternally(link)
            }
            TouchCheckBox {
                id: termsAge
                objectName: "termsAge"
                visible: termsDialog.minAge > 0
                text: i18ncp("@option:check", "I am at least %1 year old", "I am at least %1 years old", termsDialog.minAge)
            }
            // Refusing means deleting the account; that is asked for on its own page.
            SideButton {
                objectName: "termsRefuse"
                text: i18nc("@action:button", "I do not agree…")
                onClicked: {
                    termsDialog.close();
                    root.openLayer("pages/DeleteAccountPage.qml", { refusedTerms: true });
                }
            }
        }
        standardButtons: Kirigami.Dialog.NoButton
        customFooterActions: [
            Kirigami.Action {
                text: i18nc("@action:button", "Later")
                onTriggered: termsDialog.close()
            },
            Kirigami.Action {
                enabled: (termsDialog.minAge <= 0 || termsAge.checked) && !termsCommand.busy
                icon.name: "dialog-ok"
                text: i18nc("@action:button", "Agree")
                onTriggered: {
                    termsCommand.run(Teleling.account("terms_accept", { id: Teleling.terms.id }));
                    termsDialog.close();
                }
            }
        ]
    }
    PendingCommand {
        id: termsCommand
        onSucceeded: Teleling.dismissTerms()
        onFailed: Teleling.dismissTerms()
    }

    readonly property bool wantsNotice: visible && !wantsTerms && !!Teleling.serviceNotice.body
    onWantsNoticeChanged: if (wantsNotice) noticeDialog.open()
    Kirigami.PromptDialog {
        id: noticeDialog
        objectName: "noticeDialog"
        title: i18nc("@title:dialog", "Message from Telegram")
        onClosed: {
            if (root.wantsTerms)
                return;
            Teleling.dismissServiceNotice();
            if (root.wantsNotice)
                Qt.callLater(open);
        }
        QQC2.Label {
            wrapMode: Text.Wrap
            textFormat: Text.StyledText
            text: Style.richText(Teleling.serviceNotice.body || "", [], Teleling.serviceNotice.styles || [], true)
            onLinkActivated: link => Teleling.openLink(link)
        }
        standardButtons: Kirigami.Dialog.Close
    }

    // The chat with a person, also when there is none yet.
    function openChatWith(user) {
        chatCommand.run(Teleling.chatWith(user));
    }
    PendingCommand {
        id: chatCommand
        onSucceeded: data => root.openThread(data.thread)
    }

    function openDetails(thread) {
        return openLayer("pages/ChatDetailsPage.qml", { threadId: thread });
    }

    // Who wrote something: a person's details (also without a chat), the own profile, or those of the chat or channel
    // that writes in its own name. group: where they were tapped, for their role there.
    function openPerson(author, group) {
        const chat = Teleling.threadOfAuthor(author);
        if (chat)
            return openDetails(chat);
        if (author === Teleling.user)
            return openLayer("pages/ProfilePage.qml");
        return openLayer("pages/ChatDetailsPage.qml", { userId: author, groupId: group || "" });
    }

    // Full-window pages (settings, profile, new chat, ...).
    function openLayer(file, props) {
        navTiming.begin("open " + file.replace(/^.*\//, "").replace(/\.qml$/, ""));
        const page = createPage(file, props);
        navTiming.step("created");
        if (!page)
            return null;
        ownedLayers = ownedLayers.concat([page]);
        // As Kirigami's pushDialogLayer does: on mobile a layer page otherwise falls back to the Titles style, whose
        // header leaves out the page actions, while the footer that would carry them stays off for a ToolBar row.
        page.globalToolBarStyle = pageStack.globalToolBar.style;
        return pageStack.layers.push(page);
    }

    function toggleList() {
        listMode = listMode === "full" ? (uiSettings.collapseTo === "full" ? "rail" : uiSettings.collapseTo) : "full";
    }

    function addRecentEmoji(emoji) {
        let list = (uiSettings.recentEmojis || []).filter(e => e !== emoji);
        list.unshift(emoji);
        uiSettings.recentEmojis = list.slice(0, 24);
    }

    // No more sponsored messages anywhere (AdActions)
    signal adsHidden()

    // Brief confirmation of what the user just did ("Copied"): two seconds, above the message field of a shown chat.
    // Kirigami's passive notifications (errors, hints) sit at the bottom of the window, over that field, for seconds.
    // Also for what a bot answers: longer texts stay longer.
    function showConfirmation(text) {
        const chatShown = chatPage && chatPage.footer && pageStack.layers.depth <= 1
            && (twoColumns || pageStack.currentItem === chatPage);
        const overlay = confirmation.parent;
        const bottom = chatShown ? chatPage.footer.mapToItem(overlay, 0, 0).y : overlay.height;
        confirmation.text = Style.plain(text);
        confirmation.timeout = Math.max(2000, text.length * 60);
        confirmation.y = Math.round(bottom - confirmation.implicitHeight - Kirigami.Units.gridUnit);
        confirmation.open();
    }
    QQC2.ToolTip {
        id: confirmation
        objectName: "confirmation"
        parent: QQC2.Overlay.overlay
        delay: 0
        timeout: 2000
        width: Math.min(implicitWidth, parent.width - 2 * Kirigami.Units.gridUnit)
        x: Math.round((parent.width - width) / 2)
    }

    // ---- Preview hooks for the screenshot tool (tests/ui), which sets previewHooks on a window over the demo core.
    // Off in the app: some states run real commands (login).
    property bool previewHooks: false
    function preview(state, arg) {
        if (!previewHooks)
            return false;
        if (chatPage) {
            chatPage.closePopups();
            chatPage.clearSelection();
        }
        joinDialog.close();
        closeLinkQuestion();
        loginLinkDialog.close();
        noticeDialog.close();
        confirmation.close();
        // Hints of an earlier state would show in the next ones.
        for (let i = 0; i < 10; ++i)
            hidePassiveNotification();
        pageStack.layers.clear();
        if (!Teleling.registered)
            resetStack();
        if (Teleling.registered) {
            if (chatListPage) {
                if (state !== "back")
                    closeForum();
                chatListPage.showArchive = state === "archive";
                chatListPage.previewSearch(state === "listsearch" ? arg : "");
            }
            if (pageStack.depth > 1 && state !== "chat" && state !== "back" && !state.startsWith("menu") && state !== "whoreacted" && state !== "select" && state !== "details" && state !== "person" && state !== "reactions" && state !== "search" && state !== "forward" && state !== "copied" && state !== "say" && state !== "botbutton")
                closeThread();
        }
        switch (state) {
        case "chatlist":
            listMode = "full";
            return true;
        case "back":
            // As the back button of a chat: back to the list, the page stays for the next chat.
            pageStack.goBack();
            return true;
        case "listsearch":
            // arg: text for the search in the chat list
            listMode = "full";
            return arg.length > 0;
        case "chat":
            openThread(arg);
            return true;
        case "chat-list-open":
            openThread(arg);
            listMode = "full";
            return true;
        case "menu":
            openThread(arg);
            return chatPage ? chatPage.previewMenu(false) : false;
        case "menu-newest":
        case "menu-middle":
        case "menu-oldest":
            // The menu on the newest, middle or topmost message on screen.
            openThread(arg);
            return chatPage ? chatPage.previewMenu(false, state.substring(5)) : false;
        case "whoreacted":
            // Who reacted to the newest message on screen with reactions.
            openThread(arg);
            return chatPage ? chatPage.previewReactions() : false;
        case "select":
            // Selecting: the two newest messages with a menu.
            openThread(arg);
            return chatPage ? chatPage.previewSelect() : false;
        case "reactions":
            openThread(arg);
            return chatPage ? chatPage.previewMenu(true) : false;
        case "details":
            openThread(arg);
            openDetails(arg);
            return true;
        case "members":
            openLayer("pages/GroupMembersPage.qml", { threadId: arg });
            return true;
        case "person": {
            // A member of the group arg.
            const member = ((Teleling.group(arg) || {}).members || []).find(m => m.user !== Teleling.user);
            if (!member)
                return false;
            openThread(arg);
            openPerson(member.user, arg);
            return true;
        }
        case "ad":
        case "admenu":
            openThread(arg);
            return chatPage ? chatPage.previewAd(state === "admenu") : false;
        case "forward":
            openThread(arg);
            return chatPage ? chatPage.previewForward() : false;
        case "topicmenu":
            // The menu of the second topic of the forum arg.
            openThread(arg);
            return chatListPage.previewTopicMenu(1);
        case "forwardforum":
            // Choosing one of the topics of the forum arg.
            openLayer("pages/ForwardPage.qml", { forum: arg });
            return true;
        case "join":
            joinDialog.invitation = { title: "Sunshine allotments", member_count: 48, url: "https://t.me/+demo" };
            joinDialog.open();
            return true;
        case "profile":
            openLayer("pages/ProfilePage.qml");
            return true;
        case "settings":
            openLayer("pages/SettingsPage.qml");
            return true;
        case "page":
            // arg: a page about the account; "PasswordForm-set" opens it in that mode
            return openLayer("pages/" + arg.replace(/-.*/, "") + "Page.qml", arg.includes("-") ? { mode: arg.replace(/.*-/, "") } : {}) !== null;
        case "privacy":
            return openLayer("pages/PrivacyRulePage.qml", { title: i18nc("privacy: who sees it", "Last seen and online"), rule: { key: arg || "last_seen", value: "contacts", allow: [], deny: [] } }) !== null;
        case "loginlink":
            loginLinkDialog.open();
            return true;
        case "notice":
            // new_session, terms or service_notice arrived just before
            return true;
        case "newchat":
            // arg: text for the search field, or "end" to scroll to the end of the list
            openLayer("pages/NewChatPage.qml", arg && arg !== "end" ? { initialQuery: arg } : {});
            if (arg === "end" && pageStack.layers.currentItem)
                pageStack.layers.currentItem.flickable.contentY = Math.max(0, pageStack.layers.currentItem.flickable.contentHeight - pageStack.layers.currentItem.flickable.height);
            return true;
        case "archive":
            if (chatListPage)
                chatListPage.showArchive = true;
            return true;
        case "say":
            // In the open chat: sends arg.
            return chatPage ? chatPage.previewSay(arg) : false;
        case "botbutton":
            // In the open chat: presses "<row>-<column>" below the newest message with buttons.
            return chatPage ? chatPage.previewButton(arg) : false;
        case "commands":
        case "mention":
        case "voice":
            openThread(arg);
            return chatPage ? chatPage.previewComposer(state) : false;
        case "stickers":
        case "gifs":
        case "sendmenu":
        case "attachmenu":
        case "location":
        case "schedule":
            // A menu, picker or dialog of the message field in the chat arg.
            openThread(arg);
            return chatPage ? chatPage.previewComposer(state) : false;
        case "scheduled":
            return openLayer("pages/ScheduledPage.qml", { threadId: arg }) !== null;
        case "newpoll":
            return openLayer("pages/PollPage.qml", { threadId: arg }) !== null;
        case "stickerset":
            return openLayer("pages/StickerSetPage.qml", { setName: arg }) !== null;
        case "search":
            openThread(arg);
            return chatPage ? chatPage.previewSearch("meeting point") : false;
        case "copied":
            openThread(arg);
            showConfirmation(i18n("Copied"));
            return true;
        case "starting":
        case "dberror":
        case "keyerror":
            return shownRoot === "start";
        case "welcome":
        case "login":
            // From the welcome page, also when a login page of an earlier state is still open.
            while (pageStack.depth > 1)
                pageStack.pop();
            if (pageStack.currentItem && pageStack.currentItem.previewStep)
                return pageStack.currentItem.previewStep(state, arg);
            return false;
        }
        return false;
    }
}
