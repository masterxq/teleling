// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// One message in the chat: optional day separator, then a system line or a bubble with the message it
// replies to, attachments, text, time/status and reactions. A tap opens the message's menu, a long press starts the selection,
// swiping left replies. While selecting, a tap anywhere on the row selects or deselects it.
Item {
    id: root

    required property int index
    required property var messageId
    required property string author
    required property string authorName
    required property bool outgoing
    required property var timestamp
    required property string status
    required property string body
    required property bool edited
    required property string kind
    required property var replyTo
    required property string forwardedFrom
    required property var reactions
    required property var attachments
    required property bool firstOfGroup
    required property bool lastOfGroup
    required property bool showDay
    required property string dayText
    required property string timeText
    required property color authorColor
    required property var mentions
    required property var styles
    required property var poll
    required property var views
    required property string signature
    required property string error
    required property bool unopened
    required property var selfDestruct
    required property var linkPreview
    required property var place
    required property var sharedContact
    required property bool canSave
    required property var buttons

    property bool isGroup: false
    property real maxBubbleWidth: Kirigami.Units.gridUnit * 20
    property bool selected: false
    // The chat selects messages: taps select, swiping is off; checked marks this one.
    property bool selecting: false
    property bool checked: false
    // Buttons waiting for the bot, as "<message>:<row>:<column>".
    property var busyButtons: []
    // Bubble and reactions, as the menu shows them above the dimmed chat: focusRect() is their part of bubbleItem.
    readonly property Item bubbleItem: bubbleColumn
    function focusRect() {
        let x0 = bubbleArea.x, x1 = bubbleArea.x + bubbleArea.width;
        if (reactionRow.visible) {
            x0 = Math.min(x0, reactionRow.x);
            x1 = Math.max(x1, reactionRow.x + reactionRow.width);
        }
        return Qt.rect(x0, 0, x1 - x0, botButtons.visible ? reactionRow.visible ? reactionRow.y + reactionRow.height : bubbleArea.height : bubbleColumn.height);
    }
    // Whether a point of the row is on the bubble or its reactions (not on the empty space beside them).
    function onBubble(point) {
        const p = bubbleColumn.mapFromItem(root, point.x, point.y);
        const r = focusRect();
        return p.x >= r.x && p.x < r.x + r.width && p.y >= r.y && p.y < r.y + r.height;
    }
    // Messages that can be selected and have a menu: not system lines.
    readonly property bool actionable: !system
    // Search text to mark in the body ("" for none).
    property string highlightText: ""

    // A tap on the message (not on a link, a picture or a button in it), or a right click.
    signal tapped()
    signal held()
    signal reply()
    // The author's picture or name in a group was tapped.
    signal authorClicked()
    signal replyClicked()
    // A picture, video or file on the device was tapped / one to load / one whose loading is to stop.
    signal mediaClicked(var attachment)
    signal downloadRequested(var attachment)
    signal cancelRequested(var attachment)
    // A voice message of someone else was played for the first time.
    signal played()
    signal reactionsTapped()
    signal mentionClicked(string user)
    signal usernameClicked(string name)
    signal contactClicked(string user)
    signal pollVote(var options)
    signal resend()
    signal buttonPressed(int row, int column, var button)

    readonly property bool system: kind === "system"
    // Messages that destroy themselves cannot be shown as the sender expects it; their content stays hidden.
    readonly property var media: selfDestruct ? [] : (attachments || [])
    readonly property var stickers: media.filter(a => a.kind === "sticker")
    readonly property var visuals: media.filter(a => ["image", "video", "animation"].includes(a.kind))
    readonly property var audios: media.filter(a => a.kind === "voice" || a.kind === "audio")
    readonly property var files: media.filter(a => !["sticker", "image", "video", "animation", "voice", "audio"].includes(a.kind))
    readonly property bool failed: status === "failed"
    // Covered text (spoiler) was tapped open.
    property bool spoilersRevealed: false
    readonly property bool plain: body.length === 0 && !replyTo && forwardedFrom.length === 0 && !failed
    readonly property bool visualsOnly: plain && visuals.length > 0 && files.length === 0 && audios.length === 0
    // A sticker is shown on its own, without a bubble.
    readonly property bool stickerOnly: plain && stickers.length > 0
    // No padding, footer as overlay.
    readonly property bool bare: visualsOnly || stickerOnly
    readonly property bool showAvatar: isGroup && !outgoing && !system
    readonly property real avatarSize: Math.round(Kirigami.Units.gridUnit * 1.8)
    readonly property real sidePadding: Kirigami.Units.largeSpacing

    width: ListView.view ? ListView.view.width : implicitWidth
    implicitHeight: column.implicitHeight

    readonly property color fg: outgoing ? Style.outgoingText : Kirigami.Theme.textColor
    readonly property color fgSubtle: outgoing ? Style.outgoingSubtle : Style.subtle(Kirigami.Theme)
    readonly property color fgSymbol: outgoing ? "white" : Style.accentText

    // A symbol with a title and a detail below it
    component InfoRow: QQC2.AbstractButton {
        id: infoRow
        property string detail
        implicitHeight: Math.max(Style.touchTarget, contentItem.implicitHeight)
        onPressAndHold: root.held()
        contentItem: RowLayout {
            spacing: Kirigami.Units.largeSpacing
            Kirigami.Icon {
                implicitWidth: Kirigami.Units.iconSizes.medium
                implicitHeight: implicitWidth
                source: infoRow.icon.name
                color: root.fgSymbol
                isMask: true
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                QQC2.Label {
                    Layout.fillWidth: true
                    text: infoRow.text
                    textFormat: Text.PlainText
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    color: root.fg
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: infoRow.detail
                    textFormat: Text.PlainText
                    font.pointSize: Style.smallPt
                    elide: Text.ElideRight
                    color: root.fgSubtle
                }
            }
        }
    }

    // In the visible part of a list at rest.
    readonly property bool onScreen: {
        const view = ListView.view;
        return !!view && !view.moving && y + height > view.contentY && y < view.contentY + view.height;
    }
    readonly property bool stopsScrolling: tap.stopsScrolling

    // A part with an action of its own (picture, name) took the tap; the message itself does not react to it.
    property bool tapClaimed: false
    function claimTap() {
        tapClaimed = true;
    }

    function flash() {
        flashAnim.restart();
    }

    Rectangle {
        id: flashRect
        anchors.fill: parent
        color: Style.accent
        opacity: root.selected || root.checked ? 0.15 : 0
        SequentialAnimation {
            id: flashAnim
            NumberAnimation { target: flashRect; property: "opacity"; to: 0.25; duration: 150 }
            PauseAnimation { duration: 500 }
            NumberAnimation { target: flashRect; property: "opacity"; to: 0; duration: 600 }
        }
    }

    ColumnLayout {
        id: column
        width: parent.width
        spacing: 0

        // ---- day separator
        Loader {
            active: root.showDay
            visible: active
            Layout.fillWidth: true
            sourceComponent: Item {
                implicitHeight: dayPill.implicitHeight + Kirigami.Units.largeSpacing * 2
                Rectangle {
                    id: dayPill
                    anchors.centerIn: parent
                    implicitWidth: dayLabel.implicitWidth + Kirigami.Units.largeSpacing * 2
                    implicitHeight: dayLabel.implicitHeight + Kirigami.Units.smallSpacing * 1.5
                    radius: height / 2
                    color: Style.incomingBubble(Kirigami.Theme)
                    QQC2.Label {
                        id: dayLabel
                        anchors.centerIn: parent
                        text: root.dayText
                        font.pointSize: Style.smallPt
                        font.weight: Font.DemiBold
                        color: Style.subtle(Kirigami.Theme)
                    }
                }
            }
        }

        Item {
            implicitHeight: root.firstOfGroup ? Kirigami.Units.largeSpacing : 2
        }

        // ---- system line ("Lena created the group.")
        Loader {
            active: root.system
            visible: active
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.gridUnit * 2
            Layout.rightMargin: Kirigami.Units.gridUnit * 2
            Layout.bottomMargin: Kirigami.Units.smallSpacing
            sourceComponent: QQC2.Label {
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: root.body
                font.pointSize: Style.smallPt
                color: Style.subtle(Kirigami.Theme)
            }
        }

        // ---- normal message
        RowLayout {
            id: messageRow
            visible: !root.system
            Layout.fillWidth: true
            Layout.leftMargin: root.sidePadding + (root.selecting ? checkMark.width + Kirigami.Units.largeSpacing : 0)
            Layout.rightMargin: root.sidePadding
            spacing: Kirigami.Units.smallSpacing
            layoutDirection: root.outgoing ? Qt.RightToLeft : Qt.LeftToRight
            transform: Translate { x: swipe.offset }

            // avatar column in groups (only on the last bubble of a run)
            Item {
                visible: root.showAvatar
                Layout.alignment: Qt.AlignBottom
                Layout.bottomMargin: (reactionRow.visible ? reactionRow.height - Kirigami.Units.smallSpacing : 0)
                                     + (botButtons.visible ? botButtons.height + Kirigami.Units.smallSpacing : 0)
                implicitWidth: root.avatarSize
                implicitHeight: root.avatarSize
                Loader {
                    active: root.showAvatar && root.lastOfGroup
                    anchors.fill: parent
                    sourceComponent: ThreadAvatar {
                        objectName: "authorAvatar"
                        TapHandler {
                            margin: Math.max(0, (Style.touchTarget - root.avatarSize) / 2)
                            onTapped: root.authorClicked()
                        }
                        key: root.author
                        path: {
                            Teleling.phoneBookActive; // re-evaluate when the phone book changes
                            return Teleling.contactAvatar(root.author, "");
                        }
                        name: root.authorName
                    }
                }
            }

            ColumnLayout {
                id: bubbleColumn
                spacing: 0
                Layout.maximumWidth: root.maxBubbleWidth

                Item {
                    id: bubbleArea
                    Layout.alignment: root.outgoing ? Qt.AlignRight : Qt.AlignLeft
                    implicitWidth: bubble.implicitWidth
                    implicitHeight: bubble.implicitHeight

                    Kirigami.ShadowedRectangle {
                        id: bubble
                        readonly property real pad: root.bare ? 0 : Kirigami.Units.largeSpacing
                        readonly property real r: Style.bubbleRadius
                        readonly property real j: Style.bubbleJoinRadius
                        anchors.fill: parent
                        implicitWidth: Math.min(root.maxBubbleWidth, Math.max(content.implicitWidth + pad * 2, root.bare || !botButtons.visible ? 0 : botButtons.wanted))
                        implicitHeight: content.implicitHeight + (root.bare ? 0 : Kirigami.Units.smallSpacing * 3)
                        color: root.bare ? "transparent" : root.outgoing ? Style.outgoingBubble : Style.incomingBubble(Kirigami.Theme)
                        corners.topLeftRadius: !root.outgoing && !root.firstOfGroup ? j : r
                        corners.bottomLeftRadius: !root.outgoing && !root.lastOfGroup ? j : r
                        corners.topRightRadius: root.outgoing && !root.firstOfGroup ? j : r
                        corners.bottomRightRadius: root.outgoing && !root.lastOfGroup ? j : r

                        ColumnLayout {
                            id: content
                            x: bubble.pad
                            y: root.bare ? 0 : Kirigami.Units.smallSpacing * 1.5
                            width: bubble.width - bubble.pad * 2
                            spacing: Kirigami.Units.smallSpacing

                            // author name in groups
                            QQC2.Label {
                                visible: root.isGroup && !root.outgoing && root.firstOfGroup && !root.bare
                                text: root.authorName
                                color: Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor) === Kirigami.ColorUtils.Dark
                                       ? Qt.lighter(root.authorColor, 1.6) : root.authorColor
                                font.weight: Font.DemiBold
                                font.pointSize: Style.smallPt
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                TapHandler {
                                    margin: Kirigami.Units.smallSpacing
                                    onTapped: {
                                        root.claimTap();
                                        root.authorClicked();
                                    }
                                }
                            }

                            // forwarded
                            QQC2.Label {
                                visible: root.forwardedFrom.length > 0
                                Layout.fillWidth: true
                                text: i18nc("%1 person, group or channel", "Forwarded from %1", root.forwardedFrom)
                                font.pointSize: Style.smallPt
                                font.italic: true
                                elide: Text.ElideRight
                                color: root.fgSubtle
                            }

                            // the message this one replies to
                            Loader {
                                active: !!root.replyTo
                                visible: active
                                Layout.fillWidth: true
                                Layout.minimumWidth: Math.min(implicitWidth, root.maxBubbleWidth - bubble.pad * 2)
                                sourceComponent: QQC2.AbstractButton {
                                    id: quoteBox
                                    implicitWidth: quoteCol.implicitWidth + Kirigami.Units.largeSpacing * 2
                                    implicitHeight: quoteCol.implicitHeight + Kirigami.Units.smallSpacing * 2
                                    onClicked: root.replyClicked()
                                    background: Rectangle {
                                        radius: Kirigami.Units.smallSpacing * 2
                                        color: root.outgoing ? Qt.rgba(1, 1, 1, 0.18) : Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.04)
                                        Rectangle {
                                            width: 3
                                            radius: 1.5
                                            anchors.left: parent.left
                                            anchors.top: parent.top
                                            anchors.bottom: parent.bottom
                                            anchors.margins: 0
                                            color: root.outgoing ? "white" : Teleling.avatarColor(root.replyTo ? root.replyTo.author || "" : "")
                                        }
                                    }
                                    contentItem: ColumnLayout {
                                        id: quoteCol
                                        spacing: 0
                                        QQC2.Label {
                                            Layout.fillWidth: true
                                            Layout.leftMargin: Kirigami.Units.smallSpacing
                                            text: root.replyTo ? (root.replyTo.author && root.replyTo.author === Teleling.user ? i18nc("quote author", "You") : root.replyTo.author_name || i18n("Reply")) : ""
                                            font.weight: Font.DemiBold
                                            font.pointSize: Style.smallPt
                                            color: root.outgoing ? Style.outgoingText : Kirigami.Theme.textColor
                                            elide: Text.ElideRight
                                        }
                                        QQC2.Label {
                                            Layout.fillWidth: true
                                            Layout.leftMargin: Kirigami.Units.smallSpacing
                                            text: root.replyTo ? (Teleling.formatSnippet(root.replyTo.body || "", root.replyTo.kind || "") || i18n("Message not loaded")) : ""
                                            font.pointSize: Style.smallPt
                                            color: root.outgoing ? Style.outgoingSubtle : Style.subtle(Kirigami.Theme)
                                            elide: Text.ElideRight
                                            maximumLineCount: 2
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                }
                            }

                            // pictures and videos: one in its own proportions, several (an album) as tiles
                            GridLayout {
                                id: album
                                readonly property int n: root.visuals.length
                                readonly property real maxW: Math.min(root.maxBubbleWidth - bubble.pad * 2, Kirigami.Units.gridUnit * 15)
                                readonly property real maxH: Kirigami.Units.gridUnit * 18
                                readonly property real minSide: Kirigami.Units.gridUnit * 6
                                visible: n > 0
                                columns: n > 1 ? 2 : 1
                                columnSpacing: 2
                                rowSpacing: 2
                                Repeater {
                                    model: root.visuals
                                    delegate: MediaAttachment {
                                        id: tile
                                        required property var modelData
                                        required property int index
                                        // An odd one out fills a row of its own.
                                        readonly property bool wideTile: album.n > 1 && album.n % 2 === 1 && index === 0
                                        readonly property bool single: album.n === 1
                                        // Fits into maxW x maxH with the picture's proportions; only very long strips are
                                        // cropped (to minSide across).
                                        readonly property real w: single ? Math.max(Math.min(album.maxW, album.maxH / aspect), Math.min(album.maxW, album.minSide))
                                                                : wideTile ? album.maxW : (album.maxW - album.columnSpacing) / 2
                                        readonly property real h: !single ? (wideTile ? album.maxW * 0.6 : w)
                                                                : attachment.round ? w : Math.max(album.minSide, Math.min(album.maxH, w * aspect))
                                        objectName: "mediaTile"
                                        attachment: modelData
                                        interactive: !root.selecting
                                        Layout.columnSpan: wideTile ? 2 : 1
                                        Layout.preferredWidth: w
                                        Layout.preferredHeight: h
                                        readonly property real r: single && attachment.round ? w / 2
                                                                : root.visualsOnly && single ? Style.bubbleRadius : Kirigami.Units.smallSpacing * 2
                                        readonly property bool follow: root.visualsOnly && single && !attachment.round
                                        topLeftRadius: follow ? bubble.corners.topLeftRadius : r
                                        topRightRadius: follow ? bubble.corners.topRightRadius : r
                                        bottomLeftRadius: follow ? bubble.corners.bottomLeftRadius : r
                                        bottomRightRadius: follow ? bubble.corners.bottomRightRadius : r
                                        onClaimed: root.claimTap()
                                        onOpened: root.mediaClicked(modelData)
                                        onDownloadRequested: root.downloadRequested(modelData)
                                        onCancelRequested: root.cancelRequested(modelData)
                                    }
                                }
                            }

                            // sticker (webp, transparent background)
                            Repeater {
                                model: root.stickers
                                delegate: Item {
                                    id: stickerItem
                                    required property var modelData
                                    readonly property real size: Math.round(Kirigami.Units.gridUnit * 8.5)
                                    implicitWidth: size
                                    implicitHeight: size
                                    Layout.preferredWidth: size
                                    Layout.preferredHeight: size
                                    Image {
                                        id: stickerImage
                                        anchors.fill: parent
                                        // Animated stickers: their still picture until (and unless) they move.
                                        visible: !animation.item || !animation.item.drawn
                                        source: Teleling.fileUrl((stickerItem.modelData.mime || "").startsWith("image/") && stickerItem.modelData.state === "ready"
                                                                 ? stickerItem.modelData.file : stickerItem.modelData.thumb)
                                        fillMode: Image.PreserveAspectFit
                                        asynchronous: true
                                        sourceSize.width: Math.round(stickerItem.size * 2)
                                        sourceSize.height: Math.round(stickerItem.size * 2)
                                    }
                                    Loader {
                                        id: animation
                                        anchors.fill: parent
                                        active: ["tgs", "webm"].includes(stickerItem.modelData.format) && stickerItem.modelData.state === "ready"
                                        sourceComponent: StickerAnimation {
                                            objectName: "stickerAnimation"
                                            format: stickerItem.modelData.format
                                            file: stickerItem.modelData.file
                                            running: root.onScreen && root.visible && Teleling.windowActive
                                        }
                                    }
                                    // Moved often enough: a tap starts it again instead of opening the menu.
                                    TapHandler {
                                        enabled: !root.selecting && !!animation.item && animation.item.finished
                                        onTapped: {
                                            if (root.stopsScrolling)
                                                return;
                                            root.claimTap();
                                            animation.item.play();
                                        }
                                    }
                                    // Not downloaded (or not decodable): a placeholder that loads it on tap.
                                    Rectangle {
                                        anchors.fill: parent
                                        visible: stickerImage.status !== Image.Ready && stickerImage.visible
                                        radius: Style.bubbleRadius
                                        color: Style.incomingBubble(Kirigami.Theme)
                                        // Without a picture its emoji stands for it.
                                        QQC2.Label {
                                            anchors.centerIn: parent
                                            visible: stickerItem.modelData.state !== "loading"
                                            text: stickerItem.modelData.emoji || i18n("Sticker")
                                            font.pointSize: Kirigami.Theme.defaultFont.pointSize * (stickerItem.modelData.emoji ? 4 : 1)
                                        }
                                        QQC2.BusyIndicator {
                                            anchors.centerIn: parent
                                            running: stickerItem.modelData.state === "loading"
                                            visible: running
                                        }
                                    }
                                    TapHandler {
                                        enabled: !root.selecting && (stickerItem.modelData.state === "remote" || stickerItem.modelData.state === "failed")
                                        onTapped: {
                                            root.claimTap();
                                            root.downloadRequested(stickerItem.modelData);
                                        }
                                    }
                                }
                            }

                            // voice messages and audio files
                            Repeater {
                                model: root.audios
                                delegate: AudioAttachment {
                                    required property var modelData
                                    attachment: modelData
                                    outgoing: root.outgoing
                                    Layout.preferredWidth: Math.min(root.maxBubbleWidth - bubble.pad * 2, Kirigami.Units.gridUnit * 14)
                                    onDownloadRequested: root.downloadRequested(modelData)
                                    onPlayingChanged: if (playing && root.unopened) root.played()
                                }
                            }

                            // other files
                            Repeater {
                                model: root.files
                                delegate: QQC2.AbstractButton {
                                    id: fileItem
                                    objectName: "fileItem"
                                    required property var modelData
                                    readonly property bool busy: modelData.state === "loading" || modelData.state === "uploading"
                                    Layout.fillWidth: true
                                    implicitWidth: fileRow.implicitWidth
                                    implicitHeight: fileRow.implicitHeight + Kirigami.Units.smallSpacing
                                    onClicked: {
                                        if (modelData.state === "ready")
                                            root.mediaClicked(modelData);
                                        else if (modelData.state === "loading")
                                            root.cancelRequested(modelData);
                                        else if (modelData.state !== "uploading")
                                            root.downloadRequested(modelData);
                                    }
                                    onPressAndHold: root.held()
                                    contentItem: RowLayout {
                                        id: fileRow
                                        spacing: Kirigami.Units.largeSpacing
                                        Rectangle {
                                            implicitWidth: Math.round(Kirigami.Units.gridUnit * 2.2)
                                            implicitHeight: implicitWidth
                                            radius: width / 2
                                            color: root.outgoing ? Qt.rgba(1, 1, 1, 0.2) : Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Style.accent, 0.2)
                                            Kirigami.Icon {
                                                anchors.centerIn: parent
                                                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                                                implicitHeight: implicitWidth
                                                source: fileItem.modelData.state === "ready" ? "document-open" : fileItem.modelData.state === "failed" ? "view-refresh" : "download"
                                                color: root.outgoing ? "white" : Style.accentText
                                                isMask: true
                                                visible: !fileItem.busy
                                            }
                                            QQC2.BusyIndicator {
                                                anchors.fill: parent
                                                running: fileItem.busy
                                                visible: running
                                            }
                                        }
                                        ColumnLayout {
                                            spacing: 0
                                            Layout.fillWidth: true
                                            QQC2.Label {
                                                Layout.fillWidth: true
                                                Layout.maximumWidth: root.maxBubbleWidth - Kirigami.Units.gridUnit * 4
                                                text: fileItem.modelData.name || i18n("File")
                                                elide: Text.ElideMiddle
                                                color: root.outgoing ? Style.outgoingText : Kirigami.Theme.textColor
                                            }
                                            QQC2.Label {
                                                text: (fileItem.busy && fileItem.modelData.progress > 0 ? i18nc("progress in percent", "%1%", Math.round(fileItem.modelData.progress * 100)) + " · " : "")
                                                      + Teleling.formatSize(fileItem.modelData.size || 0)
                                                font.pointSize: Style.smallPt
                                                color: root.outgoing ? Style.outgoingSubtle : Style.subtle(Kirigami.Theme)
                                            }
                                        }
                                    }
                                }
                            }

                            // content that destroys itself
                            Loader {
                                active: !!root.selfDestruct
                                visible: active
                                Layout.fillWidth: true
                                sourceComponent: RowLayout {
                                    spacing: Kirigami.Units.largeSpacing
                                    Kirigami.Icon {
                                        implicitWidth: Kirigami.Units.iconSizes.smallMedium
                                        implicitHeight: implicitWidth
                                        source: "view-hidden"
                                        color: root.fgSymbol
                                        isMask: true
                                    }
                                    QQC2.Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        color: root.fg
                                        text: root.outgoing ? i18n("This message destroys itself after it was viewed.")
                                                            : i18n("This message destroys itself after it was viewed. Teleling cannot show it, please open it on another device.")
                                    }
                                }
                            }

                            // poll
                            Loader {
                                active: !!root.poll
                                visible: active
                                Layout.fillWidth: true
                                sourceComponent: PollView {
                                    poll: root.poll
                                    outgoing: root.outgoing
                                    onVote: options => root.pollVote(options)
                                }
                            }

                            // a place
                            Loader {
                                active: !!root.place
                                visible: active
                                Layout.fillWidth: true
                                sourceComponent: InfoRow {
                                    icon.name: "mark-location"
                                    text: root.place.title || (root.place.live ? i18n("Live location") : i18n("Location"))
                                    detail: root.place.address || Number(root.place.lat).toFixed(5) + ", " + Number(root.place.lon).toFixed(5)
                                    onClicked: Teleling.openExternally("geo:" + root.place.lat + "," + root.place.lon)
                                }
                            }

                            // a contact
                            Loader {
                                active: !!root.sharedContact
                                visible: active
                                Layout.fillWidth: true
                                sourceComponent: InfoRow {
                                    icon.name: "user-identity"
                                    text: root.sharedContact.name || i18nc("shared contact without name", "Contact")
                                    detail: root.sharedContact.number ? Teleling.formatPhone(root.sharedContact.number) : ""
                                    onClicked: {
                                        if (root.sharedContact.user) {
                                            root.contactClicked(root.sharedContact.user);
                                        } else if (root.sharedContact.number) {
                                            Teleling.copyToClipboard(root.sharedContact.number);
                                            applicationWindow().showConfirmation(i18n("Copied"));
                                        }
                                    }
                                }
                            }

                            // text
                            QQC2.Label {
                                id: bodyLabel
                                visible: root.body.length > 0 && !root.poll
                                Layout.fillWidth: true
                                Layout.maximumWidth: root.maxBubbleWidth - bubble.pad * 2
                                text: root.highlightText.length > 0 && root.body.toLowerCase().includes(root.highlightText.toLowerCase())
                                      ? Style.highlight(root.body, root.highlightText, root.outgoing ? "#ffe680" : Style.accentText)
                                      : Style.richText(root.body, root.mentions, root.styles, root.spoilersRevealed)
                                textFormat: Text.StyledText
                                wrapMode: Text.Wrap
                                font.italic: root.kind === "unsupported"
                                // Emoji-only messages read better a bit larger.
                                font.pointSize: /^(\p{Extended_Pictographic}|‍|️|\s){1,8}$/u.test(root.body)
                                                ? Kirigami.Theme.defaultFont.pointSize * 2 : Kirigami.Theme.defaultFont.pointSize
                                color: root.fg
                                linkColor: root.outgoing ? color : Kirigami.Theme.linkColor
                                // Links to people and chats open in Teleling.
                                onLinkActivated: link => {
                                    if (link.startsWith("mention:"))
                                        root.mentionClicked(link.substring(8));
                                    else if (link.startsWith("username:"))
                                        root.usernameClicked(link.substring(9));
                                    else if (link === "spoiler:")
                                        root.spoilersRevealed = true;
                                    else
                                        Teleling.openLink(link);
                                }
                            }

                            // what a link leads to
                            Loader {
                                active: !!root.linkPreview && !!(root.linkPreview.title || root.linkPreview.description)
                                visible: active
                                Layout.fillWidth: true
                                sourceComponent: QQC2.AbstractButton {
                                    id: linkBox
                                    objectName: "linkPreview"
                                    readonly property var p: root.linkPreview || ({})
                                    padding: Kirigami.Units.smallSpacing
                                    leftPadding: Kirigami.Units.largeSpacing
                                    onClicked: Teleling.openLink(p.url)
                                    onPressAndHold: root.held()
                                    background: Rectangle {
                                        radius: Kirigami.Units.smallSpacing * 2
                                        color: root.outgoing ? Qt.rgba(1, 1, 1, 0.18) : Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.04)
                                    }
                                    contentItem: RowLayout {
                                        spacing: Kirigami.Units.largeSpacing
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            QQC2.Label {
                                                Layout.fillWidth: true
                                                visible: text.length > 0
                                                text: linkBox.p.site || ""
                                                textFormat: Text.PlainText
                                                font.pointSize: Style.smallPt
                                                elide: Text.ElideRight
                                                color: root.fgSubtle
                                            }
                                            QQC2.Label {
                                                Layout.fillWidth: true
                                                visible: text.length > 0
                                                text: linkBox.p.title || ""
                                                textFormat: Text.PlainText
                                                font.weight: Font.DemiBold
                                                wrapMode: Text.Wrap
                                                maximumLineCount: 2
                                                elide: Text.ElideRight
                                                color: root.fg
                                            }
                                            QQC2.Label {
                                                Layout.fillWidth: true
                                                visible: text.length > 0
                                                text: linkBox.p.description || ""
                                                textFormat: Text.PlainText
                                                font.pointSize: Style.smallPt
                                                wrapMode: Text.Wrap
                                                maximumLineCount: 3
                                                elide: Text.ElideRight
                                                color: root.fgSubtle
                                            }
                                        }
                                        Image {
                                            visible: !!linkBox.p.thumb
                                            source: Teleling.fileUrl(linkBox.p.thumb || "")
                                            Layout.preferredWidth: Kirigami.Units.gridUnit * 3
                                            Layout.preferredHeight: Kirigami.Units.gridUnit * 3
                                            sourceSize.width: Kirigami.Units.gridUnit * 6
                                            fillMode: Image.PreserveAspectCrop
                                            asynchronous: true
                                        }
                                    }
                                }
                            }

                            // not sent
                            Loader {
                                active: root.failed
                                visible: active
                                Layout.fillWidth: true
                                sourceComponent: QQC2.AbstractButton {
                                    objectName: "resendButton"
                                    implicitHeight: Math.max(Style.touchTarget, contentItem.implicitHeight)
                                    onClicked: root.resend()
                                    onPressAndHold: root.held()
                                    contentItem: QQC2.Label {
                                        verticalAlignment: Text.AlignVCenter
                                        wrapMode: Text.Wrap
                                        font.pointSize: Style.smallPt
                                        font.weight: Font.DemiBold
                                        color: root.fg
                                        text: root.error.length > 0 ? i18nc("%1 the reason", "Not sent: %1. Tap to try again.", Teleling.errorText("", root.error))
                                                                    : i18n("Not sent. Tap to try again.")
                                    }
                                }
                            }

                            // footer: edited, time, status
                            RowLayout {
                                id: footer
                                visible: !root.bare
                                Layout.alignment: Qt.AlignRight
                                spacing: Kirigami.Units.smallSpacing
                                Loader {
                                    active: (root.views || 0) > 0
                                    visible: active
                                    sourceComponent: RowLayout {
                                        spacing: 2
                                        Kirigami.Icon {
                                            source: "view-visible"
                                            implicitWidth: Math.round(Kirigami.Units.iconSizes.small * 0.8)
                                            implicitHeight: implicitWidth
                                            color: root.fgSubtle
                                            isMask: true
                                        }
                                        QQC2.Label {
                                            text: Teleling.formatCount(root.views || 0)
                                            font.pointSize: Style.smallPt * 0.92
                                            color: root.fgSubtle
                                            Accessible.name: i18np("%1 view", "%1 views", root.views || 0)
                                        }
                                    }
                                }
                                Loader {
                                    active: root.signature.length > 0
                                    visible: active
                                    Layout.maximumWidth: Kirigami.Units.gridUnit * 8
                                    sourceComponent: QQC2.Label {
                                        text: root.signature
                                        elide: Text.ElideRight
                                        font.pointSize: Style.smallPt * 0.92
                                        color: root.fgSubtle
                                    }
                                }
                                Loader {
                                    active: root.edited
                                    visible: active
                                    sourceComponent: QQC2.Label {
                                        text: i18nc("message was edited", "edited")
                                        font.pointSize: Style.smallPt * 0.92
                                        color: root.fgSubtle
                                    }
                                }
                                QQC2.Label {
                                    text: root.timeText
                                    font.pointSize: Style.smallPt * 0.92
                                    color: root.fgSubtle
                                }
                                Loader {
                                    active: root.outgoing
                                    visible: active
                                    sourceComponent: StatusTicks {
                                        status: root.status
                                        color: Style.outgoingSubtle
                                    }
                                }
                            }
                        }

                        // time over images and stickers without text
                        Loader {
                            active: root.bare
                            visible: active
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.margins: Kirigami.Units.smallSpacing * 1.5
                            sourceComponent: Rectangle {
                                implicitWidth: overlayRow.implicitWidth + Kirigami.Units.largeSpacing
                                implicitHeight: overlayRow.implicitHeight + Kirigami.Units.smallSpacing
                                radius: height / 2
                                color: Qt.rgba(0, 0, 0, 0.45)
                                RowLayout {
                                    id: overlayRow
                                    anchors.centerIn: parent
                                    spacing: Kirigami.Units.smallSpacing
                                    QQC2.Label {
                                        text: root.timeText
                                        font.pointSize: Style.smallPt * 0.92
                                        color: "white"
                                    }
                                    Loader {
                                        active: root.outgoing
                                        visible: active
                                        sourceComponent: StatusTicks {
                                            status: root.status
                                            color: "white"
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // reactions, overlapping the bubble edge
                Row {
                    id: reactionRow
                    visible: (root.reactions || []).length > 0
                    Layout.alignment: root.outgoing ? Qt.AlignRight : Qt.AlignLeft
                    // The pills are small; their touch area is finger-sized and overlaps the bubble edge.
                    readonly property real pillHeight: Math.round(Kirigami.Units.gridUnit * 1.4)
                    readonly property real slack: Math.max(0, (Style.touchTarget - pillHeight) / 2)
                    Layout.topMargin: -Kirigami.Units.smallSpacing - slack
                    Layout.bottomMargin: -slack
                    Layout.leftMargin: root.outgoing ? 0 : Kirigami.Units.largeSpacing
                    Layout.rightMargin: root.outgoing ? Kirigami.Units.largeSpacing : 0
                    // touch areas are wider than the pills; pull them together
                    spacing: -Kirigami.Units.smallSpacing
                    Repeater {
                        model: root.reactions || []
                        delegate: QQC2.AbstractButton {
                            id: pill
                            objectName: "reactionPill"
                            required property var modelData
                            implicitHeight: Style.touchTarget
                            implicitWidth: Math.max(Style.touchTarget, pillRow.implicitWidth + Kirigami.Units.largeSpacing)
                            enabled: !root.selecting
                            // Who reacted is shown by the menu; a tap here never changes a reaction.
                            onClicked: root.reactionsTapped()
                            onPressAndHold: root.held()
                            QQC2.ToolTip.text: (modelData.authors || []).map(a => Teleling.displayName(a)).join(", ")
                            QQC2.ToolTip.visible: hovered && QQC2.ToolTip.text.length > 0
                            // The touch area is wider than the pill: both the pill and its content are centred
                            // in it, so they stay on top of each other.
                            padding: 0
                            background: Item {
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: pillRow.implicitWidth + Kirigami.Units.largeSpacing
                                    height: reactionRow.pillHeight
                                    radius: height / 2
                                    color: pill.modelData.mine ? Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Style.accent, 0.25)
                                                               : Style.incomingBubble(Kirigami.Theme)
                                    border.width: 2
                                    border.color: Kirigami.Theme.backgroundColor
                                }
                            }
                            contentItem: Item {
                                Row {
                                    id: pillRow
                                    anchors.centerIn: parent
                                    spacing: 2
                                    leftPadding: Kirigami.Units.smallSpacing
                                    rightPadding: Kirigami.Units.smallSpacing
                                    QQC2.Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        // Reactions with an emoji of its own cannot be drawn: a star stands for them.
                                        text: pill.modelData.emoji || "⭐"
                                    }
                                    QQC2.Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: pill.modelData.count > 1
                                        text: Teleling.formatCount(pill.modelData.count)
                                        font.pointSize: Style.smallPt
                                        color: Style.subtle(Kirigami.Theme)
                                    }
                                }
                            }
                        }
                    }
                }

                // buttons of a bot, as wide as the bubble, which grows for them; not part of the message for taps and its menu
                Loader {
                    id: botButtons
                    readonly property real wanted: item ? item.wantedWidth : 0
                    active: (root.buttons || []).length > 0 && !root.system
                    visible: active
                    Layout.alignment: root.outgoing ? Qt.AlignRight : Qt.AlignLeft
                    Layout.topMargin: Kirigami.Units.smallSpacing
                    Layout.preferredWidth: root.bare ? Math.min(root.maxBubbleWidth, Math.max(bubbleArea.width, wanted)) : bubbleArea.width
                    sourceComponent: BotButtons {
                        rows: root.buttons
                        isBusy: (row, column) => root.busyButtons.includes(root.messageId + ":" + row + ":" + column)
                        onPressed: (row, column, button) => {
                            if (!root.stopsScrolling)
                                root.buttonPressed(row, column, button);
                        }
                        onHeld: root.held()
                    }
                }
            }

            Item {
                Layout.fillWidth: true
            }
        }
    }

    // reply arrow revealed by the swipe
    Loader {
        active: swipe.offset < -Kirigami.Units.gridUnit * 0.5
        visible: active
        anchors.verticalCenter: parent.verticalCenter
        anchors.right: parent.right
        anchors.rightMargin: Kirigami.Units.largeSpacing
        sourceComponent: Kirigami.Icon {
            implicitWidth: Kirigami.Units.iconSizes.smallMedium
            implicitHeight: implicitWidth
            source: "mail-reply-sender"
            opacity: Math.min(1, -swipe.offset / swipe.threshold)
            color: swipe.offset <= -swipe.threshold ? Style.accentText : Kirigami.Theme.disabledTextColor
        }
    }

    // ---- selection: a check mark in front, and taps anywhere on the row select (links and pictures do nothing)
    Rectangle {
        id: checkMark
        visible: root.selecting && root.actionable
        x: root.sidePadding
        y: messageRow.y + (messageRow.height - height) / 2
        width: Math.round(Kirigami.Units.gridUnit * 1.3)
        height: width
        radius: width / 2
        color: root.checked ? Style.accent : "transparent"
        border.width: root.checked ? 0 : 2
        border.color: Style.subtle(Kirigami.Theme)
        Kirigami.Icon {
            anchors.centerIn: parent
            visible: root.checked
            implicitWidth: Math.round(parent.width * 0.75)
            implicitHeight: implicitWidth
            source: "checkmark"
            color: "white"
            isMask: true
        }
    }
    MouseArea {
        anchors.fill: parent
        enabled: root.selecting && root.actionable
        visible: enabled
        z: 10
        onClicked: root.tapped()
    }

    // ---- input
    TapHandler {
        id: tap
        enabled: root.actionable && !root.selecting
        acceptedButtons: Qt.LeftButton
        // A tap that stops a scrolling list only stops it.
        property bool stopsScrolling: false
        onPressedChanged: {
            if (pressed) {
                root.tapClaimed = false;
                stopsScrolling = !!root.ListView.view && root.ListView.view.moving;
            }
        }
        // A picture or name in the bubble reacts to the same tap first; their handlers run before the end of this event.
        onTapped: eventPoint => {
            if (stopsScrolling || !root.onBubble(eventPoint.position))
                return;
            Qt.callLater(() => {
                if (!root.tapClaimed)
                    root.tapped();
            });
        }
        onLongPressed: root.held()
    }
    // Right click; touch points ignore acceptedButtons, so fingers are excluded (they use the tap above).
    TapHandler {
        enabled: root.actionable
        acceptedButtons: Qt.RightButton
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onTapped: eventPoint => {
            if (root.onBubble(eventPoint.position))
                root.tapped();
        }
    }
    DragHandler {
        id: swipe
        property real offset: 0
        readonly property real threshold: Kirigami.Units.gridUnit * 3
        enabled: root.actionable && !root.selecting
        target: null
        xAxis.enabled: true
        yAxis.enabled: false
        // Only leftwards: rightwards swipes belong to the page navigation.
        onActiveTranslationChanged: offset = Math.max(-threshold * 1.3, Math.min(0, activeTranslation.x))
        onActiveChanged: {
            if (!active) {
                if (offset <= -threshold)
                    root.reply();
                backAnim.restart();
            }
        }
    }
    NumberAnimation {
        id: backAnim
        target: swipe
        property: "offset"
        to: 0
        duration: Kirigami.Units.shortDuration
        easing.type: Easing.OutCubic
    }
}
