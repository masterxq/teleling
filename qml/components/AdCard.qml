// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// A sponsored message below the posts of a channel. Not a message: it has a frame and says what it is, a tap leads to
// what it advertises, and it has its own menu.
Item {
    id: root

    property var ad: null
    property AdActions actions
    property real maxWidth: Kirigami.Units.gridUnit * 20
    property alias seen: seen

    readonly property color tint: Style.adColor(ad ? ad.color : 0)
    readonly property var media: ad ? ad.media : null
    property bool spoilersRevealed: false
    onAdChanged: spoilersRevealed = false

    implicitHeight: frame.height

    Rectangle {
        id: frame
        x: Kirigami.Units.largeSpacing
        width: Math.min(root.maxWidth, root.width - 2 * Kirigami.Units.largeSpacing)
        height: content.implicitHeight + Kirigami.Units.largeSpacing
        radius: Style.bubbleRadius
        color: Kirigami.Theme.backgroundColor
        border.width: 1
        border.color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.25)

        MouseArea {
            objectName: "adArea"
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: mouse => mouse.button === Qt.RightButton ? root.actions.openMenu(root.ad) : root.actions.open(root.ad)
            onPressAndHold: root.actions.openMenu(root.ad)
        }

        ColumnLayout {
            id: content
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: Kirigami.Units.largeSpacing
            anchors.rightMargin: Kirigami.Units.largeSpacing
            spacing: Kirigami.Units.smallSpacing

            RowLayout {
                Layout.fillWidth: true
                Layout.rightMargin: -Kirigami.Units.largeSpacing
                Layout.minimumHeight: Style.touchTarget
                QQC2.Label {
                    objectName: "adLabel"
                    Layout.fillWidth: true
                    text: root.ad && root.ad.recommended ? i18nc("kind of advertisement", "Recommended") : i18nc("kind of advertisement", "Sponsored")
                    font.pointSize: Style.smallPt
                    color: Style.subtle(Kirigami.Theme)
                    elide: Text.ElideRight
                }
                AdMenuButton {
                    ad: root.ad
                    actions: root.actions
                }
            }

            MediaAttachment {
                id: mediaItem
                objectName: "adMedia"
                visible: !!root.media
                attachment: root.media || ({})
                covered: false
                // An animation shows its still picture: the tap does not play it.
                marks: !!root.media && root.media.kind === "video"
                interactive: false
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(Kirigami.Units.gridUnit * 5, Math.min(Kirigami.Units.gridUnit * 15, width * aspect))
                MouseArea {
                    objectName: "adMediaArea"
                    anchors.fill: parent
                    onClicked: root.actions.openMedia(root.ad)
                    onPressAndHold: root.actions.openMenu(root.ad)
                }
            }

            Item {
                Layout.fillWidth: true
                implicitHeight: textColumn.implicitHeight
                ColumnLayout {
                    id: textColumn
                    width: parent.width
                    spacing: Kirigami.Units.smallSpacing
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.largeSpacing
                        ThreadAvatar {
                            objectName: "adPhoto"
                            visible: !!root.ad && !!root.ad.photo
                            Layout.preferredWidth: Kirigami.Units.gridUnit * 2
                            Layout.preferredHeight: Layout.preferredWidth
                            path: root.ad ? root.ad.photo || "" : ""
                            name: root.ad ? root.ad.title || "" : ""
                        }
                        QQC2.Label {
                            objectName: "adTitle"
                            Layout.fillWidth: true
                            text: root.ad ? root.ad.title || "" : ""
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            font.weight: Font.DemiBold
                            color: root.tint
                        }
                    }
                    QQC2.Label {
                        objectName: "adBody"
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: root.ad ? Style.richText(root.ad.body || "", [], root.ad.styles, root.spoilersRevealed) : ""
                        textFormat: Text.StyledText
                        wrapMode: Text.Wrap
                        // Whatever is linked in it leads to what is advertised.
                        onLinkActivated: link => {
                            if (link === "spoiler:")
                                root.spoilersRevealed = true;
                            else
                                root.actions.open(root.ad);
                        }
                    }
                }
                AdSeen {
                    id: seen
                    ad: root.ad ? root.ad.id : ""
                    onSeen: root.actions.viewed(root.ad)
                }
            }

            QQC2.Button {
                objectName: "adButton"
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                visible: text.length > 0
                implicitHeight: Style.touchTarget
                text: root.ad ? root.ad.button || "" : ""
                onClicked: root.actions.open(root.ad)
            }
        }
    }
}
