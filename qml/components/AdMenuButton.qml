// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.teleling.ui

// Opens the menu of an ad, if it has one.
QQC2.ToolButton {
    property var ad: null
    property AdActions actions

    objectName: "adMenuButton"
    visible: !!actions && actions.hasMenu(ad)
    implicitWidth: Style.touchTarget
    implicitHeight: Style.touchTarget
    icon.name: "overflow-menu"
    icon.width: Kirigami.Units.iconSizes.small
    icon.height: Kirigami.Units.iconSizes.small
    display: QQC2.AbstractButton.IconOnly
    text: i18nc("@action:button", "Menu of the ad")
    onClicked: actions.openMenu(ad)
}
