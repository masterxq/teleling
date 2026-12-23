// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import org.kde.kirigami as Kirigami
import org.teleling.ui

// The mark of the app behind the chats and the chat list: tells at a glance which messenger is open. It stands still
// behind the scrolling content: one cached picture, drawn once per theme and size.
Image {
    readonly property real side: Math.round(Math.min(parent.width * 0.72, parent.height * 0.5, Kirigami.Units.gridUnit * 22))

    anchors.centerIn: parent
    width: side
    height: side
    sourceSize: Qt.size(side, side)
    source: "qrc:/qt/qml/org/teleling/ui/images/teleling-mark-" + (Style.dark ? "dark" : "light") + ".svg"
    opacity: Style.dark ? 0.16 : 0.12
    // Decoration only.
    Accessible.ignored: true
}
