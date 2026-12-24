// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// One sticker set: look at it, add it or take it away.
Kirigami.Page {
    id: page

    // One of them: id of the set, or its name (from a link).
    property string setId
    property string setName
    property var set: null
    property string problem
    property int total: -1

    title: set ? set.title : i18nc("@title", "Stickers")
    padding: 0

    function load() {
        if (!loadCommand.busy && (total < 0 || cells.count < total))
            loadCommand.run(Teleling.request("sticker_set_load", Object.assign(setId ? { set: setId } : { name: setName }, { offset: cells.count, limit: 100 })));
    }
    Component.onCompleted: load()

    PendingCommand {
        id: loadCommand
        handlesErrors: true
        onSucceeded: data => {
            page.problem = "";
            page.set = data.set;
            if (data.set && data.set.id)
                page.setId = data.set.id;
            const found = data.stickers || [];
            for (const s of found)
                cells.append({ file_id: s.file_id, thumb_id: s.thumb_id || 0, emoji: s.emoji || "", format: s.format || "", thumb_format: s.thumb_format || "",
                               file: s.file || "", thumb: s.thumb || "" });
            page.total = found.length > 0 ? data.total || 0 : cells.count;
        }
        onFailed: (error, text) => page.problem = text.charAt(0).toUpperCase() + text.slice(1) + "."
    }
    PendingCommand {
        id: installCommand
        property bool installed
        onSucceeded: page.set = Object.assign({}, page.set, { installed: installed })
    }
    ListModel {
        id: cells
    }

    GridView {
        id: grid
        objectName: "setGrid"
        anchors.fill: parent
        anchors.margins: Kirigami.Units.smallSpacing
        readonly property int columns: Math.max(3, Math.floor(width / (Kirigami.Units.gridUnit * 5.5)))
        cellWidth: Math.floor(width / columns)
        cellHeight: cellWidth
        cacheBuffer: cellHeight
        clip: true
        model: cells
        onContentYChanged: if (contentY + height * 2 > contentHeight) page.load()
        delegate: Item {
            id: cell
            objectName: "setSticker"
            required property var model
            width: grid.cellWidth
            height: grid.cellHeight
            StickerCell {
                anchors.fill: parent
                anchors.margins: Kirigami.Units.smallSpacing
                fileId: cell.model.file_id
                thumbId: cell.model.thumb_id
                format: cell.model.format
                thumbFormat: cell.model.thumb_format
                file: cell.model.file
                thumb: cell.model.thumb
                emoji: cell.model.emoji
            }
        }
    }
    QQC2.BusyIndicator {
        anchors.centerIn: parent
        running: loadCommand.busy && cells.count === 0
        visible: running
    }
    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: parent.width - Kirigami.Units.gridUnit * 4
        visible: page.problem.length > 0
        icon.name: "network-disconnect"
        text: i18n("The stickers could not be loaded")
        explanation: page.problem
        helpfulAction: Kirigami.Action {
            icon.name: "view-refresh"
            text: i18nc("@action:button", "Try Again")
            onTriggered: page.load()
        }
    }

    footer: QQC2.ToolBar {
        visible: page.set !== null
        contentItem: MainButton {
            objectName: "installSet"
            highlighted: !(page.set && page.set.installed)
            enabled: !installCommand.busy
            text: page.set && page.set.installed ? i18nc("@action:button sticker set", "Remove from my stickers") : i18nc("@action:button sticker set", "Add to my stickers")
            onClicked: {
                installCommand.installed = !page.set.installed;
                installCommand.run(Teleling.request("sticker_set_install", { set: page.setId, installed: installCommand.installed }));
            }
        }
    }
}
