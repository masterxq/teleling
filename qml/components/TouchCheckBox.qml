// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.ui

// Check box as high as a finger whose text may need several lines.
QQC2.CheckBox {
    id: root
    Layout.fillWidth: true
    implicitHeight: Math.max(Style.touchTarget, contentItem.implicitHeight + topPadding + bottomPadding)
    contentItem: QQC2.Label {
        leftPadding: root.indicator ? root.indicator.width + Kirigami.Units.largeSpacing : 0
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.Wrap
        text: root.text
    }
}
