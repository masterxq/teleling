// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.ui

// One person or chat in a list: picture, name (or the subtitle if there is no name), subtitle, and optionally a note
// or a busy indicator.
QQC2.ItemDelegate {
    id: root

    // Id of the user or chat; "p:<number>" for phone book entries.
    property string avatarKey
    property string avatarKind: "contact"
    property string avatarPath
    // See ThreadAvatar.topic.
    property var avatarTopic: null
    property string name
    property string subtitle
    property bool busy: false
    // Short note at the end of the row, e.g. the role in a group.
    property string trailingText

    width: ListView.view ? ListView.view.width : implicitWidth
    implicitHeight: Kirigami.Units.gridUnit * 3.4
    Accessible.name: name || subtitle

    contentItem: RowLayout {
        spacing: Kirigami.Units.largeSpacing
        ThreadAvatar {
            Layout.preferredWidth: Kirigami.Units.gridUnit * 2.4
            Layout.preferredHeight: Layout.preferredWidth
            key: root.avatarKey
            kind: root.avatarKind
            path: root.avatarPath
            topic: root.avatarTopic
            name: root.name
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            QQC2.Label {
                Layout.fillWidth: true
                text: root.name || root.subtitle
                elide: Text.ElideRight
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: root.name.length > 0 && text.length > 0 && text !== root.name
                text: root.subtitle
                font.pointSize: Style.smallPt
                color: Kirigami.Theme.disabledTextColor
                elide: Text.ElideRight
            }
        }
        QQC2.Label {
            visible: text.length > 0
            text: root.trailingText
            font.pointSize: Style.smallPt
            color: Kirigami.Theme.disabledTextColor
        }
        QQC2.BusyIndicator {
            Layout.preferredWidth: Kirigami.Units.iconSizes.medium
            Layout.preferredHeight: Layout.preferredWidth
            visible: running
            running: root.busy
        }
    }
}
