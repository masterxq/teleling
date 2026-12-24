// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// A page of cards about the account. What it shows is asked from Telegram each time it opens (loadCommand); the core
// keeps no copy.
FormCard.FormCardPage {
    id: page

    property string loadCommand
    property var loadFields: ({})
    // The answer to loadCommand; changes made on the page are written into it.
    property var result: ({})
    property bool loaded: false
    property string problem
    property string lastError
    readonly property bool busy: command.busy

    signal failed(string error)

    function reload() {
        if (!loadCommandRun.busy && loadCommand)
            loadCommandRun.run(Teleling.account(loadCommand, loadFields));
    }
    // Runs an account command; done(data) once it worked.
    function run(cmd, values, done) {
        runId(() => Teleling.account(cmd, values || {}), done);
    }
    function runId(start, done) {
        if (busy)
            return;
        problem = "";
        command.done = done || null;
        command.run(start());
    }
    function patch(changes) {
        result = Object.assign({}, result, changes);
    }
    function sentence(text) {
        return text.charAt(0).toUpperCase() + text.slice(1) + (/[.!?]$/.test(text) ? "" : ".");
    }

    Component.onCompleted: reload()

    PendingCommand {
        id: loadCommandRun
        handlesErrors: true
        onSucceeded: data => {
            page.problem = "";
            page.result = data;
            page.loaded = true;
        }
        onFailed: (error, text) => page.problem = page.sentence(text)
    }
    PendingCommand {
        id: command
        property var done: null
        handlesErrors: true
        onSucceeded: data => {
            const next = done;
            done = null;
            if (next)
                next(data);
        }
        onFailed: (error, text) => {
            page.problem = page.sentence(text);
            page.flickable.contentY = 0;
            page.failed(error);
        }
    }
    Connections {
        target: Teleling
        function onConnectionChanged() {
            if (!page.loaded && Teleling.connectionState === "online")
                page.reload();
        }
    }

    footer: BusyBar {
        running: loadCommandRun.busy || page.busy
    }

    Kirigami.InlineMessage {
        objectName: "pageProblem"
        Layout.fillWidth: true
        Layout.margins: Kirigami.Units.largeSpacing
        visible: page.problem.length > 0
        type: Kirigami.MessageType.Error
        text: page.problem
        actions: [
            Kirigami.Action {
                visible: !page.loaded
                icon.name: "view-refresh"
                text: i18nc("@action:button", "Try Again")
                onTriggered: page.reload()
            }
        ]
    }
}
