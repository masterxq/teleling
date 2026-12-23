// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtMultimedia
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Full-window picture with pinch zoom (a local file or an image:// URL, for phone book photos), or a video.
Kirigami.Page {
    id: page

    property string source
    // image, video or animation (a video without sound that repeats)
    property string kind: "image"
    readonly property bool video: kind !== "image"
    // The chat allows to pass its content on.
    property bool canSave: true
    readonly property bool localFile: !source.startsWith("image:")

    title: video ? i18nc("@title", "Video") : i18nc("@title", "Image")
    padding: 0
    Kirigami.Theme.colorSet: Kirigami.Theme.Complementary
    Kirigami.Theme.inherit: false

    actions: [
        Kirigami.Action {
            visible: page.localFile && page.canSave
            icon.name: "document-open"
            text: i18nc("@action:button", "Open with…")
            onTriggered: Qt.openUrlExternally(Teleling.fileUrl(page.source))
        }
    ]

    Rectangle {
        anchors.fill: parent
        color: "black"
    }

    Flickable {
        id: flick
        anchors.fill: parent
        visible: !page.video
        contentWidth: Math.max(width, image.width * image.scale)
        contentHeight: Math.max(height, image.height * image.scale)
        clip: true

        Image {
            id: image
            width: flick.width
            height: flick.height
            source: page.video ? "" : page.localFile ? Teleling.fileUrl(page.source) : page.source
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            // Photos of a phone camera are stored sideways with the turn in their EXIF data.
            autoTransform: true
            transformOrigin: Item.TopLeft
            PinchHandler {
                target: image
                minimumScale: 1
                maximumScale: 6
                rotationAxis.enabled: false
            }
            TapHandler {
                onDoubleTapped: image.scale = image.scale > 1 ? 1 : 2.5
            }
        }
    }

    Loader {
        anchors.fill: parent
        active: page.video
        sourceComponent: Item {
            id: player
            objectName: "videoPlayer"
            function toggle() {
                if (media.playbackState === MediaPlayer.PlayingState)
                    media.pause();
                else
                    media.play();
            }
            MediaPlayer {
                id: media
                source: Teleling.fileUrl(page.source)
                videoOutput: output
                audioOutput: AudioOutput {}
                loops: page.kind === "animation" ? MediaPlayer.Infinite : 1
                Component.onCompleted: {
                    // Only one plays at a time.
                    if (Style.playingAudio && Style.playingAudio.player)
                        Style.playingAudio.player.pause();
                    play();
                }
            }
            VideoOutput {
                id: output
                anchors.fill: parent
            }
            TapHandler {
                onTapped: player.toggle()
            }
            QQC2.Label {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 2
                visible: media.error !== MediaPlayer.NoError
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: "white"
                text: i18n("This video cannot be played here.")
            }
            RowLayout {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: Kirigami.Units.largeSpacing
                visible: page.kind === "video"
                spacing: Kirigami.Units.largeSpacing
                QQC2.ToolButton {
                    implicitWidth: Style.touchTarget
                    implicitHeight: Style.touchTarget
                    icon.name: media.playbackState === MediaPlayer.PlayingState ? "media-playback-pause" : "media-playback-start"
                    icon.color: "white"
                    display: QQC2.AbstractButton.IconOnly
                    text: media.playbackState === MediaPlayer.PlayingState ? i18nc("@action:button", "Pause") : i18nc("@action:button", "Play")
                    onClicked: player.toggle()
                }
                QQC2.Slider {
                    id: slider
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(1, media.duration)
                    value: pressed ? value : media.position
                    onMoved: media.position = value
                    Accessible.name: i18nc("@label:slider", "Playback position")
                }
                QQC2.Label {
                    color: "white"
                    font.features: { "tnum": 1 }
                    text: Style.formatDuration(media.position) + " / " + Style.formatDuration(media.duration)
                }
            }
        }
    }
}
