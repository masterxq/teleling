// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Another way on, below the main button of a form.
QQC2.Button {
    Layout.fillWidth: true
    implicitHeight: Style.touchTarget
    flat: true
}
