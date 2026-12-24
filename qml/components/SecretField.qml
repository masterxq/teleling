// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Field for a password: covered, and nothing for the keyboard to learn from. take() empties it as it is sent.
Kirigami.PasswordField {
    Layout.fillWidth: true
    implicitHeight: Style.touchTarget
    inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
    Accessible.name: placeholderText

    function take() {
        const value = text;
        clear();
        return value;
    }
}
