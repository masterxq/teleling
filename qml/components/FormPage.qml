// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// A page with a few fields that sends one command after another to the core and shows what went wrong itself.
Kirigami.ScrollablePage {
    id: page

    property string problem
    readonly property bool busy: command.busy
    default property alias fields: column.data
    // The field to type into first.
    property Item firstField

    // Runs an account command; done(data) once it worked.
    function run(cmd, values, done) {
        runId(() => Teleling.account(cmd, values || {}), done);
    }
    // The same for any command; start() gives its id.
    function runId(start, done) {
        if (busy)
            return;
        problem = "";
        command.done = done || null;
        command.run(start());
    }
    function close() {
        const layers = applicationWindow().pageStack.layers;
        if (layers.currentItem === page)
            layers.pop();
    }
    function sentence(text) {
        return text.charAt(0).toUpperCase() + text.slice(1) + (/[.!?]$/.test(text) ? "" : ".");
    }

    QQC2.StackView.onActivated: if (firstField) firstField.forceActiveFocus()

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
        }
    }

    footer: BusyBar {
        running: page.busy
    }

    ColumnLayout {
        spacing: 0
        Kirigami.InlineMessage {
            objectName: "formProblem"
            Layout.fillWidth: true
            Layout.bottomMargin: Kirigami.Units.largeSpacing
            visible: page.problem.length > 0
            type: Kirigami.MessageType.Error
            text: page.problem
        }
        ColumnLayout {
            id: column
            Layout.fillWidth: true
            Layout.maximumWidth: Kirigami.Units.gridUnit * 24
            Layout.alignment: Qt.AlignHCenter
            spacing: Kirigami.Units.largeSpacing
        }
    }
}
