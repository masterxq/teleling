// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Choosing people and groups (user ids and "chat:<thread>").
Kirigami.ScrollablePage {
    id: page

    property var selected: []

    signal chosen(var ids)

    function toggle(id) {
        selected = selected.includes(id) ? selected.filter(s => s !== id) : selected.concat([id]);
    }
    // Groups, and people with a chat who are not contacts.
    readonly property var chats: {
        const list = [];
        for (let i = 0; i < threads.count; ++i) {
            const t = threads.get(i);
            if (t.kind === "group" && t.joined !== false)
                list.push({ id: "chat:" + t.id, key: t.id, kind: "group", name: t.title, avatar: t.avatar });
            else if (t.kind === "contact" && t.user && !Teleling.contact(t.user).is_contact)
                list.push({ id: t.user, key: t.user, kind: "contact", name: Teleling.contactName(t.user, t.title), avatar: t.avatar });
        }
        return list;
    }

    header: QQC2.Control {
        padding: Kirigami.Units.largeSpacing
        contentItem: Kirigami.SearchField {
            id: searchField
            objectName: "pickerSearch"
            placeholderText: i18nc("@info:placeholder", "Search people and groups")
        }
    }
    footer: QQC2.ToolBar {
        contentItem: MainButton {
            objectName: "pickerDone"
            text: page.selected.length > 0 ? i18ncp("@action:button", "Use %1 person or group", "Use %1 people or groups", page.selected.length) : i18nc("@action:button", "Use nobody")
            onClicked: {
                page.chosen(page.selected);
                const layers = applicationWindow().pageStack.layers;
                if (layers.currentItem === page)
                    layers.pop();
            }
        }
    }

    ThreadListModel {
        id: threads
        filterText: searchField.text.trim()
    }

    component Choice: ContactDelegate {
        required property string choice
        objectName: "pickerRow"
        checkable: false
        highlighted: page.selected.includes(choice)
        trailingText: highlighted ? "✓" : ""
        Accessible.checkable: true
        Accessible.checked: highlighted
        onClicked: page.toggle(choice)
    }

    ListView {
        id: list
        objectName: "pickerList"
        currentIndex: -1
        StayAtTop {
            view: list
        }
        model: ContactModel {
            filterText: searchField.text.trim()
        }
        delegate: Choice {
            required property string user
            required property string avatar
            required name
            required subtitle
            choice: user
            avatarKey: user
            avatarPath: avatar
        }
        footer: ColumnLayout {
            width: ListView.view.width
            spacing: 0
            Kirigami.ListSectionHeader {
                Layout.fillWidth: true
                visible: page.chats.length > 0
                text: i18nc("@title:group", "Groups and chats")
            }
            Repeater {
                model: page.chats
                delegate: Choice {
                    required property var modelData
                    Layout.fillWidth: true
                    choice: modelData.id
                    avatarKey: modelData.key
                    avatarKind: modelData.kind
                    avatarPath: modelData.avatar || ""
                    name: modelData.name
                }
            }
        }
    }
}
