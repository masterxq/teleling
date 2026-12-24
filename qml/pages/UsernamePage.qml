// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// The username: others find the account by it, without the number.
FormPage {
    id: page

    readonly property string current: Teleling.profile.username || ""
    readonly property string typed: nameField.text.trim().replace(/^@/, "")
    readonly property bool plausible: /^[A-Za-z][A-Za-z0-9_]{4,31}$/.test(typed)
    // Answer of Telegram for the name it is about.
    property string checkedName
    property string checkedState
    readonly property string state_: typed === checkedName ? checkedState : ""

    title: i18nc("@title", "Username")
    firstField: nameField

    function save(name) {
        run("username_set", { username: name }, () => {
            close();
            applicationWindow().showConfirmation(name ? i18n("Username saved") : i18n("Username removed"));
        });
    }

    // Asks once typing pauses: every question goes to Telegram.
    Timer {
        id: pause
        interval: 700
        onTriggered: {
            if (!page.plausible || page.typed === page.current || page.typed === page.checkedName)
                return;
            checkCommand.name = page.typed;
            checkCommand.run(Teleling.account("username_check", { username: page.typed }));
        }
    }
    PendingCommand {
        id: checkCommand
        property string name
        handlesErrors: true
        onSucceeded: data => {
            page.checkedName = name;
            page.checkedState = data.state;
            pause.restart();
        }
        onFailed: (error, text) => page.problem = page.sentence(text)
    }

    QQC2.Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: i18n("People can find you by your username and write to you without knowing your number.")
    }
    TouchField {
        id: nameField
        objectName: "usernameField"
        placeholderText: i18nc("@info:placeholder", "Username")
        text: page.current
        maximumLength: 33
        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
        onTextEdited: {
            page.problem = "";
            pause.restart();
        }
        onAccepted: if (saveButton.enabled) page.save(page.typed)
    }
    QQC2.Label {
        objectName: "usernameState"
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        font.pointSize: Style.smallPt
        readonly property bool good: page.state_ === "free"
        color: good ? Kirigami.Theme.positiveTextColor : ["taken", "invalid", "purchasable"].includes(page.state_) ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor
        text: page.typed === page.current && page.current ? "https://t.me/" + page.current
            : !page.plausible ? i18n("5 to 32 characters: letters, digits and underscores, beginning with a letter.")
            : good ? i18n("“%1” is free.", page.typed)
            : page.state_ === "taken" ? i18n("Somebody else has “%1”.", page.typed)
            : page.state_ === "invalid" ? i18n("“%1” is not possible.", page.typed)
            : page.state_ === "purchasable" ? i18n("“%1” is only for sale, on fragment.com.", page.typed)
            : i18n("Checking…")
    }
    MainButton {
        id: saveButton
        objectName: "formSubmit"
        enabled: page.state_ === "free" && page.typed !== page.current && !page.busy
        text: i18nc("@action:button", "Save")
        onClicked: page.save(page.typed)
    }
    SideButton {
        visible: page.current.length > 0
        enabled: !page.busy
        text: i18nc("@action:button", "Remove username")
        onClicked: removeDialog.open()
    }

    ConfirmDialog {
        id: removeDialog
        title: i18nc("@title:dialog", "Remove the username?")
        subtitle: i18n("Links to your account stop working, and somebody else can take the name.")
        actionText: i18nc("@action:button", "Remove")
        actionIcon: "edit-delete"
        onConfirmed: page.save("")
    }
}
