// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// A picture, video or animation in a message, given its size by the user of this item: the still picture, over it the
// download state or the play mark. Videos are played on a page of their own (no player per message in the chat).
Item {
    id: root

    // attachment object of the message {message_id, index, kind, file, thumb, state, progress, ...}
    required property var attachment
    // As Kirigami.ShadowedRectangle.corners
    property real topLeftRadius: Kirigami.Units.smallSpacing * 2
    property real topRightRadius: topLeftRadius
    property real bottomLeftRadius: topLeftRadius
    property real bottomRightRadius: topLeftRadius
    property bool interactive: true
    // Download state and play mark
    property bool marks: true

    readonly property bool moving: attachment.kind === "video" || attachment.kind === "animation"
    readonly property string fileState: attachment.state || "remote"
    readonly property bool ready: (fileState === "ready" || fileState === "uploading") && (attachment.file || "").length > 0
    readonly property bool busy: fileState === "loading" || fileState === "uploading"
    // Covered until tapped (spoiler).
    property bool covered: !!attachment.spoiler
    // Height per width: as sent, else of the loaded picture, else 3:4.
    readonly property real aspect: attachment.width > 0 && attachment.height > 0 ? attachment.height / attachment.width
        : img.status === Image.Ready && img.implicitWidth > 0 ? img.implicitHeight / img.implicitWidth : 0.75

    signal opened()
    signal downloadRequested()
    signal cancelRequested()
    // The tap was meant for this item.
    signal claimed()

    Accessible.role: Accessible.Button
    Accessible.name: attachment.kind === "video" ? i18n("Video") : attachment.kind === "animation" ? i18n("Animation") : i18n("Picture")

    // Placeholder until the picture is there.
    Kirigami.ShadowedRectangle {
        anchors.fill: parent
        corners.topLeftRadius: root.topLeftRadius
        corners.topRightRadius: root.topRightRadius
        corners.bottomLeftRadius: root.bottomLeftRadius
        corners.bottomRightRadius: root.bottomRightRadius
        color: Style.incomingBubble(Kirigami.Theme)
    }
    Image {
        id: img
        anchors.fill: parent
        source: root.attachment.thumb ? Teleling.fileUrl(root.attachment.thumb)
              : root.ready && !root.moving ? Teleling.fileUrl(root.attachment.file) : (root.attachment.preview || "")
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        autoTransform: true
        sourceSize.width: Math.round(root.width * 2)
        visible: !root.covered
        // Rounded corners through a layer, as Kirigami.Avatar does: the layer holds the cropped picture, while a
        // ShadowedTexture fed with the Image would stretch its whole texture. The software renderer has no layers and
        // shows square corners.
        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
        layer.effect: Kirigami.ShadowedTexture {
            corners.topLeftRadius: root.topLeftRadius
            corners.topRightRadius: root.topRightRadius
            corners.bottomLeftRadius: root.bottomLeftRadius
            corners.bottomRightRadius: root.bottomRightRadius
        }
    }
    Rectangle {
        id: badge
        anchors.centerIn: parent
        visible: root.marks && (root.covered || !root.ready || root.busy || root.moving || img.status === Image.Loading)
        // A plain play mark is round.
        readonly property bool mark: !root.covered && root.ready && !root.busy && root.moving
        width: Math.max(Style.touchTarget, mark ? 0 : badgeColumn.implicitWidth + Kirigami.Units.largeSpacing * 2)
        height: mark ? width : badgeColumn.implicitHeight + Kirigami.Units.largeSpacing * 2
        radius: mark ? width / 2 : Kirigami.Units.largeSpacing
        color: Qt.rgba(0, 0, 0, 0.55)
        ColumnLayout {
            id: badgeColumn
            anchors.centerIn: parent
            spacing: Kirigami.Units.smallSpacing
            QQC2.BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                visible: running
                running: !root.covered && (root.busy || (root.ready && img.status === Image.Loading))
                implicitWidth: Kirigami.Units.iconSizes.medium
                implicitHeight: implicitWidth
            }
            Kirigami.Icon {
                Layout.alignment: Qt.AlignHCenter
                visible: root.covered || !root.busy && (!root.ready || root.moving)
                source: root.covered ? "view-hidden" : root.fileState === "failed" ? "dialog-warning" : root.ready ? "media-playback-start" : "download"
                implicitWidth: Kirigami.Units.iconSizes.medium
                implicitHeight: implicitWidth
                color: "white"
                isMask: true
            }
            QQC2.Label {
                Layout.alignment: Qt.AlignHCenter
                visible: text.length > 0
                text: root.covered ? i18nc("covered picture", "Tap to show")
                    : root.fileState === "failed" ? i18nc("image download", "Failed, tap to retry")
                    : root.busy ? (root.attachment.progress > 0 ? i18nc("progress in percent", "%1%", Math.round(root.attachment.progress * 100)) : "")
                    : root.ready ? "" : Teleling.formatSize(root.attachment.size || 0)
                font.pointSize: Style.smallPt
                color: "white"
            }
        }
    }
    // Length of a video
    Rectangle {
        visible: !root.covered && root.attachment.kind === "video" && root.attachment.duration_ms > 0
        x: Kirigami.Units.smallSpacing * 1.5
        y: x
        width: lengthLabel.implicitWidth + Kirigami.Units.largeSpacing
        height: lengthLabel.implicitHeight + Kirigami.Units.smallSpacing
        radius: height / 2
        color: Qt.rgba(0, 0, 0, 0.45)
        QQC2.Label {
            id: lengthLabel
            anchors.centerIn: parent
            text: Style.formatDuration(root.attachment.duration_ms || 0)
            font.pointSize: Style.smallPt * 0.92
            color: "white"
        }
    }
    TapHandler {
        enabled: root.interactive
        onTapped: {
            root.claimed();
            if (root.covered)
                root.covered = false;
            else if (root.fileState === "loading")
                root.cancelRequested();
            else if (root.ready)
                root.opened();
            else
                root.downloadRequested();
        }
    }
}
