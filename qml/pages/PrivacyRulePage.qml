// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// One privacy rule: who, and the exceptions from it.
AccountPage {
    id: page

    required property var rule
    readonly property string key: rule.key
    readonly property bool exceptions: key !== "phone_lookup" && rule.value !== "custom"

    signal changed(var rule)

    loaded: true

    function save(values) {
        const answer = data => {
            rule = data.rule || Object.assign({}, rule, values);
            changed(rule);
        };
        run("privacy_set", Object.assign({ key: key, value: rule.value }, values), answer);
    }
    function names(ids) {
        return (ids || []).map(id => Teleling.contactName(id)).join(", ");
    }
    function pick(list) {
        const p = applicationWindow().openLayer("pages/PeoplePickerPage.qml", {
            selected: (rule[list] || []).slice(),
            title: list === "allow" ? i18nc("@title", "Always allow") : i18nc("@title", "Never allow")
        });
        if (!p)
            return;
        p.chosen.connect(ids => {
            // Nobody can be in both lists; the last choice counts.
            const other = list === "allow" ? "deny" : "allow";
            const values = { allow: rule.allow || [], deny: rule.deny || [] };
            values[list] = ids;
            values[other] = values[other].filter(id => !ids.includes(id));
            save(values);
        });
    }

    FormCard.FormHeader {
        title: page.title
    }
    FormCard.FormCard {
        Repeater {
            model: page.key === "phone_lookup" ? ["all", "contacts"] : ["all", "contacts", "nobody"]
            delegate: FormCard.FormRadioDelegate {
                required property string modelData
                objectName: "value_" + modelData
                text: ({ all: i18nc("privacy value", "Everybody"), contacts: i18nc("privacy value", "My contacts"), nobody: i18nc("privacy value", "Nobody") })[modelData]
                checked: page.rule.value === modelData
                autoExclusive: false
                enabled: !page.busy
                onClicked: {
                    // What Telegram has decides, not the tap.
                    checked = Qt.binding(() => page.rule.value === modelData);
                    if (page.rule.value !== modelData)
                        page.save({ value: modelData });
                }
            }
        }
    }
    FormCard.FormSectionText {
        visible: text.length > 0
        text: page.rule.value === "custom" ? i18n("Another app made rules that Teleling cannot show. They stay until you choose one of these.")
            : page.key === "last_seen" ? i18n("If you do not show it to somebody, you do not see theirs either.")
            : page.key === "phone_lookup" ? i18n("Who can find you on Telegram when they have your number in their contacts.")
            : page.key === "forwards" ? i18n("Without the link, forwarded messages show only your name.")
            : page.key === "calls" ? i18n("Teleling cannot take calls. This applies to your other devices.") : ""
    }

    FormCard.FormHeader {
        visible: page.exceptions
        title: i18nc("@title:group", "Exceptions")
    }
    FormCard.FormCard {
        visible: page.exceptions
        FormCard.FormButtonDelegate {
            objectName: "allowRow"
            visible: page.rule.value !== "all"
            icon.name: "list-add-user"
            text: i18nc("@action", "Always allow")
            description: page.names(page.rule.allow) || i18nc("nobody chosen", "Nobody")
            enabled: !page.busy
            onClicked: page.pick("allow")
        }
        FormCard.FormButtonDelegate {
            objectName: "denyRow"
            visible: page.rule.value !== "nobody"
            icon.name: "list-remove-user"
            text: i18nc("@action", "Never allow")
            description: page.names(page.rule.deny) || i18nc("nobody chosen", "Nobody")
            enabled: !page.busy
            onClicked: page.pick("deny")
        }
    }
    Item { implicitHeight: Kirigami.Units.gridUnit }
}
