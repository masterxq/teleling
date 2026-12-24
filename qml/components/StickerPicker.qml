// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Stickers and GIFs of the account: one set at a time in the grid, the sets in a strip at the bottom, within reach of the
// thumb. Lists are read in pages, and only cells on screen ask for their picture (StickerCell).
QQC2.Popup {
    id: root

    property string threadId
    property bool canSticker: true
    property bool canGif: true
    // Chat for the menu of a sticker: SendMenu.
    property bool canWhenOnline: false
    property bool ownChat: false

    // "recent", "favorite", "gifs", "search" or "set:<id>"
    property string source
    readonly property bool gifs: source === "gifs"
    readonly property bool sheet: (parent ? parent.width : 0) < Kirigami.Units.gridUnit * 30
    property string problem

    // what: "sticker" or "gif"; item: as the command "send" takes it; options: {silent}, {send_at}, {when_online}
    signal picked(string what, var item, var options)

    // ---- the cells of the grid
    property bool atEnd: false
    // Search: the own sets first, then the public ones.
    property bool online: false
    property int offset: 0
    property var seen: ({})

    function show(next) {
        source = next;
        problem = "";
        atEnd = false;
        online = false;
        offset = 0;
        seen = {};
        cells.clear();
        loadCommand.commandId = -1;
        load();
        grid.positionViewAtBeginning();
    }
    function load() {
        if (atEnd || loadCommand.busy)
            return;
        const page = { offset: offset, limit: 100 };
        if (source === "gifs")
            loadCommand.run(Teleling.request("gifs_load", page));
        else if (source === "search")
            loadCommand.run(Teleling.request("stickers_search", Object.assign(page, { text: searchField.text.trim(), thread: threadId, online: online })));
        else if (source.startsWith("set:"))
            loadCommand.run(Teleling.request("sticker_set_load", Object.assign(page, { set: source.substring(4) })));
        else
            loadCommand.run(Teleling.request("stickers_load", Object.assign(page, { list: source })));
    }
    PendingCommand {
        id: loadCommand
        handlesErrors: true
        onSucceeded: data => {
            const found = (root.gifs ? data.gifs : data.stickers) || [];
            root.offset += found.length;
            for (const s of found) {
                if (root.seen[s.file_id])
                    continue;
                root.seen[s.file_id] = true;
                cells.append({ file_id: s.file_id, thumb_id: s.thumb_id || 0, setId: s.set || "", emoji: s.emoji || "", w: s.width || 0, h: s.height || 0,
                               duration_ms: s.duration_ms || 0, format: s.format || "", thumb_format: s.thumb_format || "", file: s.file || "",
                               thumb: s.thumb || "", preview: s.preview || "" });
            }
            if (root.source === "search") {
                if (found.length === 0 && root.online)
                    root.atEnd = true;
                else if (found.length === 0) {
                    root.online = true;
                    root.offset = 0;
                }
            } else {
                root.atEnd = found.length === 0 || root.offset >= (data.total || 0);
            }
            // Nothing recent yet: the first set instead.
            if (root.source === "recent" && cells.count === 0 && sets.count > 0)
                root.show("set:" + sets.get(0).setId);
            else if (cells.count < 30)
                root.load();
        }
        onFailed: (error, text) => {
            root.atEnd = true;
            root.problem = text.charAt(0).toUpperCase() + text.slice(1) + ".";
        }
    }
    ListModel {
        id: cells
    }

    // ---- the strip of sets
    property int setsTotal: -1
    function loadSets() {
        if (!setsCommand.busy && (setsTotal < 0 || sets.count < setsTotal))
            setsCommand.run(Teleling.request("sticker_sets_load", { offset: sets.count, limit: 100 }));
    }
    PendingCommand {
        id: setsCommand
        handlesErrors: true
        onSucceeded: data => {
            const first = sets.count === 0;
            for (const s of data.sets || [])
                sets.append({ setId: s.id, title: s.title || "", thumb_id: s.thumb_id || 0, thumb: s.thumb || "", thumb_format: s.thumb_format || "",
                              cover: JSON.stringify((s.covers || [])[0] || {}) });
            root.setsTotal = (data.sets || []).length > 0 ? data.total || 0 : sets.count;
            if (first && root.source === "recent" && cells.count === 0 && !loadCommand.busy && sets.count > 0)
                root.show("set:" + sets.get(0).setId);
        }
    }
    ListModel {
        id: sets
    }

    function refresh() {
        if (sets.count === 0 && canSticker) {
            setsTotal = -1;
            loadSets();
        }
        const allowed = source === "gifs" ? canGif : canSticker;
        if (!source || !allowed)
            show(canSticker ? "recent" : "gifs");
        else if (problem || source === "recent")
            show(source);
    }
    onAboutToShow: refresh()
    Connections {
        target: Teleling
        function onCoreEvent(type, payload) {
            if (type !== "stickers_changed")
                return;
            if (payload.list === "installed") {
                sets.clear();
                root.setsTotal = -1;
                if (root.opened)
                    root.loadSets();
            } else if (payload.list === root.source && !root.opened) {
                // Read again when it opens; a grid in use does not move under the finger.
                root.source = "";
            }
        }
    }

    function pick(index, options) {
        const c = cells.get(index);
        if (!c)
            return;
        if (gifs)
            picked("gif", { file_id: c.file_id, width: c.w, height: c.h, duration_ms: c.duration_ms }, options || {});
        else
            picked("sticker", { file_id: c.file_id, emoji: c.emoji, width: c.w, height: c.h }, options || {});
        close();
    }

    parent: QQC2.Overlay.overlay
    modal: true
    focus: true
    padding: 0
    width: sheet ? parent.width : Math.min(parent.width - Kirigami.Units.gridUnit * 2, Kirigami.Units.gridUnit * 26)
    height: Math.min(parent.height * (sheet ? 0.65 : 0.8), Kirigami.Units.gridUnit * 28)
    x: sheet ? 0 : Math.round((parent.width - width) / 2)
    y: sheet ? parent.height - height : Math.round((parent.height - height) / 2)

    QQC2.Overlay.modal: Rectangle {
        color: Qt.rgba(0, 0, 0, 0.4)
    }
    background: Kirigami.ShadowedRectangle {
        Kirigami.Theme.colorSet: Kirigami.Theme.View
        Kirigami.Theme.inherit: false
        color: Kirigami.Theme.backgroundColor
        corners.topLeftRadius: Kirigami.Units.gridUnit
        corners.topRightRadius: Kirigami.Units.gridUnit
        corners.bottomLeftRadius: root.sheet ? 0 : Kirigami.Units.gridUnit
        corners.bottomRightRadius: root.sheet ? 0 : Kirigami.Units.gridUnit
        shadow.size: Kirigami.Units.gridUnit
        shadow.color: Qt.rgba(0, 0, 0, 0.25)
    }

    contentItem: ColumnLayout {
        spacing: 0

        Kirigami.SearchField {
            id: searchField
            objectName: "stickerSearch"
            visible: root.canSticker && !root.gifs
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.largeSpacing
            Layout.bottomMargin: 0
            implicitHeight: Style.touchTarget
            placeholderText: i18nc("@info:placeholder", "Word or emoji")
            onTextChanged: searchPause.restart()
            Timer {
                id: searchPause
                interval: 400
                onTriggered: {
                    if (searchField.text.trim().length > 0)
                        root.show("search");
                    else if (root.source === "search")
                        root.show("recent");
                }
            }
        }

        GridView {
            id: grid
            objectName: "stickerGrid"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Kirigami.Units.smallSpacing
            clip: true
            readonly property int columns: Math.max(2, Math.floor(width / (Kirigami.Units.gridUnit * (root.gifs ? 8 : 4.4))))
            cellWidth: Math.floor(width / columns)
            cellHeight: root.gifs ? Math.round(cellWidth * 0.75) : cellWidth
            cacheBuffer: cellHeight
            boundsBehavior: Flickable.StopAtBounds
            model: cells
            onContentYChanged: if (contentY + height * 2 > contentHeight) root.load()
            QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
            delegate: QQC2.AbstractButton {
                id: cell
                objectName: "stickerTile"
                required property int index
                required property var model
                width: grid.cellWidth
                height: grid.cellHeight
                padding: Kirigami.Units.smallSpacing
                Accessible.name: model.emoji || (root.gifs ? i18n("Animation") : i18n("Sticker"))
                onClicked: root.pick(index)
                onPressAndHold: {
                    cellMenu.load().index = index;
                    cellMenu.open();
                }
                background: Rectangle {
                    radius: Kirigami.Units.smallSpacing * 2
                    color: cell.pressed ? Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Style.accent, 0.2) : "transparent"
                }
                contentItem: StickerCell {
                    clip: root.gifs
                    fileId: cell.model.file_id
                    thumbId: cell.model.thumb_id
                    format: cell.model.format
                    thumbFormat: cell.model.thumb_format
                    file: cell.model.file
                    thumb: cell.model.thumb
                    emoji: cell.model.emoji
                    preview: cell.model.preview
                }
            }
            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 2
                visible: cells.count === 0 && !loadCommand.busy
                text: root.problem ? i18n("The list could not be loaded") : root.gifs ? i18n("No saved GIFs")
                    : root.source === "search" ? i18nc("search in chat", "No results") : root.source === "favorite" ? i18n("No favorites yet") : i18n("No stickers yet")
                explanation: root.problem ? root.problem : root.gifs ? i18n("Save a GIF from a chat in its menu.")
                    : root.source === "search" ? "" : i18n("Search for a word or an emoji, or add the set of a sticker from a chat.")
            }
            QQC2.BusyIndicator {
                anchors.centerIn: parent
                running: loadCommand.busy && cells.count === 0
                visible: running
            }
        }

        Kirigami.Separator {
            Layout.fillWidth: true
        }
        ListView {
            id: strip
            objectName: "stickerStrip"
            Layout.fillWidth: true
            implicitHeight: Math.round(Style.touchTarget * 1.15)
            orientation: ListView.Horizontal
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            onContentXChanged: if (contentX + width * 2 > contentWidth) root.loadSets()

            component Tab: QQC2.AbstractButton {
                id: tab
                property string target
                property string symbol
                width: strip.height
                height: strip.height
                padding: Kirigami.Units.smallSpacing
                checked: root.source === target
                Accessible.name: text
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered && text.length > 0
                onClicked: {
                    searchField.clear();
                    root.show(target);
                }
                background: Rectangle {
                    color: tab.checked ? Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Style.accent, 0.25) : "transparent"
                }
                contentItem: Item {
                    Kirigami.Icon {
                        anchors.centerIn: parent
                        visible: tab.symbol.length > 0
                        implicitWidth: Kirigami.Units.iconSizes.smallMedium
                        implicitHeight: implicitWidth
                        source: tab.symbol
                    }
                }
            }
            header: Row {
                Tab {
                    objectName: "gifTab"
                    visible: root.canGif
                    target: "gifs"
                    text: i18nc("@action:button moving pictures", "GIFs")
                    contentItem: QQC2.Label {
                        text: "GIF"
                        font.weight: Font.Bold
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
                Tab {
                    objectName: "recentTab"
                    visible: root.canSticker
                    target: "recent"
                    symbol: "clock"
                    text: i18nc("@action:button stickers", "Recently used")
                }
                Tab {
                    objectName: "favoriteTab"
                    visible: root.canSticker
                    target: "favorite"
                    symbol: "favorite"
                    text: i18nc("@action:button stickers", "Favorites")
                }
            }
            model: root.canSticker ? sets : null
            delegate: Tab {
                id: setTab
                objectName: "setTab"
                required property var model
                readonly property var cover: JSON.parse(model.cover)
                readonly property bool ownPicture: ["webp", "png", "jpeg"].includes(model.thumb_format)
                target: "set:" + model.setId
                text: model.title
                contentItem: StickerCell {
                    fileId: setTab.ownPicture ? 0 : setTab.cover.file_id || 0
                    thumbId: setTab.ownPicture ? setTab.model.thumb_id : setTab.cover.thumb_id || 0
                    format: setTab.ownPicture ? "webp" : setTab.cover.format || "webp"
                    thumbFormat: setTab.ownPicture ? setTab.model.thumb_format : setTab.cover.thumb_format || ""
                    file: setTab.ownPicture ? "" : setTab.cover.file || ""
                    thumb: setTab.ownPicture ? setTab.model.thumb : setTab.cover.thumb || ""
                    emoji: setTab.cover.emoji || setTab.model.title.charAt(0)
                }
            }
        }
    }

    // ---- menu of one sticker or GIF
    PendingCommand {
        id: changeCommand
    }
    LazyPopup {
        id: cellMenu
        objectName: "stickerMenu"
        sourceComponent: ActionSheet {
            id: cellSheet
            property int index: -1
            readonly property var c: opened && index >= 0 && index < cells.count ? cells.get(index) : ({})
            function removeCell(cmd, fields) {
                changeCommand.run(Teleling.request(cmd, fields));
                cells.remove(index);
            }
            actions: [
                Kirigami.Action {
                    icon.name: "document-send"
                    text: i18nc("@action", "Send silently or later…")
                    onTriggered: {
                        sendMenu.index = cellSheet.index;
                        sendMenu.open();
                    }
                },
                Kirigami.Action {
                    visible: !root.gifs && root.source !== "favorite"
                    icon.name: "favorite"
                    text: i18nc("@action", "Add to favorites")
                    onTriggered: changeCommand.run(Teleling.request("sticker_favorite", { file_id: cells.get(cellSheet.index).file_id, favorite: true }))
                },
                Kirigami.Action {
                    visible: root.source === "favorite"
                    icon.name: "edit-delete-remove"
                    text: i18nc("@action", "Remove from favorites")
                    onTriggered: cellSheet.removeCell("sticker_favorite", { file_id: cells.get(cellSheet.index).file_id, favorite: false })
                },
                Kirigami.Action {
                    visible: root.source === "recent"
                    icon.name: "edit-delete-remove"
                    text: i18nc("@action", "Remove from recently used")
                    onTriggered: cellSheet.removeCell("sticker_recent_remove", { file_id: cells.get(cellSheet.index).file_id })
                },
                Kirigami.Action {
                    visible: root.gifs
                    icon.name: "edit-delete-remove"
                    text: i18nc("@action", "Remove from saved GIFs")
                    onTriggered: cellSheet.removeCell("gif_save", { file_id: cells.get(cellSheet.index).file_id, saved: false })
                },
                Kirigami.Action {
                    visible: !root.gifs && (cellSheet.c.setId || "").length > 0
                    icon.name: "view-list-icons"
                    text: i18nc("@action", "Show the set")
                    onTriggered: {
                        const id = cells.get(cellSheet.index).setId;
                        root.close();
                        applicationWindow().openLayer("pages/StickerSetPage.qml", { setId: id });
                    }
                }
            ]
        }
    }
    SendMenu {
        id: sendMenu
        property int index: -1
        canWhenOnline: root.canWhenOnline
        ownChat: root.ownChat
        onChosen: options => root.pick(index, options)
    }
}
