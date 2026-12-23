// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Dialogs
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Message input: reply/edit banner, attachment previews, mention suggestions, growing text field, emojis, send
// button; with nothing to send, a voice message button in its place.
// The buttons take the focus only by keyboard (Qt.TabFocus): a tap must leave it in the text field, or the on-screen
// keyboard closes on press, the layout jumps and the release misses the button (sending needed two taps).
QQC2.Control {
    id: root

    property string threadId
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
    // Group members matching the query, as [{user, name}].
    readonly property var mentionCandidates: {
        if (!mentionQuery || !isGroup)
            return [];
        const q = mentionQuery.query.toLowerCase();
        const group = Teleling.group(threadId);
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

    function focusInput() {
        field.forceActiveFocus();
    }
    // Preview tool and tests: files chosen to send.
    function previewAttachments(paths) {
        attachments = paths;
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
    function sendVoice(path, durationMs) {
        Teleling.sendVoiceNote(threadId, path, durationMs, replyTo ? replyTo.id : 0);
        replyTo = null;
        sent();
    }
    function send() {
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
            Teleling.sendMessage(threadId, body, replyTo ? replyTo.id : 0, attachments, ranges);
        }
        stopTyping();
        field.text = "";
        attachments = [];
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
        onAccepted: {
            let list = root.attachments.slice();
            for (const u of selectedFiles)
                list.push(Teleling.localPath(u));
            root.attachments = list;
        }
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
                visible: root.editing === null && !voice.active
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                objectName: "attachButton"
                focusPolicy: Qt.TabFocus
                icon.name: "mail-attachment"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "Attach files")
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                onClicked: fileDialog.open()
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
                    placeholderText: i18nc("@info:placeholder", "Message")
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
                    Keys.onPressed: event => {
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
                visible: root.editing === null && (active || !root.canSend)
                Layout.fillWidth: active
                Layout.alignment: Qt.AlignBottom
                onRecorded: (path, durationMs) => root.sendVoice(path, durationMs)
            }
        }
    }
}
