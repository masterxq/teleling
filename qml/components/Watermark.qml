// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.teleling.ui

// The mark of the app, repeated behind the chats and the chat list: tells at a glance which messenger is open, also
// between the bubbles of a full chat. It stands still behind the scrolling content: one small picture, drawn once
// per theme and repeated by the renderer.
Item {
    anchors.fill: parent
    clip: true
    // Decoration only.
    Accessible.ignored: true

    Image {
        // The picture has the pixels of the screen; the item is scaled back to them.
        readonly property real ratio: Math.max(1, Screen.devicePixelRatio)
        readonly property int side: Math.round(Kirigami.Units.gridUnit * 8 * ratio)

        width: Math.ceil(parent.width * ratio)
        height: Math.ceil(parent.height * ratio)
        scale: 1 / ratio
        transformOrigin: Item.TopLeft
        fillMode: Image.Tile
        horizontalAlignment: Image.AlignLeft
        verticalAlignment: Image.AlignTop
        sourceSize: Qt.size(side, side)
        source: "qrc:/qt/qml/org/teleling/ui/images/teleling-pattern-" + (Style.dark ? "dark" : "light") + ".svg"
    }
}
