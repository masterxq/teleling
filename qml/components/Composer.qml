// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Dialogs
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Message input: reply/edit banner, attachment previews, mention suggestions, growing text field, emojis, send
// button; with nothing to send, a voice message button in its place. A long press on send: silently, or later.
// The buttons take the focus only by keyboard (Qt.TabFocus): a tap must leave it in the text field, or the on-screen
// keyboard closes on press, the layout jumps and the release misses the button (sending needed two taps).
QQC2.Control {
    id: root

    property string threadId
    // Group whose members can be mentioned: for the topic of a forum not the chat itself.
    property string groupId: threadId
    // {id, author, author_name, kind, body} of the message being answered, or null
    property var replyTo: null
    // {id, body} of the own message being edited, or null
    property var editing: null
    property var attachments: []
    property bool restoring: false
    // People picked from the suggestions ({user, name}); every "@name" of them in the text is sent as a mention.
    property var mentions: []
    // The "@…" being typed before the cursor (null when none): {start, query}.
    property var mentionQuery: null
    property bool isGroup: false
    // Kinds of content the chat takes (thread.can); what is not allowed is not offered.
    property var can: ({})
    property string chatTitle
    property bool isChannel: false
    property bool ownChat: false
    // Messages wait for their time in this chat.
    property bool hasScheduled: false
    // Keyboard of a bot (thread.keyboard) or null; open while it is shown, never together with the on-screen keyboard.
    property var keyboard: null
    readonly property bool hasKeyboard: !!keyboard && (keyboard.rows || []).length > 0
    property bool keyboardOpen: false
    // The key waiting for the core, as "<row>:<column>".
    property string busyKey
    signal keyPressed(int row, int column, var key)
    // It was put away with its button (or system back).
    signal keyboardHidden()
    function hideKeyboard() {
        keyboardOpen = false;
        keyboardHidden();
    }
    // The user does not want to answer this message any more.
    signal replyDropped(var message)
    onHasKeyboardChanged: if (!hasKeyboard) keyboardOpen = false
    function openKeyboard() {
        if (!hasKeyboard)
            return;
        Qt.inputMethod.commit();
        // Without the focus the on-screen keyboard goes; a real one can go on typing.
        if (Kirigami.Settings.isMobile || Qt.inputMethod.visible) {
            field.focus = false;
            Qt.inputMethod.hide();
        }
        keyboardOpen = true;
    }
    Connections {
        target: Qt.inputMethod
        function onVisibleChanged() {
            if (Qt.inputMethod.visible)
                root.keyboardOpen = false;
        }
    }
    // Commands of the bot ({command, description}), offered while "/…" is typed.
    property var commands: []
    readonly property var commandCandidates: {
        const match = editing ? null : /^\/([^\s@]*)$/.exec(field.text);
        return match ? commands.filter(c => c.command.toLowerCase().startsWith(match[1].toLowerCase())) : [];
    }
    // A tap sends the command; it is only written (to add something) on a long press or when files wait to be sent.
    function runCommand(command) {
        if (attachments.length > 0) {
            pickCommand(command);
            return;
        }
        Qt.inputMethod.commit();
        field.text = "/" + command;
        send();
    }
    function pickCommand(command) {
        // What the on-screen keyboard still composes belongs to the text that goes.
        Qt.inputMethod.commit();
        field.text = "/" + command + " ";
        field.cursorPosition = field.length;
        field.forceActiveFocus();
    }
    readonly property bool empty: field.text.length === 0 && field.preeditText.length === 0 && attachments.length === 0
    function may(kind) {
        return can[kind] !== false;
    }
    // What the bot wants to be told (one line)
    readonly property string hint: keyboard ? Style.plain((keyboard.placeholder || "").replace(/\s+/g, " ")) : ""
    readonly property bool canAttach: ["file", "image", "video", "audio"].some(may)
    // Pictures and videos go as the original files: chosen, or because the chat takes them only like that.
    property bool asFileChosen: false
    readonly property bool hasVisuals: attachments.some(p => Style.isPicture(p) || Style.isVideo(p))
    readonly property bool asFileOnly: attachments.some(p => (Style.isPicture(p) && !may("image")) || (Style.isVideo(p) && !may("video")))
    readonly property bool asFile: hasVisuals && may("file") && (asFileChosen || asFileOnly)
    onAttachmentsChanged: if (!hasVisuals) asFileChosen = false
    // Group members matching the query, as [{user, name}].
    readonly property var mentionCandidates: {
        if (!mentionQuery || !isGroup)
            return [];
        const q = mentionQuery.query.toLowerCase();
        const group = Teleling.group(groupId);
        return (group.members || [])
            .filter(m => m.user !== Teleling.user)
            .map(m => ({ user: m.user, name: Teleling.contactName(m.user, m.name || "") }))
            .filter(m => m.name.toLowerCase().split(/\s+/).some(w => w.startsWith(q)) || m.name.toLowerCase().startsWith(q))
            .slice(0, 5);
    }

    // The text being composed by the on-screen keyboard (preedit) counts, it is committed on send.
    readonly property bool canSend: (editing && (editing.attachments || []).length > 0) || ((field.text + field.preeditText).trim().length > 0 || attachments.length > 0)
    property alias text: field.text

    signal sent()

    // Shows the draft of another chat. Restoring text is not typing: no typing notification goes out, and one
    // still running for the previous chat is ended there.
    function load(thread, draft) {
        stopTyping();
        // Leaving the chat is no answer to the bot.
        replyTo = null;
        keyboardOpen = false;
        cancel();
        voice.cancel();
        threadId = thread;
        restoring = true;
        field.text = draft;
        field.cursorPosition = field.length;
        restoring = false;
    }
    // Keeps the unsent text of the current chat (not the text of a message being edited).
    function storeDraft() {
        if (threadId)
            Teleling.setDraft(threadId, editing ? "" : field.text);
    }
    function stopTyping() {
        typingTimer.stop();
        if (typingTimer.announced)
            Teleling.sendTyping(threadId, false);
        typingTimer.announced = false;
    }

    function closePopups() {
        emojiPicker.close();
        attachSheet.close();
        locationDialog.close();
        stickerPicker.close();
        sendMenu.close();
    }

    function focusInput() {
        field.forceActiveFocus();
    }
    // Preview tool and tests: files chosen to send.
    function previewAttachments(paths) {
        attachments = paths;
    }
    // Preview tool: the pickers and menus of the composer.
    function previewOpen(what) {
        const popups = { stickers: stickerPicker, gifs: stickerPicker, sendmenu: sendMenu, attachmenu: attachSheet, location: locationDialog };
        if (what === "schedule") {
            sendMenu.openSchedule();
            return true;
        }
        if (!popups[what])
            return false;
        popups[what].open();
        if (what === "gifs")
            stickerPicker.item.show("gifs");
        return true;
    }

    // Preview tool: text typed with the cursor at its end.
    function previewType(text) {
        field.text = text;
        field.cursorPosition = field.length;
        field.forceActiveFocus();
    }
    // Records a voice message without holding (preview tool).
    function recordVoice() {
        voice.startWithoutHolding();
    }
    // What a message without text is, for its preview.
    function kindOf(msg) {
        const first = (msg.attachments || [])[0];
        return msg.kind === "text" && first ? first.kind : msg.kind || "";
    }
    function startReply(msg) {
        editing = null;
        replyTo = msg;
        focusInput();
    }
    function startEdit(msg) {
        replyTo = null;
        attachments = [];
        editing = msg;
        mentions = (msg.mentions || []).map(r => ({ user: r.user, name: msg.body.substr(r.start + 1, r.length - 1) }));
        field.text = msg.body;
        field.cursorPosition = field.length;
        focusInput();
    }
    function cancel() {
        if (editing)
            field.text = "";
        else if (replyTo)
            replyDropped(replyTo);
        editing = null;
        replyTo = null;
        mentions = [];
        mentionQuery = null;
    }
    // Replaces the "@query" before the cursor with "@Name " and remembers the person.
    function pickMention(person) {
        const q = mentionQuery;
        if (!q)
            return;
        const insert = "@" + person.name + " ";
        const end = q.start + 1 + q.query.length;
        field.remove(q.start, end);
        field.insert(q.start, insert);
        field.cursorPosition = q.start + insert.length;
        if (!mentions.some(m => m.user === person.user && m.name === person.name))
            mentions = mentions.concat([person]);
        mentionQuery = null;
        field.forceActiveFocus();
    }
    // The mention ranges of `text` ([{start, length, user}], UTF-16 offsets as in JS strings).
    function mentionRanges(text) {
        const ranges = [];
        for (const m of mentions) {
            const needle = "@" + m.name;
            for (let i = text.indexOf(needle); i >= 0; i = text.indexOf(needle, i + needle.length)) {
                if (!ranges.some(r => i < r.start + r.length && r.start < i + needle.length))
                    ranges.push({ start: i, length: needle.length, user: m.user });
            }
        }
        return ranges.sort((a, b) => a.start - b.start);
    }
    function updateMentionQuery() {
        if (!isGroup) {
            mentionQuery = null;
            return;
        }
        const before = field.text.substring(0, field.cursorPosition);
        const match = /(^|\s)@([^\s@]{0,30})$/.exec(before);
        mentionQuery = match ? { start: before.length - match[2].length - 1, query: match[2] } : null;
    }
    // Takes files to send; those the chat does not allow are left out.
    function addFiles(paths) {
        const allowed = paths.filter(p => may("file") || may(Style.isPicture(p) ? "image" : Style.isVideo(p) ? "video" : Style.isAudio(p) ? "audio" : "file"));
        if (allowed.length < paths.length)
            applicationWindow().showPassiveNotification(i18n("This chat does not allow this kind of file."));
        attachments = attachments.concat(allowed);
    }
    // Sends something that is a message of its own: {sticker}, {gif} or {location}. options: see SendMenu
    function sendExtra(content, options) {
        sendCommand.start(Object.assign({ thread: threadId, reply_to: replyTo ? replyTo.id : 0 }, content), options);
        replyTo = null;
        sent();
    }
    PendingCommand {
        id: sendCommand
        property var options: ({})
        function start(message, how) {
            options = how || {};
            run(Teleling.send(Object.assign(message, options)));
        }
        onSucceeded: sendMenu.confirm(options)
    }
    function sendVoice(path, durationMs) {
        Teleling.sendVoiceNote(threadId, path, durationMs, replyTo ? replyTo.id : 0);
        replyTo = null;
        sent();
    }
    // options: see SendMenu; none for a message sent as usual
    function send(options) {
        // The keyboard keeps the focus now: take its pending word into the text first.
        Qt.inputMethod.commit();
        if (!canSend)
            return;
        const body = field.text.trim();
        const ranges = mentionRanges(body);
        if (editing) {
            // The text below a picture may be taken away, a text message cannot become empty.
            if (body !== editing.body && (body.length > 0 || (editing.attachments || []).length > 0))
                Teleling.editMessage(threadId, editing.id, body, ranges);
        } else {
            const original = asFile;
            sendCommand.start({ thread: threadId, body: body, mentions: ranges, reply_to: replyTo ? replyTo.id : 0,
                                attachments: attachments.map(p => ({ path: p, as_file: original && (Style.isPicture(p) || Style.isVideo(p)) })) }, options);
        }
        stopTyping();
        field.text = "";
        attachments = [];
        asFileChosen = false;
        editing = null;
        replyTo = null;
        mentions = [];
        mentionQuery = null;
        sent();
    }

    // Typing notifications: start on input, again every few seconds while it goes on (the others' display fades), stop
    // after a pause.
    Timer {
        id: typingTimer
        property bool announced: false
        property real announcedAt: 0
        interval: 5000
        onTriggered: root.stopTyping()
    }

    LazyPopup {
        id: emojiPicker
        objectName: "emojiPicker"
        sourceComponent: EmojiPicker {
            recent: applicationWindow().uiSettings.recentEmojis || []
            onPicked: emoji => {
                field.insert(field.cursorPosition, emoji);
                applicationWindow().addRecentEmoji(emoji);
            }
            onClosed: field.forceActiveFocus()
        }
    }

    FileDialog {
        id: fileDialog
        title: i18nc("@title:window", "Attach files")
        fileMode: FileDialog.OpenFiles
        onAccepted: root.addFiles(selectedFiles.map(u => Teleling.localPath(u)))
    }
    LazyPopup {
        id: attachSheet
        objectName: "attachSheet"
        sourceComponent: ActionSheet {
            actions: [
                Kirigami.Action {
                    objectName: "attachFiles"
                    visible: root.canAttach
                    icon.name: "mail-attachment"
                    text: i18nc("@action", "Pictures, videos and files…")
                    onTriggered: fileDialog.open()
                },
                Kirigami.Action {
                    objectName: "attachLocation"
                    visible: root.may("location")
                    icon.name: "mark-location"
                    text: i18nc("@action", "My location…")
                    onTriggered: locationDialog.open()
                },
                Kirigami.Action {
                    objectName: "attachPoll"
                    visible: root.may("poll")
                    icon.name: "view-list-text"
                    text: i18nc("@action", "Poll…")
                    onTriggered: applicationWindow().openLayer("pages/PollPage.qml", { threadId: root.threadId, anonymousOnly: root.isChannel,
                                                                                      canWhenOnline: root.can.when_online === true })
                }
            ]
        }
    }
    LazyPopup {
        id: locationDialog
        objectName: "locationDialog"
        sourceComponent: LocationDialog {
            chatTitle: root.chatTitle
            onConfirmed: place => root.sendExtra({ location: place })
        }
    }
    LazyPopup {
        id: stickerPicker
        objectName: "stickerPicker"
        sourceComponent: StickerPicker {
            threadId: root.threadId
            canSticker: root.may("sticker")
            canGif: root.may("gif")
            canWhenOnline: root.can.when_online === true
            ownChat: root.ownChat
            onPicked: (what, item, options) => root.sendExtra(what === "gif" ? { gif: item } : { sticker: item }, options)
        }
    }
    SendMenu {
        id: sendMenu
        canWhenOnline: root.can.when_online === true
        ownChat: root.ownChat
        onChosen: options => root.send(options)
    }

    leftPadding: Kirigami.Units.smallSpacing
    rightPadding: Kirigami.Units.smallSpacing
    topPadding: Kirigami.Units.smallSpacing
    bottomPadding: Kirigami.Units.smallSpacing

    background: Rectangle {
        color: Kirigami.Theme.backgroundColor
        Kirigami.Separator {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
        }
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        // reply / edit banner
        RowLayout {
            visible: root.replyTo !== null || root.editing !== null
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.largeSpacing

            Rectangle {
                Layout.fillHeight: true
                implicitWidth: 3
                radius: 1.5
                color: root.editing ? Kirigami.Theme.neutralTextColor : Style.accentText
            }
            Kirigami.Icon {
                source: root.editing ? "document-edit" : "mail-reply-sender"
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: implicitWidth
                color: root.editing ? Kirigami.Theme.neutralTextColor : Style.accentText
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                QQC2.Label {
                    Layout.fillWidth: true
                    font.weight: Font.DemiBold
                    font.pointSize: Style.smallPt
                    elide: Text.ElideRight
                    text: root.editing ? i18nc("@info", "Edit message")
                        : root.replyTo ? i18nc("@info %1 is a name", "Reply to %1",
                                               root.replyTo.author === Teleling.user ? i18nc("reply to yourself", "yourself") : root.replyTo.author_name)
                        : ""
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    font.pointSize: Style.smallPt
                    color: Kirigami.Theme.disabledTextColor
                    elide: Text.ElideRight
                    maximumLineCount: 1
                    text: root.editing ? (root.editing.body || i18n("Attachment")) : root.replyTo ? Teleling.formatSnippet(root.replyTo.body || "", root.kindOf(root.replyTo)) : ""
                }
            }
            QQC2.ToolButton {
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                focusPolicy: Qt.TabFocus
                icon.name: "dialog-close"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "Cancel")
                onClicked: root.cancel()
            }
        }

        // chosen attachments: pictures as they will be sent (a tap shows one large), other files by name; each with
        // a button to take it out again
        ListView {
            id: attachmentStrip
            objectName: "attachmentStrip"
            visible: root.attachments.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.smallSpacing
            Layout.rightMargin: Kirigami.Units.smallSpacing
            Layout.topMargin: Kirigami.Units.smallSpacing
            readonly property real tile: Math.round(Kirigami.Units.gridUnit * 4.5)
            implicitHeight: tile
            orientation: ListView.Horizontal
            spacing: Kirigami.Units.smallSpacing
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.attachments
            delegate: QQC2.AbstractButton {
                id: attachmentTile
                objectName: "attachmentTile"
                required property string modelData
                required property int index
                readonly property bool picture: Style.isPicture(modelData)
                readonly property string name: modelData.split("/").pop()
                width: picture && thumb.status !== Image.Error ? attachmentStrip.tile : Math.round(attachmentStrip.tile * 1.8)
                height: attachmentStrip.tile
                focusPolicy: Qt.NoFocus
                Accessible.name: name
                onClicked: if (picture && thumb.status === Image.Ready) applicationWindow().openLayer("pages/ImageViewerPage.qml", { source: modelData })
                background: Rectangle {
                    radius: Kirigami.Units.smallSpacing * 2
                    color: Style.incomingBubble(Kirigami.Theme)
                }
                contentItem: Item {
                    Image {
                        id: thumb
                        anchors.fill: parent
                        visible: attachmentTile.picture && status === Image.Ready
                        source: attachmentTile.picture ? Teleling.fileUrl(attachmentTile.modelData) : ""
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        autoTransform: true
                        sourceSize.width: attachmentStrip.tile * 2
                        sourceSize.height: attachmentStrip.tile * 2
                        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
                        layer.effect: Kirigami.ShadowedTexture {
                            radius: Kirigami.Units.smallSpacing * 2
                        }
                    }
                    QQC2.BusyIndicator {
                        anchors.centerIn: parent
                        running: thumb.status === Image.Loading
                        visible: running
                    }
                    // Not a picture (or one that cannot be shown): icon and name.
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: Kirigami.Units.smallSpacing
                        visible: !attachmentTile.picture || thumb.status === Image.Error
                        spacing: 0
                        Kirigami.Icon {
                            Layout.alignment: Qt.AlignHCenter
                            implicitWidth: Kirigami.Units.iconSizes.medium
                            implicitHeight: implicitWidth
                            source: "mail-attachment"
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: attachmentTile.name
                            elide: Text.ElideMiddle
                            font.pointSize: Style.smallPt
                        }
                    }
                }
                QQC2.ToolButton {
                    objectName: "removeAttachment"
                    anchors.top: parent.top
                    anchors.right: parent.right
                    implicitWidth: Math.round(Kirigami.Units.gridUnit * 1.8)
                    implicitHeight: implicitWidth
                    icon.name: "window-close"
                    icon.color: "white"
                    display: QQC2.AbstractButton.IconOnly
                    text: i18nc("@action:button take a chosen file out of the message", "Remove %1", attachmentTile.name)
                    focusPolicy: Qt.NoFocus
                    background: Rectangle {
                        anchors.centerIn: parent
                        width: Math.round(parent.width * 0.75)
                        height: width
                        radius: width / 2
                        color: Qt.rgba(0, 0, 0, 0.6)
                    }
                    onClicked: {
                        let list = root.attachments.slice();
                        list.splice(attachmentTile.index, 1);
                        root.attachments = list;
                    }
                }
            }
        }

        // Pictures and videos unchanged: larger, and with what the camera wrote into them.
        QQC2.Switch {
            id: asFileSwitch
            objectName: "asFileSwitch"
            visible: root.hasVisuals && root.may("file") && root.editing === null
            enabled: !root.asFileOnly
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.smallSpacing
            implicitHeight: Style.touchTarget
            focusPolicy: Qt.TabFocus
            text: i18nc("@option:check", "Send the original as a file")
            checked: root.asFile
            onToggled: {
                root.asFileChosen = checked;
                checked = Qt.binding(() => root.asFile);
            }
        }
        QQC2.Label {
            objectName: "asFileHint"
            visible: asFileSwitch.visible && root.asFile
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.largeSpacing
            Layout.rightMargin: Kirigami.Units.largeSpacing
            wrapMode: Text.Wrap
            font.pointSize: Style.smallPt
            color: Kirigami.Theme.neutralTextColor
            text: i18n("Nothing is taken out: the file may tell where and when it was taken.")
        }

        // commands of the bot while typing "/…"
        ListView {
            id: commandList
            objectName: "commandList"
            visible: count > 0
            Layout.fillWidth: true
            implicitHeight: Math.min(contentHeight, applicationWindow().height * 0.4)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.commandCandidates
            QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
            delegate: QQC2.ItemDelegate {
                id: command
                objectName: "botCommand"
                required property var modelData
                width: ListView.view.width
                implicitHeight: Style.touchTarget
                focusPolicy: Qt.TabFocus
                text: "/" + modelData.command
                onClicked: root.runCommand(modelData.command)
                onPressAndHold: root.pickCommand(modelData.command)
                contentItem: RowLayout {
                    spacing: Kirigami.Units.largeSpacing
                    QQC2.Label {
                        text: command.text
                        textFormat: Text.PlainText
                        font.weight: Font.DemiBold
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: command.modelData.description || ""
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Kirigami.Theme.disabledTextColor
                    }
                }
            }
        }

        // mention suggestions while typing "@…" in a group
        ColumnLayout {
            visible: root.mentionCandidates.length > 0
            Layout.fillWidth: true
            spacing: 0
            Repeater {
                model: root.mentionCandidates
                delegate: QQC2.ItemDelegate {
                    id: candidate
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: Style.touchTarget
                    focusPolicy: Qt.TabFocus
                    text: modelData.name
                    onClicked: root.pickMention(modelData)
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing
                        ThreadAvatar {
                            Layout.preferredWidth: Math.round(Kirigami.Units.gridUnit * 1.6)
                            Layout.preferredHeight: Layout.preferredWidth
                            key: candidate.modelData.user
                            path: {
                                Teleling.phoneBookActive; // re-evaluate when people change
                                return Teleling.contactAvatar(candidate.modelData.user, "");
                            }
                            name: candidate.modelData.name
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: candidate.modelData.name
                            elide: Text.ElideRight
                        }
                    }
                }
            }
            Kirigami.Separator {
                Layout.fillWidth: true
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            QQC2.ToolButton {
                Layout.alignment: Qt.AlignBottom
                visible: root.editing === null && !voice.active && (root.canAttach || root.may("location") || root.may("poll"))
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                objectName: "attachButton"
                focusPolicy: Qt.TabFocus
                icon.name: "mail-attachment"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "Attach")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                onClicked: {
                    if (root.may("location") || root.may("poll"))
                        attachSheet.open();
                    else
                        fileDialog.open();
                }
            }

            QQC2.ScrollView {
                visible: !voice.active
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                Layout.leftMargin: root.editing ? Kirigami.Units.smallSpacing : 0
                Layout.maximumHeight: Kirigami.Units.gridUnit * 7
                QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff

                QQC2.TextArea {
                    id: field
                    objectName: "composerField"
                    enabled: root.may("text") || root.editing !== null
                    placeholderText: enabled ? root.hint || i18nc("@info:placeholder", "Message") : i18nc("@info:placeholder", "No text allowed")
                    wrapMode: TextEdit.Wrap
                    leftPadding: Kirigami.Units.largeSpacing
                    rightPadding: Kirigami.Units.largeSpacing
                    topPadding: Kirigami.Units.smallSpacing * 2
                    bottomPadding: Kirigami.Units.smallSpacing * 2
                    background: Rectangle {
                        radius: Math.min(height / 2, Kirigami.Units.gridUnit * 1.2)
                        color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.07)
                        border.width: field.activeFocus ? 1 : 0
                        border.color: Style.accentText
                    }
                    onActiveFocusChanged: {
                        if (activeFocus && Kirigami.Settings.isMobile)
                            root.keyboardOpen = false;
                    }
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Tab && root.commandCandidates.length > 0) {
                            root.pickCommand(root.commandCandidates[0].command);
                            event.accepted = true;
                            return;
                        }
                        // Enter or Tab takes the first suggestion while "@…" is typed.
                        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Tab)
                                && root.mentionCandidates.length > 0) {
                            root.pickMention(root.mentionCandidates[0]);
                            event.accepted = true;
                            return;
                        }
                        // Desktop habit: Enter sends, Shift+Enter breaks the line. On phones Enter is a newline.
                        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !Kirigami.Settings.isMobile
                                && !(event.modifiers & Qt.ShiftModifier)) {
                            root.send();
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Escape && (root.editing || root.replyTo)) {
                            root.cancel();
                            event.accepted = true;
                        }
                    }
                    onCursorPositionChanged: root.updateMentionQuery()
                    onTextChanged: {
                        root.updateMentionQuery();
                        if (text.length === 0 || root.editing || root.restoring)
                            return;
                        if (!typingTimer.announced || Date.now() - typingTimer.announcedAt >= 5000) {
                            Teleling.sendTyping(root.threadId, true);
                            typingTimer.announced = true;
                            typingTimer.announcedAt = Date.now();
                        }
                        typingTimer.restart();
                    }
                }
            }

            QQC2.ToolButton {
                Layout.alignment: Qt.AlignBottom
                visible: !voice.active
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                focusPolicy: Qt.TabFocus
                objectName: "emojiButton"
                icon.name: "face-smile"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "Emojis")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                onClicked: {
                    Qt.inputMethod.commit();
                    emojiPicker.open();
                }
            }

            QQC2.ToolButton {
                objectName: "keyboardButton"
                Layout.alignment: Qt.AlignBottom
                visible: root.hasKeyboard && root.editing === null && !voice.active
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                focusPolicy: Qt.TabFocus
                icon.name: root.keyboardOpen ? "go-down" : "view-grid"
                display: QQC2.AbstractButton.IconOnly
                text: root.keyboardOpen ? i18nc("@action:button", "Hide the keyboard of the bot") : i18nc("@action:button", "Show the keyboard of the bot")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                onClicked: root.keyboardOpen ? root.hideKeyboard() : root.openKeyboard()
            }

            // With nothing typed yet: stickers and GIFs, and what is scheduled.
            QQC2.ToolButton {
                objectName: "stickerButton"
                Layout.alignment: Qt.AlignBottom
                visible: root.empty && root.editing === null && !voice.active && (root.may("sticker") || root.may("gif"))
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                focusPolicy: Qt.TabFocus
                icon.name: "stickers"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "Stickers and GIFs")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                onClicked: stickerPicker.open()
            }
            QQC2.ToolButton {
                objectName: "scheduledButton"
                Layout.alignment: Qt.AlignBottom
                visible: root.hasScheduled && root.empty && root.editing === null && !voice.active
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                focusPolicy: Qt.TabFocus
                icon.name: "clock"
                display: QQC2.AbstractButton.IconOnly
                text: root.ownChat ? i18nc("@action:button", "Reminders") : i18nc("@action:button", "Scheduled messages")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                onClicked: applicationWindow().openLayer("pages/ScheduledPage.qml", { threadId: root.threadId, ownChat: root.ownChat,
                                                                                     canWhenOnline: root.can.when_online === true })
            }

            QQC2.AbstractButton {
                id: sendButton
                objectName: "sendButton"
                visible: !voice.visible
                Layout.alignment: Qt.AlignBottom
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                enabled: root.canSend
                focusPolicy: Qt.TabFocus
                text: root.editing ? i18nc("@action:button", "Save") : i18nc("@action:button", "Send")
                Accessible.name: text
                onClicked: root.send()
                onPressAndHold: {
                    if (root.editing) {
                        root.send();
                    } else {
                        Qt.inputMethod.commit();
                        sendMenu.open();
                    }
                }
                TapHandler {
                    // Touch has no buttons: without this every tap would open the menu.
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    acceptedButtons: Qt.RightButton
                    enabled: root.editing === null
                    onTapped: sendMenu.open()
                }
                background: Rectangle {
                    radius: width / 2
                    color: !sendButton.enabled ? Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.12)
                         : sendButton.pressed ? Style.accentPressed : Style.accent
                }
                contentItem: Item {
                    Kirigami.Icon {
                        anchors.centerIn: parent
                        implicitWidth: Kirigami.Units.iconSizes.smallMedium
                        implicitHeight: implicitWidth
                        source: root.editing ? "dialog-ok-apply" : "document-send"
                        color: sendButton.enabled ? Style.textOnAccent : Kirigami.Theme.disabledTextColor
                        isMask: true
                    }
                }
            }

            VoiceRecordButton {
                id: voice
                visible: root.editing === null && root.may("voice") && (active || !root.canSend)
                Layout.fillWidth: active
                Layout.alignment: Qt.AlignBottom
                onRecorded: (path, durationMs) => root.sendVoice(path, durationMs)
            }
        }

        // keyboard of the bot
        Flickable {
            id: keyboardView
            objectName: "botKeyboard"
            visible: root.keyboardOpen && root.hasKeyboard
            Layout.fillWidth: true
            implicitHeight: Math.min(contentHeight, Math.round(applicationWindow().height * 0.4))
            contentHeight: keys.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
            BotButtons {
                id: keys
                width: keyboardView.width
                rows: root.hasKeyboard ? root.keyboard.rows : []
                isBusy: (row, column) => root.busyKey === row + ":" + column
                onPressed: (row, column, key) => root.keyPressed(row, column, key)
            }
        }
    }
}
