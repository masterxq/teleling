// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// Own profile: picture, name, bio.
FormCard.FormCardPage {
    id: page

    readonly property var profile: Teleling.profile
    readonly property bool dirty: givenField.text !== (profile.first_name || "") || familyField.text !== (profile.last_name || "")
                                  || aboutField.text !== (profile.bio || "")

    title: i18nc("@title", "Profile")

    function save() {
        saveCommand.run(Teleling.setProfile({ first_name: givenField.text.trim(), last_name: familyField.text.trim(), bio: aboutField.text.trim() }));
    }

    PendingCommand {
        id: saveCommand
        onSucceeded: applicationWindow().showConfirmation(i18n("Profile saved"))
    }
    PendingCommand {
        id: pictureCommand
    }

    actions: [
        Kirigami.Action {
            icon.name: "document-save"
            text: i18nc("@action:button", "Save")
            enabled: page.dirty && givenField.text.trim().length > 0 && !saveCommand.busy
            onTriggered: page.save()
        }
    ]

    AvatarPicker {
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: Kirigami.Units.gridUnit
        implicitWidth: Kirigami.Units.gridUnit * 7
        key: Teleling.user
        path: page.profile.avatar || ""
        name: page.profile.name || ""
        enabled: !pictureCommand.busy
        dialogTitle: i18nc("@title:window", "Choose profile picture")
        onChosen: localPath => pictureCommand.run(Teleling.setProfile({ avatar: localPath }))
        onRemoved: pictureCommand.run(Teleling.setProfile({ avatar: "" }))
        QQC2.BusyIndicator {
            anchors.centerIn: parent
            running: pictureCommand.busy
            visible: running
        }
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Name")
    }
    FormCard.FormCard {
        FormCard.FormTextFieldDelegate {
            id: givenField
            label: i18nc("@label:textbox", "First name (required)")
            text: page.profile.first_name || ""
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextFieldDelegate {
            id: familyField
            label: i18nc("@label:textbox", "Last name (optional)")
            text: page.profile.last_name || ""
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextFieldDelegate {
            id: aboutField
            label: i18nc("@label:textbox", "Bio")
            placeholderText: i18nc("@info:placeholder", "A few words about you")
            text: page.profile.bio || ""
        }
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormButtonDelegate {
            icon.name: "document-save"
            text: i18nc("@action:button", "Save")
            enabled: page.dirty && givenField.text.trim().length > 0 && !saveCommand.busy
            onClicked: page.save()
        }
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Account")
    }
    FormCard.FormCard {
        FormCard.FormButtonDelegate {
            objectName: "phoneRow"
            icon.name: "phone"
            text: i18nc("@label", "Phone number")
            description: Teleling.formatPhone(page.profile.number || Teleling.phoneNumber)
            onClicked: applicationWindow().openLayer("pages/PhoneChangePage.qml")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            objectName: "usernameRow"
            icon.name: "user"
            text: i18nc("@label", "Username")
            description: page.profile.username ? "@" + page.profile.username : i18n("Not set")
            onClicked: applicationWindow().openLayer("pages/UsernamePage.qml")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            icon.name: "view-private"
            text: i18nc("@title", "Privacy")
            description: i18n("Who sees your number, picture and bio")
            onClicked: applicationWindow().openLayer("pages/PrivacyPage.qml")
        }
    }
}
