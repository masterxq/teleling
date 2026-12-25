// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// Settings, grouped: profile, connection, notifications, contacts, media and storage, appearance, account, diagnostics,
// about. Values of the platform settings object (Teleling.settings) that the platform does not
// offer are not shown.
FormCard.FormCardPage {
    id: page

    readonly property QtObject s: Teleling.settings
    readonly property var storage: Teleling.storageUsage()

    title: i18nc("@title", "Settings")

    // ---- profile
    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.gridUnit
        FormCard.AbstractFormDelegate {
            Layout.fillWidth: true
            onClicked: applicationWindow().openLayer("pages/ProfilePage.qml")
            contentItem: RowLayout {
                spacing: Kirigami.Units.largeSpacing
                ThreadAvatar {
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 3
                    Layout.preferredHeight: Layout.preferredWidth
                    key: Teleling.user
                    path: Teleling.profile.avatar || ""
                    name: Teleling.profile.name || ""
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Kirigami.Heading {
                        Layout.fillWidth: true
                        level: 3
                        text: Teleling.profile.name || i18n("Set up your profile")
                        elide: Text.ElideRight
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: Teleling.formatPhone(Teleling.phoneNumber)
                        color: Kirigami.Theme.disabledTextColor
                        elide: Text.ElideRight
                    }
                }
                FormCard.FormArrow {
                    direction: Qt.RightArrow
                }
            }
        }
    }

    // ---- connection
    FormCard.FormHeader {
        title: i18nc("@title:group", "Connection")
    }
    FormCard.FormCard {
        FormCard.FormRadioDelegate {
            visible: !!page.s && page.s.syncMode !== undefined
            text: i18nc("@option:radio", "Always connected")
            description: i18n("Messages arrive immediately while the phone is awake. Uses more battery.")
            checked: !!page.s && page.s.syncMode === "persistent"
            onToggled: if (checked) page.s.syncMode = "persistent"
        }
        FormCard.FormRadioDelegate {
            visible: !!page.s && page.s.syncMode !== undefined
            text: i18nc("@option:radio", "Save battery")
            description: i18n("Teleling only checks for messages at intervals and when you open it.")
            checked: !!page.s && page.s.syncMode === "economical"
            onToggled: if (checked) page.s.syncMode = "economical"
        }
        FormCard.FormDelegateSeparator {}
        SettingComboBox {
            setting: "wakeupInterval"
            text: i18nc("@label:listbox", "Check while asleep")
            description: i18n("Wakes the phone briefly to fetch messages.")
            model: [
                { text: i18nc("wakeup interval", "Never"), value: 0 },
                { text: i18np("Every minute", "Every %1 minutes", 5), value: 5 },
                { text: i18np("Every minute", "Every %1 minutes", 10), value: 10 },
                { text: i18np("Every minute", "Every %1 minutes", 15), value: 15 },
                { text: i18np("Every minute", "Every %1 minutes", 30), value: 30 },
                { text: i18n("Every hour"), value: 60 }
            ]
        }
        FormCard.FormDelegateSeparator {}
        SettingSwitch {
            setting: "runInBackground"
            text: i18nc("@option:check", "Run in background")
            description: i18n("Start with the session and receive messages without the window open.")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            icon.name: "view-refresh"
            text: i18nc("@label", "Status")
            description: SyncText.connection()
            enabled: !Teleling.syncing
            onClicked: Teleling.fetchNow()
        }
    }

    // ---- notifications
    FormCard.FormHeader {
        title: i18nc("@title:group", "Notifications")
    }
    FormCard.FormCard {
        SettingSwitch {
            id: notifySwitch
            setting: "notificationsEnabled"
            text: i18nc("@option:check", "Show notifications")
        }
        FormCard.FormDelegateSeparator {}
        SettingComboBox {
            setting: "notificationPreviewLevel"
            enabled: notifySwitch.checked
            text: i18nc("@label:listbox", "Notification content")
            model: [
                { text: i18n("Name and message"), value: "full" },
                { text: i18n("Name only"), value: "name" },
                { text: i18n("No name or message"), value: "hidden" }
            ]
        }
        FormCard.FormDelegateSeparator { visible: !Kirigami.Settings.isMobile }
        // Plasma Mobile does not offer replies in notifications yet.
        SettingSwitch {
            setting: "inlineReply"
            visible: available && !Kirigami.Settings.isMobile
            enabled: notifySwitch.checked
            text: i18nc("@option:check", "Reply from notifications")
        }
        FormCard.FormDelegateSeparator { visible: pushSetting.visible }
        PushSetting {
            id: pushSetting
            objectName: "pushSetting"
        }
    }
    FormCard.FormSectionText {
        objectName: "pushNote"
        visible: pushSetting.visible
        text: !pushSetting.enabled ? pushSetting.statusText : i18n("The push service, Mozilla's unless you chose another one, only learns that and when something arrives for you, not what.")
    }

    // ---- contacts
    FormCard.FormHeader {
        title: i18nc("@title:group", "Contacts")
    }
    FormCard.FormCard {
        SettingSwitch {
            setting: "addressBookEnabled"
            enabled: !!page.s && !!page.s.addressBookAvailable
            text: i18nc("@option:check", "Use phone book")
            description: enabled ? i18n("Shows the names and pictures of your phone book. The phone book is not uploaded; a number is only looked up on Telegram when you tap it.")
                                 : i18n("No address book is available on this system.")
        }
    }

    // ---- media and storage
    FormCard.FormHeader {
        visible: mediaCard.visible
        title: i18nc("@title:group", "Media and storage")
    }
    FormCard.FormCard {
        id: mediaCard
        visible: downloadBox.available || page.storage.db_bytes !== undefined
        SettingComboBox {
            id: downloadBox
            setting: "autoDownloadMaxBytes"
            text: i18nc("@label:listbox", "Download pictures and voice messages automatically")
            description: i18n("Larger files and other attachments download when you tap them.")
            model: [
                { text: i18nc("automatic download", "Never"), value: 0 },
                { text: i18nc("automatic download", "Up to %1", Teleling.formatSize(1024 * 1024)), value: 1024 * 1024 },
                { text: i18nc("automatic download", "Up to %1", Teleling.formatSize(2 * 1024 * 1024)), value: 2 * 1024 * 1024 },
                { text: i18nc("automatic download", "Up to %1", Teleling.formatSize(5 * 1024 * 1024)), value: 5 * 1024 * 1024 },
                { text: i18nc("automatic download", "Up to %1", Teleling.formatSize(10 * 1024 * 1024)), value: 10 * 1024 * 1024 },
                { text: i18nc("automatic download", "Up to %1", Teleling.formatSize(25 * 1024 * 1024)), value: 25 * 1024 * 1024 }
            ]
        }
        FormCard.FormDelegateSeparator { visible: downloadBox.available }
        SettingSwitch {
            setting: "autoDownloadOnMetered"
            enabled: downloadBox.current !== 0
            text: i18nc("@option:check", "Also on mobile data")
        }
        FormCard.FormDelegateSeparator { visible: page.storage.db_bytes !== undefined }
        FormCard.FormTextDelegate {
            visible: page.storage.db_bytes !== undefined
            icon.name: "drive-harddisk"
            text: i18nc("@label", "Storage used")
            description: i18n("Messages %1 · pictures and files %2", Teleling.formatSize(page.storage.db_bytes || 0),
                              Teleling.formatSize(page.storage.files_bytes || 0))
        }
    }

    // ---- layout
    FormCard.FormHeader {
        title: i18nc("@title:group", "Appearance")
    }
    FormCard.FormCard {
        SettingSwitch {
            id: collapseSwitch
            setting: "autoCollapseWindow"
            text: i18nc("@option:check", "Collapse the chat list when a chat opens")
            description: i18n("On wide screens. Swipe in from the left edge to bring it back.")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormComboBoxDelegate {
            text: i18nc("@label:listbox", "Collapse to")
            textRole: "text"
            valueRole: "value"
            model: [
                { text: i18n("A column of pictures"), value: "rail" },
                { text: i18n("Nothing (hide the list)"), value: "hidden" }
            ]
            Component.onCompleted: currentIndex = Math.max(0, indexOfValue(applicationWindow().uiSettings.collapseTo))
            onActivated: applicationWindow().uiSettings.collapseTo = currentValue
        }
    }

    // ---- account
    FormCard.FormHeader {
        title: i18nc("@title:group", "Account")
    }
    FormCard.FormCard {
        FormCard.FormButtonDelegate {
            objectName: "devicesRow"
            icon.name: "computer"
            text: i18nc("@title", "Devices")
            description: i18n("Logged in to your account; link another one")
            onClicked: applicationWindow().openLayer("pages/DevicesPage.qml")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            objectName: "passwordRow"
            icon.name: "lock"
            text: i18nc("@title", "Password and e-mail")
            description: i18n("Two-step verification, recovery address")
            onClicked: applicationWindow().openLayer("pages/PasswordPage.qml")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            objectName: "privacyRow"
            icon.name: "view-private"
            text: i18nc("@title", "Privacy")
            description: i18n("Who can see and do what, blocked people")
            onClicked: applicationWindow().openLayer("pages/PrivacyPage.qml")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            objectName: "usernameRow"
            icon.name: "user"
            text: i18nc("@label", "Username")
            description: Teleling.profile.username ? "@" + Teleling.profile.username : i18n("Not set")
            onClicked: applicationWindow().openLayer("pages/UsernamePage.qml")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            objectName: "phoneRow"
            icon.name: "phone"
            text: i18nc("@title", "Change number")
            description: Teleling.formatPhone(Teleling.phoneNumber)
            onClicked: applicationWindow().openLayer("pages/PhoneChangePage.qml")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            objectName: "deleteRow"
            icon.name: "edit-delete"
            text: i18nc("@title", "Delete account")
            description: i18n("Now, or when you do not use it any more")
            onClicked: applicationWindow().openLayer("pages/DeleteAccountPage.qml")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            icon.name: "system-log-out"
            icon.color: Kirigami.Theme.negativeTextColor
            text: i18nc("@action", "Log out")
            enabled: !logoutCommand.busy
            onClicked: logoutDialog.open()
        }
    }

    // ---- diagnostics
    FormCard.FormHeader {
        visible: !!page.s && page.s.logLevel !== undefined
        title: i18nc("@title:group", "Diagnostics")
    }
    FormCard.FormCard {
        visible: !!page.s && page.s.logLevel !== undefined
        SettingComboBox {
            setting: "logLevel"
            text: i18nc("@label:listbox", "Log detail")
            description: i18n("More detail helps to find errors, but makes the log larger.")
            model: [
                { text: i18nc("log level", "Errors only"), value: "quiet" },
                { text: i18nc("log level", "Normal"), value: "normal" },
                { text: i18nc("log level", "Detailed"), value: "debug" },
                { text: i18nc("log level", "Everything"), value: "trace" }
            ]
        }
        FormCard.FormDelegateSeparator {}
        SettingSwitch {
            setting: "logToFile"
            text: i18nc("@option:check", "Write log to a file")
            description: page.s && page.s.logFile ? page.s.logFile : ""
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            visible: !!page.s && typeof page.s.exportLog === "function"
            enabled: !!page.s && !!page.s.logToFile
            icon.name: "document-save-as"
            text: i18nc("@action", "Save log…")
            description: i18n("The log can contain names and phone numbers. Share it only with people you trust and delete the copy when it is no longer needed.")
            onClicked: logDialog.open()
        }
    }

    // ---- about
    FormCard.FormHeader {
        title: i18nc("@title:group", "About")
    }
    FormCard.FormCard {
        FormCard.FormTextDelegate {
            text: i18nc("@title", "Teleling") + " " + Qt.application.version
            description: i18n("Messenger for Telegram on Linux phones. Free software under the GNU GPL 3.0 or later.")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextDelegate {
            text: i18n("Not an official Telegram app")
            description: i18n("Teleling uses the Telegram API and is not affiliated with Telegram.")
        }
    }
    Item { implicitHeight: Kirigami.Units.gridUnit }

    PendingCommand {
        id: logoutCommand
    }

    FileDialog {
        id: logDialog
        title: i18nc("@title:window", "Save log")
        fileMode: FileDialog.SaveFile
        onAccepted: applicationWindow().showPassiveNotification(page.s.exportLog(selectedFile) ? i18n("Log saved") : i18n("The log could not be saved."))
    }

    Kirigami.PromptDialog {
        id: logoutDialog
        title: i18nc("@title:dialog", "Log out?")
        subtitle: i18n("The messages are removed from this device. Your chats stay on the servers of Telegram and on your other devices.")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: i18nc("@action:button", "Log out")
                icon.name: "system-log-out"
                onTriggered: {
                    logoutDialog.close();
                    logoutCommand.run(Teleling.logout());
                }
            }
        ]
    }
}
