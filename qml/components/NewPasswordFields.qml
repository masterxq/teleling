// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// A new password, twice, with an optional hint.
ColumnLayout {
    id: root

    readonly property bool complete: passwordField.text.length > 0 && passwordField.text === repeatField.text && !hintTells
    readonly property bool hintTells: hintField.text.length > 0 && hintField.text === passwordField.text
    property alias hint: hintField.text
    property alias field: passwordField

    signal accepted()

    // The password, and both fields empty.
    function take() {
        repeatField.clear();
        return passwordField.take();
    }

    Layout.fillWidth: true
    spacing: Kirigami.Units.largeSpacing

    SecretField {
        id: passwordField
        objectName: "newPassword"
        placeholderText: i18nc("@info:placeholder", "New password")
        onAccepted: repeatField.forceActiveFocus()
    }
    SecretField {
        id: repeatField
        objectName: "repeatPassword"
        placeholderText: i18nc("@info:placeholder", "Repeat the new password")
        onAccepted: hintField.forceActiveFocus()
    }
    TouchField {
        id: hintField
        objectName: "passwordHint"
        placeholderText: i18nc("@info:placeholder", "Hint (optional)")
        maximumLength: 255
        onAccepted: if (root.complete) root.accepted()
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.Wrap
        font.pointSize: Style.smallPt
        color: Kirigami.Theme.negativeTextColor
        text: root.hintTells ? i18n("The hint must not be the password: it is shown to everyone who tries to log in.")
            : repeatField.text.length > 0 && !repeatField.activeFocus && repeatField.text !== passwordField.text ? i18n("The two passwords are not the same.") : ""
    }
}
