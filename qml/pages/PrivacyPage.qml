// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// Who may see or do what, one row per rule of the account, and the blocked people.
AccountPage {
    id: page

    readonly property var rules: result.rules || []

    title: i18nc("@title", "Privacy")
    loadCommand: "privacy_load"

    function keyText(key) {
        return { phone: i18nc("privacy: who sees it", "Phone number"), phone_lookup: i18nc("privacy", "Find me by my number"),
                 last_seen: i18nc("privacy: who sees it", "Last seen and online"), avatar: i18nc("privacy: who sees it", "Profile picture"),
                 bio: i18nc("privacy: who sees it", "Bio"), forwards: i18nc("privacy", "Link to me in forwarded messages"),
                 invites: i18nc("privacy", "Add me to groups and channels"), calls: i18nc("privacy", "Call me") }[key] || key;
    }
    function valueText(rule) {
        const base = { all: i18nc("privacy value", "Everybody"), contacts: i18nc("privacy value", "My contacts"),
                       nobody: i18nc("privacy value", "Nobody"), custom: i18nc("privacy value", "Rules of your own") }[rule.value] || rule.value;
        const allow = (rule.allow || []).length, deny = (rule.deny || []).length;
        if (allow === 0 && deny === 0)
            return base;
        return base + " (" + [allow > 0 ? "+" + allow : "", deny > 0 ? "−" + deny : ""].filter(t => t).join(", ") + ")";
    }

    FormCard.FormHeader {
        visible: page.loaded
        title: i18nc("@title:group", "Who can see or do this")
    }
    FormCard.FormCard {
        visible: page.loaded
        Repeater {
            model: page.rules
            delegate: FormCard.FormButtonDelegate {
                required property var modelData
                objectName: "privacy_" + modelData.key
                text: page.keyText(modelData.key)
                description: page.valueText(modelData)
                onClicked: {
                    const p = applicationWindow().openLayer("pages/PrivacyRulePage.qml", { rule: modelData, title: page.keyText(modelData.key) });
                    if (p)
                        p.changed.connect(rule => page && page.result && page.patch({ rules: page.rules.map(r => r.key === rule.key ? rule : r) }));
                }
            }
        }
    }
    FormCard.FormHeader {
        title: i18nc("@title:group", "Blocked")
    }
    FormCard.FormCard {
        FormCard.FormButtonDelegate {
            objectName: "blockedRow"
            icon.name: "im-ban-user"
            text: i18nc("@action", "Blocked people")
            onClicked: applicationWindow().openLayer("pages/BlockedPage.qml")
        }
    }
    Item { implicitHeight: Kirigami.Units.gridUnit }
}
