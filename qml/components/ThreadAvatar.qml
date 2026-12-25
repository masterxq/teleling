// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.teleling.models

// Round picture of a person, group, channel, bot or of the saved messages, with initials (or a symbol) on a stable color as
// fallback. Self-made instead of Kirigami.Avatar to stay independent of its changing API.
Item {
    id: root

    // Thread, user or author id; selects the color.
    property string key
    // Local file path of the picture or an image:// URL (phone book photos), may be empty.
    property string path
    property string name
    // Kind of the thread: "contact" (people), "group", "channel", "bot" or "self".
    property string kind: "contact"
    // Topic of a forum (thread.topic): its letter in its color, not the picture of the group.
    property var topic: null
    readonly property color topicColor: topic && topic.color ? topic.color : "transparent"
    readonly property color letterColor: topic && Kirigami.ColorUtils.brightnessForColor(topicColor) === Kirigami.ColorUtils.Light ? Qt.rgba(0, 0, 0, 0.75) : "white"
    // Letters stand for people and bots, symbols for the other kinds.
    readonly property bool person: !!topic || kind === "contact" || kind === "bot" || kind === ""

    readonly property string initials: {
        // Words starting with a letter (letters have distinct upper and lower case, or are CJK etc. above U+3000).
        const isLetter = c => c.toUpperCase() !== c.toLowerCase() || c.charCodeAt(0) >= 0x3000;
        // "Group › Topic" in the hits of a search
        const words = (topic ? name.split(" › ").pop() : name).trim().split(/\s+/).filter(w => w.length > 0 && isLetter(w[0]));
        if (topic && topic.general)
            return "#";
        if (words.length === 0)
            return topic ? String.fromCodePoint(name.trim().codePointAt(0) || 35) : "";
        const first = String.fromCodePoint(words[0].codePointAt(0));
        if (words.length === 1 || !person || topic)
            return first.toUpperCase();
        return (first + String.fromCodePoint(words[words.length - 1].codePointAt(0))).toUpperCase();
    }

    // A picture the core has not loaded yet.
    readonly property string wanted: visible && path.length === 0 && !topic ? key : ""
    onWantedChanged: if (wanted.length > 0) Teleling.wantAvatar(wanted)
    Component.onCompleted: if (wanted.length > 0) Teleling.wantAvatar(wanted)

    implicitWidth: Kirigami.Units.gridUnit * 2.5
    implicitHeight: implicitWidth
    Accessible.name: name
    Accessible.role: Accessible.Graphic

    Rectangle {
        anchors.fill: parent
        radius: root.topic ? width * 0.3 : width / 2
        visible: image.status !== Image.Ready
        color: root.topicColor
        gradient: root.topic ? null : shades
        Gradient {
            id: shades
            GradientStop { position: 0; color: Qt.lighter(Teleling.avatarColor(root.key), 1.15) }
            GradientStop { position: 1; color: Teleling.avatarColor(root.key) }
        }

        QQC2.Label {
            anchors.centerIn: parent
            visible: root.person && root.initials.length > 0
            text: root.initials
            color: root.letterColor
            font.weight: Font.DemiBold
            font.pixelSize: Math.round(root.height * (root.initials.length > 1 ? 0.38 : 0.44))
        }
        Kirigami.Icon {
            anchors.centerIn: parent
            visible: !root.person || root.initials.length === 0
            width: Math.round(root.height * 0.5)
            height: width
            source: root.kind === "group" ? "group" : root.kind === "channel" ? "notifications" : root.kind === "self" ? "bookmarks" : "user"
            color: "white"
            isMask: true
        }
    }

    Image {
        id: image
        anchors.fill: parent
        visible: status === Image.Ready
        readonly property bool provided: root.path.startsWith("image:")
        // No pictures with TELELING_PERF_OFF=avatars (diagnostics).
        source: !root.path || root.topic || Teleling.perfOff("avatars") ? "" : provided ? root.path : Teleling.fileUrl(root.path)
        sourceSize.width: Math.round(root.width * 2)
        sourceSize.height: Math.round(root.height * 2)
        fillMode: Image.PreserveAspectCrop
        // Phone book photos come from the GUI thread.
        asynchronous: !provided
        cache: true
        // Round through a layer, as Kirigami.Avatar does: the layer holds the cropped picture, while a ShadowedTexture
        // fed with the Image would stretch its whole texture. The software renderer has no layers and shows it square.
        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
        layer.effect: Kirigami.ShadowedTexture {
            radius: width / 2
            color: "transparent"
        }
    }
}
