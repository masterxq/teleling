// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// The sponsored message of a chat with a bot, a bar above the messages. All of its text is there: it is short, and it
// counts as seen only as a whole.
QQC2.ItemDelegate {
    id: root

    property var ad: null
    property AdActions actions
    property alias seen: seen

    readonly property string picture: !ad ? "" : ad.photo || (ad.media ? ad.media.thumb || (ad.media.kind === "image" ? ad.media.file : "") : "")

    objectName: "adBar"
    visible: !!ad
    height: ad ? implicitHeight : 0
    topPadding: Kirigami.Units.smallSpacing
    bottomPadding: Kirigami.Units.smallSpacing
    leftPadding: Kirigami.Units.largeSpacing
    rightPadding: 0
    Accessible.name: ad ? label.text + ": " + ad.title : ""
    onClicked: actions.open(ad)
    onPressAndHold: actions.openMenu(ad)
    TapHandler {
        acceptedButtons: Qt.RightButton
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onTapped: root.actions.openMenu(root.ad)
    }

    background: Rectangle {
        color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, root.pressed ? 0.15 : 0.05)
        Kirigami.Separator {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
        }
    }

    contentItem: RowLayout {
        spacing: Kirigami.Units.largeSpacing
        Item {
            Layout.fillWidth: true
            implicitHeight: textColumn.implicitHeight
            ColumnLayout {
                id: textColumn
                width: parent.width
                spacing: 0
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    QQC2.Label {
                        id: label
                        objectName: "adLabel"
                        Layout.alignment: Qt.AlignTop
                        text: root.ad && root.ad.recommended ? i18nc("kind of advertisement", "Recommended") : i18nc("kind of advertisement", "Ad")
                        font.pointSize: Style.smallPt
                        color: Style.subtle(Kirigami.Theme)
                    }
                    QQC2.Label {
                        objectName: "adTitle"
                        Layout.fillWidth: true
                        text: root.ad ? root.ad.title || "" : ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        font.weight: Font.DemiBold
                        font.pointSize: Style.smallPt
                        color: Style.adColor(root.ad ? root.ad.color : 0)
                    }
                }
                QQC2.Label {
                    objectName: "adBody"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: root.ad ? Style.richText(root.ad.body || "", [], root.ad.styles, true) : ""
                    textFormat: Text.StyledText
                    wrapMode: Text.Wrap
                    font.pointSize: Style.smallPt
                    onLinkActivated: root.actions.open(root.ad)
                }
            }
            AdSeen {
                id: seen
                ad: root.ad ? root.ad.id : ""
                onSeen: root.actions.viewed(root.ad)
            }
        }
        ThreadAvatar {
            objectName: "adPhoto"
            visible: root.picture.length > 0
            Layout.preferredWidth: Kirigami.Units.gridUnit * 2
            Layout.preferredHeight: Layout.preferredWidth
            path: root.picture
            name: root.ad ? root.ad.title || "" : ""
        }
        AdMenuButton {
            ad: root.ad
            actions: root.actions
        }
    }
}
