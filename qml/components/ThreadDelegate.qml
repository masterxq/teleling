// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// One row of the chat list: picture, name, time, last message (or typing/draft), unread count, pinned, muted.
QQC2.ItemDelegate {
    id: root

    required property int index
    required property string threadId
    required property string kind
    required property string title
    required property string avatar
    required property string lastSnippet
    required property string lastAuthor
    required property string timeText
    required property int unread
    required property bool muted
    required property string draft
    required property var typing
    required property bool blocked
    required property bool pinned
    required property bool verified
    required property bool online
    required property int unreadMentions
    // Marked as unread without new messages.
    required property bool markedUnread
    // Delivery state of our own last message (empty for others' messages).
    required property string lastStatus
    // The topic of a forum, else null.
    required property var topic

    property bool current: false
    // Search text to mark in the snippet (a message hit in the search).
    property string highlight

    signal longPressed()

    width: ListView.view ? ListView.view.width : implicitWidth
    implicitHeight: Math.round(Kirigami.Units.gridUnit * 4)
    leftPadding: Kirigami.Units.largeSpacing
    rightPadding: Kirigami.Units.largeSpacing
    highlighted: current

    background: Rectangle {
        color: root.current ? Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.highlightColor, 0.18)
             : root.pressed ? Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.08)
             : root.hovered ? Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.04)
             : "transparent"
    }

    // Right click opens the menu. Touch points ignore acceptedButtons, so fingers must be excluded here or every tap
    // would open the menu as well.
    TapHandler {
        acceptedButtons: Qt.RightButton
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onTapped: root.longPressed()
    }
    onPressAndHold: longPressed()

    contentItem: RowLayout {
        spacing: Kirigami.Units.largeSpacing

        ThreadAvatar {
            key: root.threadId
            kind: root.kind
            path: root.avatar
            name: root.title
            topic: root.topic
            Layout.preferredWidth: Math.round(Kirigami.Units.gridUnit * 2.8)
            Layout.preferredHeight: Layout.preferredWidth
            Rectangle {
                visible: root.online && root.kind === "contact"
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                width: Math.round(parent.width * 0.28)
                height: width
                radius: width / 2
                color: Kirigami.Theme.positiveTextColor
                border.width: 2
                border.color: Kirigami.Theme.backgroundColor
                Accessible.name: i18nc("person", "online")
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Math.round(Kirigami.Units.smallSpacing / 2)

            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Math.ceil(implicitWidth)
                    text: root.title
                    font.weight: root.unread > 0 ? Font.Bold : Font.DemiBold
                    elide: Text.ElideRight
                    maximumLineCount: 1
                }
                VerifiedBadge {
                    visible: root.verified
                }
                Kirigami.Icon {
                    objectName: "closedMark"
                    visible: !!root.topic && !!root.topic.closed
                    source: "object-locked"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: implicitWidth
                    color: Kirigami.Theme.disabledTextColor
                    Accessible.name: i18nc("topic of a forum", "Closed")
                }
                Item {
                    Layout.fillWidth: true
                }
                Kirigami.Icon {
                    visible: root.muted
                    source: "notifications-disabled"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: implicitWidth
                    color: Kirigami.Theme.disabledTextColor
                }
                QQC2.Label {
                    text: root.timeText
                    font.pointSize: Style.smallPt
                    color: root.unread > 0 && !root.muted ? Style.accentText : Kirigami.Theme.disabledTextColor
                    font.weight: root.unread > 0 ? Font.DemiBold : Font.Normal
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                readonly property bool showStatus: root.typing.length === 0 && !root.blocked && root.draft.length === 0
                // Our last message did not go out: a warning instead of the ticks.
                Kirigami.Icon {
                    visible: parent.showStatus && root.lastStatus === "failed"
                    source: "dialog-warning"
                    color: Kirigami.Theme.negativeTextColor
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: implicitWidth
                    Accessible.name: i18nc("chat list, the last message", "Not sent")
                }
                StatusTicks {
                    visible: parent.showStatus && root.lastStatus.length > 0 && root.lastStatus !== "failed"
                    status: root.lastStatus
                    color: root.lastStatus === "read" ? Style.accentText : Kirigami.Theme.disabledTextColor
                }
                QQC2.Label {
                    id: snippet
                    Layout.fillWidth: true
                    textFormat: Text.StyledText
                    elide: Text.ElideRight
                    maximumLineCount: 1
                    font.pointSize: Kirigami.Theme.defaultFont.pointSize * 0.95
                    color: root.typing.length > 0 ? Style.accentText : Kirigami.Theme.disabledTextColor
                    font.italic: root.typing.length > 0
                    text: {
                        if (root.typing.length > 0)
                            return root.kind === "group" ? i18nc("%1 is a name", "%1 is typing…", root.typing[0]) : i18n("typing…");
                        if (root.blocked)
                            return i18n("Blocked");
                        if (root.draft.length > 0)
                            return "<font color=\"" + Kirigami.Theme.negativeTextColor + "\">" + i18nc("chat list, unsent text", "Draft:") + "</font> "
                                   + Style.linkify(root.draft).replace(/<[^>]*>/g, " ");
                        const failed = root.lastStatus === "failed"
                            ? "<font color=\"" + Kirigami.Theme.negativeTextColor + "\">" + i18nc("chat list, the last message", "Not sent:") + "</font> " : "";
                        const body = failed + (root.highlight.length > 0 ? Style.highlight(root.lastSnippet.replace(/\n/g, " "), root.highlight, Kirigami.Theme.textColor)
                                                               : root.lastSnippet.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/\n/g, " "));
                        if (root.kind === "group" && root.lastAuthor.length > 0)
                            return "<b>" + root.lastAuthor.replace(/</g, "&lt;") + ":</b> " + body;
                        return body;
                    }
                }
                // Someone wrote to us in particular: also in a muted chat.
                UnreadBadge {
                    visible: root.unreadMentions > 0
                    symbol: "@"
                    Accessible.name: i18np("%1 unread mention", "%1 unread mentions", root.unreadMentions)
                }
                UnreadBadge {
                    objectName: "unreadBadge"
                    count: root.unread
                    dot: root.markedUnread
                    muted: root.muted
                }
                Kirigami.Icon {
                    visible: root.pinned && root.unread === 0 && !root.markedUnread
                    source: "pin"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: implicitWidth
                    color: Kirigami.Theme.disabledTextColor
                    Accessible.name: i18nc("chat list", "Pinned")
                }
            }
        }
    }
}
