// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// A sticker or GIF of the collection as a still picture. Its file is asked for once the cell has been on screen for a
// moment; without a still picture the emoji stands for it.
Item {
    id: root

    // As from the core: file_id, thumb_id, format, thumb_format, file, thumb, emoji, preview
    property int fileId: 0
    property int thumbId: 0
    property string format
    property string thumbFormat
    property string file
    property string thumb
    property string emoji
    property string preview

    // The file with a still picture, 0 for none.
    readonly property bool thumbIsStill: ["webp", "png", "jpeg"].includes(thumbFormat) && (thumbId > 0 || thumb.length > 0)
    readonly property int stillId: thumbIsStill ? thumbId : format === "webp" ? fileId : 0
    readonly property string known: thumbIsStill ? thumb : format === "webp" ? file : ""
    property string arrived
    property int asked: 0

    function want() {
        if (asked > 0)
            Teleling.dropFile(asked);
        arrived = stillId > 0 ? Teleling.fileOf(stillId) : "";
        asked = known.length === 0 && arrived.length === 0 ? stillId : 0;
        if (asked > 0)
            Teleling.wantFile(asked);
    }
    onStillIdChanged: want()
    Component.onCompleted: want()
    Component.onDestruction: if (asked > 0) Teleling.dropFile(asked)

    Connections {
        target: Teleling
        enabled: root.asked > 0
        function onFileReady(id, path) {
            if (id !== root.asked)
                return;
            root.asked = 0;
            root.arrived = path;
        }
    }

    Image {
        id: picture
        anchors.fill: parent
        source: root.known || root.arrived ? Teleling.fileUrl(root.known || root.arrived) : root.preview
        fillMode: root.format ? Image.PreserveAspectFit : Image.PreserveAspectCrop
        asynchronous: true
        sourceSize.width: Math.round(root.width * Screen.devicePixelRatio)
        sourceSize.height: Math.round(root.height * Screen.devicePixelRatio)
    }
    QQC2.Label {
        anchors.centerIn: parent
        visible: picture.status !== Image.Ready
        opacity: 0.5
        text: root.emoji
        font.pointSize: Math.max(1, root.height * 0.3)
    }
}
