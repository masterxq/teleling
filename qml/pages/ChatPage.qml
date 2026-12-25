// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// One conversation.
Kirigami.Page {
    id: page

    property string threadId
    property var thread: ({})
    readonly property var win: applicationWindow()
    readonly property bool isGroup: thread.kind === "group"
    // The topic of a forum, else null. Its members, and blocking or joining, belong to the group.
    readonly property var topic: thread.topic || null
    readonly property string groupId: isGroup ? thread.parent || threadId : ""
    readonly property string forumTitle: topic ? forum.title || "" : ""
    property var forum: ({})
    onTopicChanged: forum = topic ? Teleling.thread(thread.parent) : {}
    readonly property bool isChannel: thread.kind === "channel"
    readonly property bool isSelf: thread.kind === "self"
    readonly property string displayTitle: thread.title || ""
    readonly property bool isMember: thread.joined !== false
    // Where nothing can be sent (channels, restricted groups, blocked people) there is no message field.
    readonly property bool canWrite: Teleling.registered && isMember && !thread.blocked
                                     && (thread.can_send !== false || sendKinds.some(k => (thread.can || {})[k] === true))
    readonly property var sendKinds: ["image", "video", "audio", "voice", "file", "sticker", "gif", "poll", "location"]
    // Channels and groups can forbid to copy, save and forward.
    readonly property bool canSave: thread.can_save !== false
    // Message the menu is open for (model row data).
    property var menuMessage: null
    // What may be done with it (Teleling.requestProperties).
    property var menuProperties: ({})
    // Selected messages (model row data, in the order they were selected); selecting while there is one.
    property var selection: []
    readonly property bool selecting: selection.length > 0
    // Search in the chat: ids of the hits newest first, current hit index; searchNext continues.
    property bool searching: false
    property string searchQuery: ""
    property var searchHits: []
    property int searchIndex: -1
    property string searchNext: ""

    function openSearch() {
        searching = true;
        Qt.callLater(() => searchField.forceActiveFocus());
    }
    function closeSearch() {
        searching = false;
        searchQuery = "";
        searchHits = [];
        searchIndex = -1;
        searchNext = "";
        searchCommand.commandId = -1;
        if (typeof searchField !== "undefined" && searchField)
            searchField.text = "";
    }

    // Preview tool: mention suggestions, voice recording.
    function previewComposer(what) {
        if (what === "mention")
            composer.previewType("@Be");
        else if (what === "commands")
            composer.previewType("/");
        else if (what !== "recording")
            return composer.previewOpen(what);
        else
            composer.recordVoice();
        return true;
    }

    // Preview tool: search for text.
    function previewSearch(text) {
        openSearch();
        searchField.text = text;
        runSearch(text);
        return true;
    }
    function runSearch(text) {
        searchQuery = text.trim();
        searchHits = [];
        searchIndex = -1;
        searchNext = "";
        searchCommand.commandId = -1;
        if (searchQuery.length > 0)
            searchCommand.run(Teleling.search(searchQuery, threadId));
    }
    PendingCommand {
        id: searchCommand
        onSucceeded: data => {
            const first = page.searchHits.length === 0;
            page.searchHits = page.searchHits.concat((data.messages || []).map(m => m.id));
            page.searchNext = data.next || "";
            if (first)
                page.searchIndex = page.searchHits.length > 0 ? 0 : -1;
            else if (page.searchIndex < page.searchHits.length - 1)
                ++page.searchIndex;
            page.showHit();
        }
    }
    function showHit() {
        if (searchIndex >= 0 && searchIndex < searchHits.length)
            showMessage(searchHits[searchIndex]);
    }
    // Scrolls to a message and flashes it (search hits).
    function showMessage(id) {
        settleTimer.stop();
        // after pending layout work (a freshly opened chat scrolls to the newest message first)
        Qt.callLater(() => {
            settleTimer.stop();
            page.jumpTo(id);
        });
    }
    // older = up in the chat
    function nextHit(older) {
        if (searchHits.length === 0)
            return;
        if (older && searchIndex === searchHits.length - 1) {
            if (searchNext.length > 0 && !searchCommand.busy)
                searchCommand.run(Teleling.search(searchQuery, threadId, searchNext));
            return;
        }
        searchIndex = older ? Math.min(searchHits.length - 1, searchIndex + 1) : Math.max(0, searchIndex - 1);
        showHit();
    }

    // The system back ends the selection, closes the search, puts the keyboard of a bot away, then drops a reply or an
    // edit being written, before it leaves the chat.
    SystemBack {
        objectName: "chatSystemBack"
        active: page.isCurrentPage && (page.selecting || page.searching || composer.keyboardOpen || composer.editing !== null || composer.replyTo !== null)
        onTriggered: {
            if (page.selecting)
                page.clearSelection();
            else if (page.searching)
                page.closeSearch();
            else if (composer.keyboardOpen)
                composer.hideKeyboard();
            else
                composer.cancel();
        }
    }
    Shortcut {
        sequences: [StandardKey.Cancel]
        enabled: page.visible && page.selecting
        onActivated: page.clearSelection()
    }

    // ---- selection
    function toggleSelected(row) {
        const m = messages.get(row);
        if (!m || !m.id)
            return;
        selection = selection.some(s => s.id === m.id) ? selection.filter(s => s.id !== m.id) : selection.concat([m]);
    }
    function clearSelection() {
        selection = [];
    }
    function copySelection() {
        const texts = selection.slice().sort((a, b) => a.id - b.id).filter(m => (m.body || "").length > 0).map(m => m.body);
        Teleling.copyToClipboard(texts.join("\n"));
        win.showConfirmation(i18n("Copied"));
        clearSelection();
    }
    // The ids of messages (model row data), the parts of albums included.
    function idsOf(list) {
        return list.reduce((ids, m) => ids.concat(m.ids || [m.id]), []).sort((a, b) => a - b);
    }
    function forward(list) {
        const layer = win.openLayer("pages/ForwardPage.qml", { fromThread: threadId, ids: idsOf(list) });
        if (layer)
            layer.forwarded.connect(clearSelection);
        return layer;
    }

    // Asks how to delete messages (model row data). For whom that is possible differs per message and chat: the core
    // is asked first.
    property var deleteTargets: []
    property var deleteChecks: ({})
    function askDelete(list) {
        deleteTargets = list;
        const checks = {};
        for (const m of list) {
            const id = Teleling.requestProperties(threadId, m.id);
            Teleling.claim(id);
            checks[id] = null;
        }
        deleteChecks = checks;
    }
    Connections {
        target: Teleling
        enabled: page.deleteTargets.length > 0
        function onCommandFinished(id, ok, error, data) {
            if (page.deleteChecks[id] === undefined)
                return;
            // Without an answer only the own copy is offered.
            page.deleteChecks[id] = ok ? data : { can_delete_me: true, can_delete_all: false };
            const answers = Object.values(page.deleteChecks);
            if (answers.some(a => a === null))
                return;
            const dialog = deleteDialog.load();
            dialog.targets = page.deleteTargets;
            dialog.forMe = answers.every(a => a.can_delete_me);
            dialog.forEveryone = answers.every(a => a.can_delete_all);
            page.deleteTargets = [];
            page.deleteChecks = {};
            deleteDialog.open();
        }
    }

    Shortcut {
        sequences: [StandardKey.Find]
        enabled: page.visible
        onActivated: page.openSearch()
    }

    // Above the messages: the search. (Its own condition: an item in a hidden parent reads as invisible, the header
    // would stay hidden.)
    header: ColumnLayout {
        spacing: 0
        visible: page.searching
        height: visible ? implicitHeight : 0

        QQC2.ToolBar {
            id: searchBar
            Layout.fillWidth: true
            visible: page.searching
            contentItem: RowLayout {
                spacing: Kirigami.Units.smallSpacing
                Kirigami.SearchField {
                    id: searchField
                    Layout.fillWidth: true
                    placeholderText: i18nc("@info:placeholder", "Search in this chat")
                    delaySearch: true
                    onAccepted: page.runSearch(text)
                    Keys.onEscapePressed: page.closeSearch()
                    Keys.onUpPressed: page.nextHit(true)
                    Keys.onDownPressed: page.nextHit(false)
                }
                QQC2.Label {
                    visible: page.searchQuery.length > 0
                    font.pointSize: Style.smallPt
                    color: Kirigami.Theme.disabledTextColor
                    text: page.searchHits.length === 0 ? (searchCommand.busy ? i18nc("search in chat", "Searching…") : i18nc("search in chat", "No results"))
                                                       : i18nc("search hit %1 of %2", "%1/%2", page.searchIndex + 1,
                                                               page.searchHits.length + (page.searchNext.length > 0 ? "+" : ""))
                }
                QQC2.ToolButton {
                    implicitWidth: Style.touchTarget
                    implicitHeight: Style.touchTarget
                    icon.name: "go-up"
                    display: QQC2.AbstractButton.IconOnly
                    text: i18nc("@action:button", "Older result")
                    enabled: page.searchIndex >= 0 && (page.searchIndex < page.searchHits.length - 1 || page.searchNext.length > 0)
                    onClicked: page.nextHit(true)
                }
                QQC2.ToolButton {
                    implicitWidth: Style.touchTarget
                    implicitHeight: Style.touchTarget
                    icon.name: "go-down"
                    display: QQC2.AbstractButton.IconOnly
                    text: i18nc("@action:button", "Newer result")
                    enabled: page.searchIndex > 0
                    onClicked: page.nextHit(false)
                }
                QQC2.ToolButton {
                    implicitWidth: Style.touchTarget
                    implicitHeight: Style.touchTarget
                    icon.name: "dialog-close"
                    display: QQC2.AbstractButton.IconOnly
                    text: i18nc("@action:button", "Close search")
                    onClicked: page.closeSearch()
                }
            }
        }
    }

    title: displayTitle
    padding: 0
    Kirigami.ColumnView.fillWidth: true
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    function reloadThread() {
        thread = Teleling.thread(threadId);
    }

    // ---- sponsored message: below the posts of a channel, above the messages of a bot. Its answer may come at any time and
    // must not move what is being read.
    property var ad: null
    // It could not be asked for, usually without a connection.
    property bool adMissed: false
    readonly property bool inFront: visible && (win.twoColumns || isCurrentPage)
    readonly property bool hasAds: isChannel || thread.kind === "bot"
    onHasAdsChanged: Qt.callLater(loadAd)
    function loadAd() {
        dropAd();
        if (hasAds && threadId.length > 0 && Teleling.registered)
            adCommand.run(Teleling.request("ads_load", { thread: threadId }));
    }
    function dropAd() {
        adCommand.commandId = -1;
        adMissed = false;
        ad = null;
    }
    PendingCommand {
        id: adCommand
        // Without an ad the chat is as always.
        handlesErrors: true
        onSucceeded: data => page.ad = data.ad && data.ad.thread === page.threadId ? data.ad : null
        onFailed: page.adMissed = true
    }
    Connections {
        target: Teleling
        enabled: page.adMissed
        function onConnectionChanged() {
            if (Teleling.connectionState === "online")
                page.loadAd();
        }
    }
    AdActions {
        id: adActions
        threadId: page.threadId
        onGone: page.dropAd()
    }

    // ---- bots
    // The parameter of the link that led here (link_resolve): the bot gets it with the button "Start".
    property string startParameter
    readonly property bool needsStart: thread.kind === "bot" && canWrite
                                       && (startParameter.length > 0
                                           || (messages.count === 0 && (!(thread.last_id > 0) || (!messages.loading && !messages.hasOlder && messages.loadError.length === 0))))
    BotActions {
        id: bots
        thread: page.thread
    }
    // The keyboard is offered once for each message that brings one: opened, or as the reply the bot asks for.
    readonly property var keyboard: canWrite && !needsStart && thread.keyboard ? thread.keyboard : null
    readonly property string keyboardKey: keyboard ? thread.id + ":" + keyboard.message_id : ""
    onKeyboardKeyChanged: Qt.callLater(offerKeyboard)
    function offerKeyboard() {
        // Not in the hidden page of a chat that was left; enter() catches up on it.
        if (win.chatPage !== page || !keyboard || composer.editing || composer.replyTo || !composer.empty)
            return;
        if (keyboard.force_reply) {
            const row = messages.indexOfId(keyboard.message_id);
            composer.replyTo = row >= 0 ? messages.get(row) : { id: keyboard.message_id, author_name: displayTitle };
        } else if (win.hiddenKeyboards[threadId] !== keyboard.message_id && !Qt.inputMethod.visible) {
            composer.openKeyboard();
        }
    }
    function sendStart() {
        startCommand.run(Teleling.request("bot_start", startParameter ? { thread: threadId, parameter: startParameter } : { thread: threadId }));
    }
    PendingCommand {
        id: startCommand
        onSucceeded: page.startParameter = ""
    }
    // Preview tool: a button of the newest message with some, "<row>-<column>"; a message to the bot.
    function previewButton(place) {
        const [row, column] = place.split("-").map(Number);
        for (let i = 0; i < messages.count; ++i) {
            const m = messages.get(i);
            if ((m.buttons || []).length > 0) {
                bots.press(m.id, row, column, m.buttons[row][column]);
                return true;
            }
        }
        return false;
    }
    function previewSay(text) {
        composer.text = text;
        composer.send();
        return true;
    }

    onThreadIdChanged: {
        if (composer.threadId === threadId)
            return;
        closeSearch();
        clearSelection();
        composer.storeDraft();
        adActions.closePopups();
        dropAd();
        startParameter = "";
        startCommand.commandId = -1;
        reloadThread();
        Qt.callLater(loadAd);
        composer.load(threadId, thread.draft || "");
        markReadTimer.restart();
    }
    Component.onCompleted: {
        settleTimer.restart();
        reloadThread();
        Qt.callLater(loadAd);
        composer.load(threadId, thread.draft || "");
    }
    Component.onDestruction: {
        composer.storeDraft();
    }

    // The window keeps this page, hidden, after the chat was left (leave) and shows the next chat in it (enter).
    function leave() {
        closeSearch();
        clearSelection();
        closePopups();
        dropAd();
        composer.storeDraft();
        // Ends typing, a reply or edit and a running voice recording; the draft stays.
        composer.load(threadId, composer.editing ? "" : composer.text);
        startParameter = "";
        startCommand.commandId = -1;
        bots.reset();
    }
    function enter(thread) {
        if (thread !== threadId) {
            threadId = thread;
            return;
        }
        reloadThread();
        Qt.callLater(loadAd);
        bots.reload();
        Qt.callLater(offerKeyboard);
        list.toNewest();
        settleTimer.restart();
        markReadTimer.restart();
    }

    Connections {
        target: Teleling
        function onCoreEvent(type, payload) {
            if (type === "thread_updated" && payload.thread && payload.thread.id === page.threadId)
                page.reloadThread();
        }
        // Names from the phone book
        function onContactsChanged() {
            page.reloadThread();
        }
        function onWindowActiveChanged() {
            markReadTimer.restart();
        }
        function onComposerFocusRequested(thread) {
            if (thread === page.threadId)
                Qt.callLater(composer.focusInput);
        }
    }

    // Read receipts go out when the newest messages are on screen in an active window.
    Timer {
        id: markReadTimer
        interval: 600
        onTriggered: {
            if (Teleling.windowActive && page.visible && list.atNewest && list.newestInView())
                messages.markRead();
        }
    }

    titleDelegate: RowLayout {
        Layout.fillWidth: true
        spacing: Kirigami.Units.smallSpacing

        // ---- while selecting: end the selection, how many, copy, forward, delete
        QQC2.ToolButton {
            objectName: "endSelectionButton"
            visible: page.selecting
            implicitWidth: Style.touchTarget
            implicitHeight: Style.touchTarget
            icon.name: "dialog-close"
            display: QQC2.AbstractButton.IconOnly
            text: i18nc("@action:button", "End selection")
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered
            onClicked: page.clearSelection()
        }
        QQC2.Label {
            objectName: "selectionCount"
            visible: page.selecting
            Layout.fillWidth: true
            text: i18ncp("messages selected", "%1 selected", "%1 selected", page.selection.length)
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        QQC2.ToolButton {
            visible: page.selecting && page.canSave && page.selection.some(m => (m.body || "").length > 0 && m.can_save !== false)
            implicitWidth: Style.touchTarget
            implicitHeight: Style.touchTarget
            icon.name: "edit-copy"
            display: QQC2.AbstractButton.IconOnly
            text: i18nc("@action:button", "Copy text")
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered
            onClicked: page.copySelection()
        }
        QQC2.ToolButton {
            objectName: "forwardSelectionButton"
            visible: page.selecting && page.canSave
            implicitWidth: Style.touchTarget
            implicitHeight: Style.touchTarget
            icon.name: "mail-forward"
            display: QQC2.AbstractButton.IconOnly
            text: i18nc("@action:button", "Forward")
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered
            onClicked: page.forward(page.selection)
        }
        QQC2.ToolButton {
            objectName: "deleteSelectionButton"
            visible: page.selecting
            implicitWidth: Style.touchTarget
            implicitHeight: Style.touchTarget
            icon.name: "edit-delete"
            display: QQC2.AbstractButton.IconOnly
            text: i18nc("@action:button", "Delete")
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered
            onClicked: page.askDelete(page.selection)
        }

        // ---- otherwise: chat list, title, search
        QQC2.ToolButton {
            implicitWidth: Style.touchTarget
            implicitHeight: Style.touchTarget
            visible: !page.selecting && page.win.twoColumns
            icon.name: page.win.listMode === "full" ? "sidebar-collapse-left" : "sidebar-expand-left"
            display: QQC2.AbstractButton.IconOnly
            text: page.win.listMode === "full" ? i18nc("@action:button", "Hide chat list") : i18nc("@action:button", "Show chat list")
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered
            onClicked: page.win.toggleList()
        }

        QQC2.AbstractButton {
            visible: !page.selecting
            Layout.fillWidth: true
            Layout.fillHeight: true
            onClicked: page.win.openDetails(page.threadId)
            Accessible.name: i18nc("@action:button", "Chat details")
            contentItem: RowLayout {
                spacing: Kirigami.Units.largeSpacing
                ThreadAvatar {
                    Layout.preferredWidth: Math.round(Kirigami.Units.gridUnit * 2)
                    Layout.preferredHeight: Layout.preferredWidth
                    key: page.threadId
                    kind: page.thread.kind || "contact"
                    path: page.thread.avatar || ""
                    name: page.displayTitle
                    topic: page.topic
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing
                        QQC2.Label {
                            Layout.fillWidth: true
                            Layout.maximumWidth: Math.ceil(implicitWidth)
                            text: page.displayTitle
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                            maximumLineCount: 1
                        }
                        VerifiedBadge {
                            visible: !!page.thread.verified
                        }
                        Kirigami.Icon {
                            visible: !!page.thread.muted
                            source: "notifications-disabled"
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: implicitWidth
                            color: Kirigami.Theme.disabledTextColor
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                    }
                    QQC2.Label {
                        objectName: "chatSubtitle"
                        Layout.fillWidth: true
                        visible: text.length > 0
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        font.pointSize: Style.smallPt
                        color: messages.typingNames.length > 0 || page.thread.online ? Style.accentText : Kirigami.Theme.disabledTextColor
                        text: {
                            const t = messages.typingNames;
                            if (t.length === 1)
                                return page.isGroup ? i18nc("%1 is a name", "%1 is typing…", t[0]) : i18n("typing…");
                            if (t.length > 1)
                                return i18n("%1 people are typing…", t.length);
                            const t0 = page.thread;
                            if (page.topic)
                                return page.forumTitle;
                            if (page.isGroup)
                                return t0.member_count > 0 ? i18np("%1 member", "%1 members", t0.member_count) : "";
                            if (page.isChannel)
                                return t0.member_count > 0 ? i18np("%1 subscriber", "%1 subscribers", t0.member_count) : i18nc("kind of chat", "Channel");
                            if (t0.kind === "bot")
                                return i18nc("kind of chat", "Bot");
                            if (page.isSelf)
                                return "";
                            return Teleling.formatLastSeen(t0);
                        }
                    }
                }
            }
        }

        QQC2.ToolButton {
            visible: !page.selecting
            implicitWidth: Style.touchTarget
            implicitHeight: Style.touchTarget
            icon.name: "search"
            display: QQC2.AbstractButton.IconOnly
            text: i18nc("@action:button", "Search in chat")
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered
            onClicked: page.searching ? page.closeSearch() : page.openSearch()
        }
    }

    MessageModel {
        id: messages
        thread: page.threadId
        onModelReset: {
            Qt.callLater(() => list && list.toNewest());
            settleTimer.restart();
        }
        // The one place that follows new messages: our own (whatever was sent: text, voice note, a reply) always brings the list to it, also when scrolled up or opened at an
        // old message; others' only while the newest is on screen. It stays there while the new row settles.
        onMessageAdded: outgoing => {
            if (outgoing || list.atNewest) {
                if (outgoing)
                    list.toNewest();
                else
                    list.stay();
                settleTimer.restart();
            }
            markReadTimer.restart();
        }
        onLoadingChanged: Qt.callLater(list.fillUp)
        onLocated: (id, row) => {
            if (id !== page.jumpTarget)
                return;
            page.jumpTarget = 0;
            page.showRow(row);
        }
    }
    // The message being looked for in the older ones, 0 for none.
    property real jumpTarget: 0

    // Images load asynchronously and change heights; stay at the newest message meanwhile.
    Timer {
        id: settleTimer
        interval: 250
        repeat: true
        property int runs: 0
        onRunningChanged: if (running) runs = 0
        onTriggered: {
            list.stay();
            if (++runs >= 4)
                stop();
        }
    }

    // ---- messages
    Watermark {}

    AdBar {
        id: adBar
        width: parent.width
        ad: page.isChannel ? null : page.ad
        actions: adActions
        seen.view: page
        seen.shown: visible && page.inFront
    }

    ListView {
        id: list
        objectName: "messageList"
        anchors.fill: parent
        // The list keeps its lower end when it shrinks: no message moves when the bar appears.
        anchors.topMargin: adBar.height
        // The rows come once the list has its size. Laid out at a height of zero or less, while the page is being
        // built, the view would lose track of them and stay empty until it is moved.
        property bool sized: false
        model: sized ? messages : null
        verticalLayoutDirection: ListView.BottomToTop
        clip: true
        cacheBuffer: Kirigami.Units.gridUnit * 30
        boundsBehavior: Flickable.StopAtBounds
        // With few messages the view reaches above them; the list does not count that in once there is a lower margin.
        topMargin: Math.max(Kirigami.Units.largeSpacing, adCard.shown ? height - contentHeight : 0)
        // The ad lies below the newest message in the margin, which positionViewAtBeginning() leaves out: only scrolling on
        // shows it.
        bottomMargin: adCard.shown ? adCard.height + Kirigami.Units.largeSpacing : 0
        // The lower end of the messages, and how far the view was scrolled past it.
        readonly property real end: headerItem ? headerItem.y + headerItem.height : 0
        property real knownEnd: 0
        property real past: 0
        function toNewest() {
            past = 0;
            centerTimer.stop();
            positionViewAtBeginning();
            knownEnd = end;
        }
        // At the newest message, or as far past it as before.
        function stay() {
            const kept = adCard.shown ? past : 0;
            toNewest();
            if (kept > 0) {
                contentY = end + kept - height;
                past = kept;
            }
        }
        function stayUnlessMoved() {
            if (adCard.shown && atNewest && !moving && !dragging)
                stay();
            else
                knownEnd = end;
        }
        onEndChanged: Qt.callLater(stayUnlessMoved)
        // Not when only an ad is on screen.
        function newestInView() {
            return end > contentY;
        }
        QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
        // True while the newest message is (nearly) on screen.
        property bool atNewest: true
        function updateAtNewest() {
            const it = itemAtIndex(0);
            atNewest = count === 0 || (it !== null && it.y + it.height <= contentY + height + Kirigami.Units.gridUnit * 2);
        }
        onContentYChanged: {
            if (end === knownEnd)
                past = Math.max(0, contentY + height - end);
            updateAtNewest();
            if (nearTop())
                Qt.callLater(fillUp);
        }
        onCountChanged: Qt.callLater(updateAtNewest)
        // Whether the list stays with the newest message when its size changes: set when the newest is reached,
        // cleared when the user scrolls away or a search hit is shown. A smaller view (the keyboard opens, e.g. when
        // a dialog gives the focus back to the input field) would otherwise cut the newest message off.
        property bool followNewest: true
        onMovementEnded: followNewest = atNewest
        onHeightChanged: {
            if (height <= 0)
                return;
            sized = true;
            if (followNewest)
                stay();
            Qt.callLater(updateAtNewest);
        }
        onAtNewestChanged: {
            if (atNewest) {
                followNewest = true;
                markReadTimer.restart();
            }
        }
        // Older messages are loaded before the top is reached.
        function nearTop() {
            return contentY - originY < height * 1.5;
        }
        function fillUp() {
            if (messages.hasOlder && !messages.loading && messages.count > 0 && nearTop())
                messages.loadOlder();
        }

        readonly property real bubbleMax: Math.min(width * (page.win.wide ? 0.66 : 0.8), Kirigami.Units.gridUnit * 30)

        delegate: MessageDelegate {
            isGroup: page.isGroup
            maxBubbleWidth: list.bubbleMax
            selected: page.searchIndex >= 0 && page.searchIndex < page.searchHits.length && page.searchHits[page.searchIndex] === messageId
            selecting: page.selecting
            checked: page.selecting && page.selection.some(m => m.id === messageId)
            highlightText: page.searchQuery
            onTapped: page.selecting ? page.toggleSelected(index) : page.openMenu(index)
            onHeld: page.toggleSelected(index)
            onReactionsTapped: page.openMenu(index, true)
            onReply: if (page.canWrite) composer.startReply(messages.get(index))
            onAuthorClicked: page.win.openPerson(author, page.groupId || page.threadId)
            onReplyClicked: page.openReplied(replyTo)
            onMediaClicked: attachment => page.openMedia(attachment, canSave)
            onDownloadRequested: attachment => Teleling.downloadAttachment(page.threadId, attachment.message_id, attachment.index)
            onCancelRequested: attachment => Teleling.cancelDownload(page.threadId, attachment.message_id, attachment.index)
            onPlayed: Teleling.markOpened(page.threadId, messageId)
            onMentionClicked: user => page.win.openPerson(user, page.groupId)
            onUsernameClicked: name => page.win.openTelegramLink("https://t.me/" + name)
            onContactClicked: user => page.win.openPerson(user)
            onPollVote: options => Teleling.votePoll(page.threadId, messageId, options)
            onResend: page.resend(index)
            busyButtons: bots.busyButtons
            onButtonPressed: (row, column, button) => bots.press(messageId, row, column, button)
        }

        AdCard {
            id: adCard
            objectName: "adCard"
            parent: list.contentItem
            // Not "visible", which is false as well while another page covers this one.
            readonly property bool shown: !!ad && list.count > 0
            visible: shown
            y: list.end
            width: list.width
            maxWidth: list.bubbleMax
            ad: page.isChannel ? page.ad : null
            actions: adActions
            seen.view: list
            seen.shown: visible && page.inFront
            onShownChanged: if (!shown && list.past > 0) list.toNewest()
        }

        // Typing bubble sits below the newest message.
        header: Item {
            width: ListView.view.width
            // The gap below the newest message is part of the list: positionViewAtBeginning() leaves margins out.
            height: Kirigami.Units.smallSpacing + (messages.typingNames.length > 0 ? typingBubble.height + Kirigami.Units.smallSpacing : 0)
            Rectangle {
                id: typingBubble
                anchors.left: parent.left
                visible: messages.typingNames.length > 0
                anchors.leftMargin: Kirigami.Units.largeSpacing
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Kirigami.Units.smallSpacing
                width: dots.width + Kirigami.Units.largeSpacing * 3
                height: Math.round(Kirigami.Units.gridUnit * 2)
                radius: Style.bubbleRadius
                color: Style.incomingBubble(Kirigami.Theme)
                TypingDots {
                    id: dots
                    anchors.centerIn: parent
                    running: parent.visible && messages.typingNames.length > 0
                }
            }
        }

        // Above the oldest message (the list is upside down): older ones are on their way, or could not be loaded.
        footer: Item {
            width: ListView.view.width
            height: messages.hasOlder && list.count > 0 ? Kirigami.Units.gridUnit * 3 : 0
            visible: height > 0
            QQC2.BusyIndicator {
                anchors.centerIn: parent
                running: visible && messages.loading
                visible: messages.loadError.length === 0
            }
            QQC2.Button {
                anchors.centerIn: parent
                width: Math.min(implicitWidth, parent.width - Kirigami.Units.largeSpacing * 2)
                visible: messages.loadError.length > 0
                icon.name: "view-refresh"
                text: i18nc("@action:button %1 the reason", "Older messages could not be loaded (%1). Try again", messages.loadError)
                onClicked: messages.retry()
            }
        }

        QQC2.BusyIndicator {
            anchors.centerIn: parent
            visible: running
            running: (list.count === 0 || page.jumpTarget !== 0) && messages.loading
        }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: list.count === 0 && messages.loadError.length > 0
            icon.name: "network-disconnect"
            text: i18n("Messages could not be loaded")
            explanation: messages.loadError
            helpfulAction: Kirigami.Action {
                icon.name: "view-refresh"
                text: i18nc("@action:button", "Try Again")
                onTriggered: messages.retry()
            }
        }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: list.count === 0 && !messages.loading && messages.loadError.length === 0
            icon.name: page.isSelf ? "bookmarks" : "dialog-messages"
            text: page.isSelf ? i18n("Saved messages") : i18n("No messages yet")
            explanation: page.isSelf ? i18n("What you write here appears on all your devices.") : page.canWrite && !page.needsStart ? i18n("Say hello!") : ""
            // From the bot: never as markup.
            QQC2.Label {
                objectName: "botDescription"
                Layout.fillWidth: true
                visible: text.length > 0
                text: bots.description
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }

    // jump to newest
    QQC2.RoundButton {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Kirigami.Units.largeSpacing
        visible: !list.atNewest && list.count > 0
        icon.name: "go-down"
        implicitWidth: Style.touchTarget
        implicitHeight: Style.touchTarget
        text: i18nc("@action:button", "Jump to newest")
        display: QQC2.AbstractButton.IconOnly
        onClicked: list.toNewest()
        UnreadBadge {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.top
            anchors.bottomMargin: -Kirigami.Units.smallSpacing
            count: page.thread.unread || 0
        }
    }

    // Swipe in from the left edge to bring the list back (wide mode).
    DragHandler {
        id: edgeSwipe
        enabled: page.win.twoColumns && page.win.listMode !== "full"
        target: null
        xAxis.enabled: true
        yAxis.enabled: false
        dragThreshold: Kirigami.Units.gridUnit
        property bool fromEdge: false
        onActiveChanged: {
            if (active) {
                fromEdge = centroid.pressPosition.x < Kirigami.Units.gridUnit * 1.5;
                return;
            }
            if (fromEdge && activeTranslation.x > Kirigami.Units.gridUnit * 3)
                page.win.listMode = page.win.listMode === "hidden" && activeTranslation.x < Kirigami.Units.gridUnit * 8 ? "rail" : "full";
            fromEdge = false;
        }
    }

    footer: ColumnLayout {
        spacing: 0
        Composer {
            id: composer
            Layout.fillWidth: true
            isGroup: page.isGroup
            groupId: page.groupId
            isChannel: page.isChannel
            ownChat: page.isSelf
            chatTitle: page.displayTitle
            can: page.thread.can || {}
            hasScheduled: !!page.thread.scheduled
            visible: page.canWrite && !page.needsStart
            keyboard: page.keyboard
            busyKey: bots.busyKey
            commands: bots.commands
            onKeyPressed: (row, column, key) => bots.pressKey(row, column, key)
            onKeyboardHidden: page.win.hiddenKeyboards[page.threadId] = page.keyboard ? page.keyboard.message_id : 0
            onReplyDropped: message => {
                if (page.keyboard && page.keyboard.force_reply && message.id === page.keyboard.message_id)
                    bots.dropKeyboard(message.id);
            }
        }
        QQC2.ToolBar {
            Layout.fillWidth: true
            visible: page.needsStart
            position: QQC2.ToolBar.Footer
            contentItem: RowLayout {
                QQC2.Button {
                    objectName: "startButton"
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 20
                    Layout.alignment: Qt.AlignHCenter
                    implicitHeight: Style.touchTarget
                    enabled: !startCommand.busy
                    text: i18nc("@action:button begin to use a bot", "Start")
                    onClicked: page.sendStart()
                }
            }
        }
        QQC2.ToolBar {
            Layout.fillWidth: true
            visible: !page.canWrite
            position: QQC2.ToolBar.Footer
            contentItem: ColumnLayout {
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.margins: Kirigami.Units.largeSpacing
                    visible: text.length > 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: page.thread.blocked ? i18n("You blocked this person. You will not receive messages from them until you unblock them.")
                        : page.isChannel ? ""
                        : page.isMember && page.topic && page.topic.closed ? i18n("This topic is closed.")
                        : page.isMember ? i18n("You cannot write in this chat.")
                        : i18n("You are not a member of this group.")
                }
                QQC2.Button {
                    objectName: "unblockButton"
                    visible: !!page.thread.blocked && !!page.thread.user
                    Layout.alignment: Qt.AlignHCenter
                    Layout.bottomMargin: Kirigami.Units.largeSpacing
                    text: i18nc("@action:button", "Unblock")
                    onClicked: Teleling.setBlocked(page.thread.user, false)
                }
                QQC2.Button {
                    objectName: "joinButton"
                    visible: !page.isMember
                    Layout.alignment: Qt.AlignHCenter
                    Layout.margins: Kirigami.Units.smallSpacing
                    implicitHeight: Style.touchTarget
                    enabled: !joinCommand.busy
                    icon.name: "list-add-user"
                    text: page.isChannel ? i18nc("@action:button", "Join channel") : i18nc("@action:button", "Join group")
                    onClicked: joinCommand.run(Teleling.joinThread(page.groupId || page.threadId))
                    PendingCommand {
                        id: joinCommand
                    }
                }
                QQC2.Button {
                    objectName: "channelMuteButton"
                    visible: page.isChannel && page.isMember
                    Layout.alignment: Qt.AlignHCenter
                    implicitHeight: Style.touchTarget
                    flat: true
                    icon.name: page.thread.muted ? "notifications" : "notifications-disabled"
                    text: page.thread.muted ? i18nc("@action:button", "Unmute") : i18nc("@action:button", "Mute")
                    onClicked: Teleling.muteThread(page.threadId, page.thread.muted ? 0 : -1)
                }
            }
        }
    }

    // ---- message menu
    // Over the message; onReactions: opened on its reactions, showing who reacted. The menu waits a moment for what may be
    // done with the message, so that its entries do not jump under the finger.
    property int menuRow: -1
    property bool menuOnReactions: false
    function openMenu(row, onReactions) {
        const m = messages.get(row);
        if (!m || !m.id)
            return;
        menuMessage = m;
        menuRow = row;
        menuOnReactions = !!onReactions;
        menuProperties = {};
        propertiesCommand.run(Teleling.requestProperties(threadId, m.id));
        menuWait.restart();
    }
    PendingCommand {
        id: propertiesCommand
        handlesErrors: true
        onSucceeded: data => {
            page.menuProperties = data;
            page.showMenu();
        }
        onFailed: page.showMenu()
    }
    Timer {
        id: menuWait
        interval: 400
        onTriggered: page.showMenu()
    }
    function showMenu() {
        const row = menuRow;
        menuWait.stop();
        menuRow = -1;
        // Rows may have moved meanwhile.
        const now = menuMessage ? messages.indexOfId(menuMessage.id) : -1;
        const item = row >= 0 && now >= 0 ? list.itemAtIndex(now) : null;
        if (item)
            messageMenu.load().openFor(item, menuMessage, menuOnReactions);
    }

    // Shows a message of this chat, loading older ones if needed.
    function jumpTo(id) {
        const row = messages.locate(id);
        if (row >= 0) {
            jumpTarget = 0;
            showRow(row);
        } else {
            jumpTarget = id;
        }
    }
    function showRow(row) {
        if (row < 0) {
            win.showPassiveNotification(i18n("This message cannot be found. It may be deleted or too far back."));
            return;
        }
        settleTimer.stop();
        list.followNewest = false;
        list.positionViewAtIndex(row, ListView.Center);
        // Rows with buttons only get their full height with the next layout.
        centerTimer.row = row;
        centerTimer.restart();
        const item = list.itemAtIndex(row);
        if (item)
            item.flash();
    }
    Timer {
        id: centerTimer
        property int row
        interval: 50
        onTriggered: if (!list.moving && row < list.count) list.positionViewAtIndex(row, ListView.Center)
    }
    function openReplied(reply) {
        if (!reply || !reply.id)
            return;
        if (reply.thread && reply.thread !== threadId)
            win.openMessage(reply.thread, reply.id);
        else
            jumpTo(reply.id);
    }

    // Shows a picture or video that is on the device; other files open in their application, unless the chat forbids
    // to pass them on.
    function openMedia(a, canSave) {
        if (["image", "video", "animation"].includes(a.kind))
            win.openLayer("pages/ImageViewerPage.qml", { source: a.file, kind: a.kind, canSave: canSave });
        else if (canSave)
            Qt.openUrlExternally(Teleling.fileUrl(a.file));
        else
            win.showConfirmation(i18n("This chat does not allow to open files elsewhere."));
    }

    // Tries all failed parts of a message again.
    function resend(row) {
        const m = messages.get(row);
        for (const id of (m.ids || []))
            Teleling.resendMessage(threadId, id);
    }

    function reactWith(emoji) {
        const m = menuMessage;
        if (!m)
            return;
        const mine = (m.reactions || []).some(r => r.mine && r.emoji === emoji);
        Teleling.react(threadId, m.id, emoji, mine);
    }

    function closePopups() {
        previewTimer.stop();
        menuWait.stop();
        menuRow = -1;
        adActions.closePopups();
        messageMenu.close();
        reactionPicker.close();
        infoDialog.close();
        deleteDialog.close();
        stopPollDialog.close();
        composer.closePopups();
        bots.closePopups();
    }

    // Preview tool: the menu on the newest message with text that is not outgoing; withPicker: the picker
    // of all reactions instead. which: "newest", "oldest" (the topmost on screen) or "middle" of the messages on screen with a menu.
    function previewMenu(withPicker, which) {
        return previewLater(() => showPreviewMenu(withPicker, which));
    }
    // The preview states come right after the chat opened, before the list has its rows.
    function previewLater(fn) {
        previewTimer.fn = fn;
        previewTimer.restart();
        return messages.count > 0;
    }
    Timer {
        id: previewTimer
        property var fn: null
        interval: 400
        onTriggered: if (fn) fn()
    }
    function showPreviewMenu(withPicker, which) {
        const rows = [];
        for (let i = 0; i < messages.count; ++i) {
            const item = list.itemAtIndex(i);
            if (!item || !item.actionable)
                continue;
            const y = item.mapToItem(list, 0, 0).y;
            if (y + item.height > 0 && y < list.height)
                rows.push(i);
        }
        if (rows.length === 0)
            return false;
        let row = rows[0];
        if (which === "oldest")
            row = rows[rows.length - 1];
        else if (which === "middle")
            row = rows[Math.floor(rows.length / 2)];
        else if (!which) {
            const textRow = rows.find(i => {
                const m = messages.get(i);
                return !m.outgoing && m.body && m.kind === "text";
            });
            row = textRow !== undefined ? textRow : row;
        }
        openMenu(row);
        if (withPicker)
            previewLater(() => {
                messageMenu.close();
                reactionPicker.open();
            });
        return true;
    }

    // Preview tool: who reacted to the newest message on screen with reactions.
    function previewReactions() {
        return previewLater(showPreviewReactions);
    }
    function showPreviewReactions() {
        for (let i = 0; i < messages.count; ++i) {
            if ((messages.get(i).reactions || []).length > 0) {
                settleTimer.stop();
                list.followNewest = false;
                list.positionViewAtIndex(i, ListView.Center);
                previewLater(() => openMenu(i, true));
                return;
            }
        }
    }
    // Preview tool: the two newest messages with a menu selected.
    function previewSelect() {
        return previewLater(showPreviewSelect);
    }
    function showPreviewSelect() {
        clearSelection();
        for (let i = 0; i < messages.count && selection.length < 2; ++i) {
            const item = list.itemAtIndex(i);
            if (item && item.actionable)
                toggleSelected(i);
        }
        return selection.length > 0;
    }

    // Preview tool: scrolled past the newest message, to the ad; menu: with its menu.
    function previewAd(menu, tries) {
        return previewLater(() => {
            if (!ad && (tries || 0) < 10) {
                previewAd(menu, (tries || 0) + 1);
                return;
            }
            settleTimer.stop();
            if (adCard.shown)
                list.contentY = list.end + list.bottomMargin - list.height;
            if (menu)
                adActions.openMenu(page.ad);
        });
    }

    // Preview tool: choosing a chat for the newest message.
    function previewForward() {
        return previewLater(() => forward([messages.get(0)]));
    }

    LazyPopup {
        id: messageMenu
        objectName: "messageMenu"
        readonly property var m: page.menuMessage || ({})
        readonly property bool failed: m.status === "failed"
        readonly property var sticker: (m.attachments || []).find(a => a.kind === "sticker")
        readonly property var gif: (m.attachments || []).find(a => a.kind === "animation" && a.file_id)
        sourceComponent: MessageFocus {
            allowed: page.menuProperties.reactions || []
            canReact: Teleling.registered && page.thread.can_react !== false && allowed.length > 0 && messageMenu.m.status !== "pending"
                      && messageMenu.m.status !== "failed"
            onReact: emoji => page.reactWith(emoji)
            onMoreReactions: reactionPicker.open()
            onPersonClicked: user => page.win.openPerson(user, page.groupId)
            actions: [
                Kirigami.Action {
                    icon.name: "view-refresh"
                    text: i18nc("@action", "Send again")
                    visible: messageMenu.failed
                    onTriggered: page.resend(messages.indexOfId(page.menuMessage.id))
                },
                Kirigami.Action {
                    icon.name: "mail-reply-sender"
                    text: i18nc("@action", "Reply")
                    visible: page.canWrite && page.menuProperties.can_reply !== false && !messageMenu.failed
                    onTriggered: composer.startReply(page.menuMessage)
                },
                Kirigami.Action {
                    icon.name: "document-edit"
                    text: i18nc("@action", "Edit")
                    visible: page.canWrite && !!page.menuProperties.can_edit
                    onTriggered: composer.startEdit(page.menuMessage)
                },
                Kirigami.Action {
                    icon.name: "edit-copy"
                    text: i18nc("@action", "Copy text")
                    visible: (messageMenu.m.body || "").length > 0 && page.canSave && page.menuProperties.can_save !== false
                    onTriggered: {
                        Teleling.copyToClipboard(page.menuMessage.body);
                        page.win.showConfirmation(i18n("Copied"));
                    }
                },
                Kirigami.Action {
                    icon.name: "mail-forward"
                    text: i18nc("@action", "Forward")
                    visible: !!page.menuProperties.can_forward
                    onTriggered: page.forward([page.menuMessage])
                },
                Kirigami.Action {
                    icon.name: "process-stop"
                    text: i18nc("@action", "End the poll…")
                    visible: !!page.menuProperties.can_stop_poll
                    onTriggered: stopPollDialog.open()
                },
                Kirigami.Action {
                    icon.name: "view-list-icons"
                    text: i18nc("@action", "Show the sticker set")
                    visible: !!messageMenu.sticker && !!messageMenu.sticker.sticker_set
                    onTriggered: page.win.openLayer("pages/StickerSetPage.qml", { setId: messageMenu.sticker.sticker_set })
                },
                Kirigami.Action {
                    icon.name: "favorite"
                    text: i18nc("@action", "Add to favorites")
                    visible: !!messageMenu.sticker && !!messageMenu.sticker.file_id
                    onTriggered: keepCommand.keep("sticker_favorite", { file_id: messageMenu.sticker.file_id, favorite: true }, i18n("Added to the favorites"))
                },
                Kirigami.Action {
                    icon.name: "bookmark-new"
                    text: i18nc("@action", "Save GIF")
                    visible: !!messageMenu.gif && page.canSave && page.menuProperties.can_save !== false
                    onTriggered: keepCommand.keep("gif_save", { file_id: messageMenu.gif.file_id, saved: true }, i18n("GIF saved"))
                },
                Kirigami.Action {
                    icon.name: "documentinfo"
                    text: i18nc("@action", "Info")
                    onTriggered: infoDialog.open()
                },
                Kirigami.Action {
                    icon.name: "edit-delete"
                    icon.color: Kirigami.Theme.negativeTextColor
                    text: i18nc("@action", "Delete")
                    onTriggered: page.askDelete([page.menuMessage])
                }
            ]
        }
    }

    LazyPopup {
        id: reactionPicker
        sourceComponent: ReactionPicker {
            emojis: page.menuProperties.reactions || []
            onPicked: emoji => page.reactWith(emoji)
        }
    }

    PendingCommand {
        id: keepCommand
        property string done
        function keep(cmd, fields, text) {
            done = text;
            run(Teleling.request(cmd, fields));
        }
        onSucceeded: if (done) page.win.showConfirmation(done)
    }
    LazyPopup {
        id: stopPollDialog
        objectName: "stopPollDialog"
        sourceComponent: ConfirmDialog {
            title: i18nc("@title:dialog", "End the poll?")
            subtitle: i18n("Nobody can vote any more. This cannot be undone.")
            actionText: i18nc("@action:button", "End poll")
            actionIcon: "process-stop"
            onConfirmed: keepCommand.keep("poll_stop", { thread: page.threadId, id: page.menuMessage.id }, "")
        }
    }

    // Deleting one or more messages, for me or for everyone, as far as the chat allows it for all of them.
    LazyPopup {
        id: deleteDialog
        objectName: "deleteDialog"
        sourceComponent: Kirigami.PromptDialog {
            property var targets: []
            property bool forMe: true
            property bool forEveryone: false
            title: i18ncp("@title:dialog", "Delete message?", "Delete %1 messages?", targets.length)
            subtitle: forMe && !forEveryone ? i18n("The others in this chat keep it.")
                    : forEveryone && !forMe ? i18n("It is removed for everyone in this chat.")
                    : forEveryone ? "" : i18n("This is not allowed in this chat.")
            standardButtons: Kirigami.Dialog.Cancel
            function remove(everyone) {
                Teleling.deleteMessages(page.threadId, page.idsOf(targets), everyone);
                page.clearSelection();
                close();
            }
            customFooterActions: [
                Kirigami.Action {
                    objectName: "deleteForEveryone"
                    text: i18nc("@action", "Delete for everyone")
                    icon.name: "edit-delete"
                    visible: deleteDialog.item ? deleteDialog.item.forEveryone : false
                    onTriggered: deleteDialog.item.remove(true)
                },
                Kirigami.Action {
                    objectName: "deleteForMe"
                    visible: deleteDialog.item ? deleteDialog.item.forMe : false
                    text: i18nc("@action", "Delete for me")
                    icon.name: "edit-delete"
                    onTriggered: deleteDialog.item.remove(false)
                }
            ]
        }
    }

    LazyPopup {
        id: infoDialog
        readonly property var m: page.menuMessage || ({})
        sourceComponent: Kirigami.Dialog {
            title: i18nc("@title:dialog", "Message details")
            standardButtons: Kirigami.Dialog.Close
            preferredWidth: Kirigami.Units.gridUnit * 20
            padding: Kirigami.Units.largeSpacing
            contentItem: Kirigami.FormLayout {
                QQC2.Label {
                    Kirigami.FormData.label: infoDialog.m.outgoing ? i18n("Sent:") : i18n("From:")
                    text: infoDialog.m.outgoing ? Teleling.formatDateTime(infoDialog.m.ts || 0) : (infoDialog.m.author_name || "")
                }
                QQC2.Label {
                    visible: !infoDialog.m.outgoing
                    Kirigami.FormData.label: i18n("Sent:")
                    text: Teleling.formatDateTime(infoDialog.m.ts || 0)
                }
                QQC2.Label {
                    visible: !!infoDialog.m.outgoing
                    Kirigami.FormData.label: i18n("Status:")
                    text: ({ pending: i18n("Sending"), sent: i18n("Sent"), read: i18n("Read"),
                             failed: i18n("Not sent") })[infoDialog.m.status] || ""
                }
                QQC2.Label {
                    visible: !!infoDialog.m.error
                    Kirigami.FormData.label: i18n("Reason:")
                    text: Teleling.errorText("", infoDialog.m.error || "")
                    wrapMode: Text.Wrap
                }
                QQC2.Label {
                    visible: (infoDialog.m.views || 0) > 0
                    Kirigami.FormData.label: i18n("Views:")
                    text: Teleling.formatCount(infoDialog.m.views || 0)
                }
                QQC2.Label {
                    visible: !!infoDialog.m.via_bot
                    Kirigami.FormData.label: i18n("Bot:")
                    text: infoDialog.m.via_bot || ""
                }
                QQC2.Label {
                    visible: !!infoDialog.m.edited
                    Kirigami.FormData.label: i18n("Edited:")
                    text: i18n("Yes")
                }
        }
    }
    }
}
