// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models

// What the bots of a chat offer: buttons below their messages, a keyboard, commands. Presses them, asks before it passes
// on what is private, and shows the answers. Shows nothing by itself but its dialogs.
Item {
    id: root

    property var thread: ({})
    readonly property string threadId: thread.id || ""
    readonly property bool isBot: thread.kind === "bot"
    readonly property var win: applicationWindow()

    // Of the bot this chat is with (bot_load).
    property string description
    property var commands: []

    // "<message>:<row>:<column>" of the buttons waiting for their answer.
    readonly property var busyButtons: Object.values(waiting)
    // The same by command id.
    property var waiting: ({})
    // "<row>:<column>" of the key waiting for the core.
    readonly property string busyKey: keyCommand.busy ? keyCommand.key : ""

    onThreadIdChanged: reload()
    onIsBotChanged: reload()

    function reload() {
        reset();
        if (isBot && Teleling.registered)
            infoCommand.run(Teleling.request("bot_load", { thread: threadId }));
    }
    // Answers that are still to come concern nobody any more.
    function reset() {
        waiting = {};
        keyCommand.commandId = -1;
        infoCommand.commandId = -1;
        infoCommand.missed = false;
        description = "";
        commands = [];
        closePopups();
    }
    function closePopups() {
        answerDialog.close();
        phoneDialog.close();
        locationDialog.close();
    }

    PendingCommand {
        id: infoCommand
        // It could not be asked for, usually without a connection.
        property bool missed: false
        handlesErrors: true
        onSucceeded: data => {
            root.description = data.description || "";
            root.commands = data.commands || [];
        }
        onFailed: missed = true
    }
    Connections {
        target: Teleling
        function onConnectionChanged() {
            if (infoCommand.missed && Teleling.connectionState === "online")
                root.reload();
        }
        function onCommandFinished(id, ok, error, data) {
            if (root.waiting[id] === undefined)
                return;
            const left = Object.assign({}, root.waiting);
            delete left[id];
            root.waiting = left;
            if (ok)
                root.showAnswer(data);
            else
                root.win.showConfirmation(error === "timeout" ? i18n("The bot does not answer.") : Teleling.errorText("", error));
        }
    }

    // ---- buttons below a message
    function press(messageId, row, column, button) {
        switch (button.kind) {
        case "callback": {
            const id = Teleling.request("button_press", { thread: threadId, id: messageId, row: row, column: column });
            Teleling.claim(id);
            const now = Object.assign({}, waiting);
            now[id] = messageId + ":" + row + ":" + column;
            waiting = now;
            break;
        }
        case "url":
            win.openUnseenLink(button.url);
            break;
        case "copy":
            Teleling.copyToClipboard(button.copy);
            win.showConfirmation(i18n("Copied"));
            break;
        case "user":
            win.openPerson(button.user);
            break;
        default:
            notYet();
        }
    }
    function notYet() {
        win.showConfirmation(i18n("Teleling cannot do this yet."));
    }
    function showAnswer(answer) {
        if (answer.text && answer.alert) {
            answerDialog.load().text = answer.text;
            answerDialog.open();
        } else if (answer.text) {
            win.showConfirmation(answer.text);
        }
        if (answer.url)
            win.openUnseenLink(answer.url);
    }

    // ---- keyboard
    function pressKey(row, column, key) {
        const place = { thread: threadId, message_id: thread.keyboard.message_id, row: row, column: column };
        switch (key.kind) {
        case "text":
            sendKey(place);
            break;
        case "phone":
            phoneDialog.load().place = place;
            phoneDialog.open();
            break;
        case "location":
            locationDialog.load().messageId = thread.keyboard.message_id;
            locationDialog.open();
            break;
        default:
            notYet();
        }
    }
    function sendKey(place) {
        if (keyCommand.busy)
            return;
        keyCommand.key = place.row + ":" + place.column;
        keyCommand.run(Teleling.request("keyboard_press", place));
    }
    // The answer the bot asked for is not wanted: it does not ask again.
    function dropKeyboard(messageId) {
        Teleling.claim(Teleling.request("keyboard_hide", { thread: threadId, message_id: messageId }));
    }
    PendingCommand {
        id: keyCommand
        property string key
        handlesErrors: true
        onFailed: (error, text) => root.win.showConfirmation(error === "not_found" ? i18n("The bot has changed its keyboard meanwhile.") : text)
    }

    LazyPopup {
        id: answerDialog
        objectName: "botAnswerDialog"
        sourceComponent: Kirigami.Dialog {
            property alias text: answerText.text
            title: i18nc("@title:dialog", "Answer of the bot")
            standardButtons: Kirigami.Dialog.Close
            preferredWidth: Kirigami.Units.gridUnit * 20
            padding: Kirigami.Units.largeSpacing
            ColumnLayout {
                QQC2.Label {
                    id: answerText
                    objectName: "botAnswer"
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                }
            }
        }
    }
    LazyPopup {
        id: phoneDialog
        objectName: "botPhoneDialog"
        sourceComponent: ConfirmDialog {
            property var place
            title: i18nc("@title:dialog", "Send your phone number?")
            subtitle: i18n("“%1” learns your phone number and your name.", Style.plain(root.thread.title || ""))
            actionText: i18nc("@action:button", "Send")
            actionIcon: "document-send"
            onConfirmed: root.sendKey(place)
        }
    }
    LazyPopup {
        id: locationDialog
        objectName: "botLocationDialog"
        sourceComponent: LocationDialog {
            property var messageId
            chatTitle: root.thread.title || ""
            onConfirmed: place => Teleling.send({ thread: root.threadId, location: place, reply_to: root.thread.kind === "group" ? messageId : 0 })
        }
    }
}
