# SPDX-License-Identifier: GPL-3.0-or-later
# QML module org.teleling.ui (static library). Consumers link teleling_qmlplugin, add
# Q_IMPORT_QML_PLUGIN(org_teleling_uiPlugin) and load engine.loadFromModule("org.teleling.ui", "Main").
# The C++ side (module org.teleling.models) must be registered first via TelelingModels::initialize().
set_source_files_properties(components/Style.qml components/SyncText.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
# Imported by path ("../js/Emoji.js"), not as a module type; no qmldir entry.
set_source_files_properties(js/Emoji.js PROPERTIES QT_QML_SKIP_QMLDIR_ENTRY TRUE)
set_source_files_properties(${CMAKE_SOURCE_DIR}/data/icons/org.teleling.Teleling.svg PROPERTIES QT_RESOURCE_ALIAS images/teleling.svg)
set_source_files_properties(${CMAKE_SOURCE_DIR}/data/icons/teleling-pattern-light.svg PROPERTIES QT_RESOURCE_ALIAS images/teleling-pattern-light.svg)
set_source_files_properties(${CMAKE_SOURCE_DIR}/data/icons/teleling-pattern-dark.svg PROPERTIES QT_RESOURCE_ALIAS images/teleling-pattern-dark.svg)

qt_add_library(teleling_qml STATIC)
qt_add_qml_module(teleling_qml
    URI org.teleling.ui
    VERSION 1.0
    QML_FILES
        Main.qml
        components/AccountPage.qml
        components/ActionSheet.qml
        components/AdActions.qml
        components/AdBar.qml
        components/AdCard.qml
        components/AdMenuButton.qml
        components/AdSeen.qml
        components/AudioAttachment.qml
        components/AvatarPicker.qml
        components/BotActions.qml
        components/BotButtons.qml
        components/BusyBar.qml
        components/CodeEntry.qml
        components/Composer.qml
        components/ConfirmDialog.qml
        components/ContactDelegate.qml
        components/ContactsPlaceholder.qml
        components/DaysComboBox.qml
        components/DeleteAccountDialog.qml
        components/EmojiPicker.qml
        components/FloatingActionButton.qml
        components/FormPage.qml
        components/LazyPopup.qml
        components/LinkDialog.qml
        components/LocationDialog.qml
        components/MainButton.qml
        components/MediaAttachment.qml
        components/MessageDelegate.qml
        components/MessageFocus.qml
        components/MuteSheet.qml
        components/NewPasswordFields.qml
        components/NewSessionBanner.qml
        components/PendingCommand.qml
        components/PhoneNumberField.qml
        components/PollView.qml
        components/PushSetting.qml
        components/ReactionPicker.qml
        components/ScheduleDialog.qml
        components/SecretField.qml
        components/SendMenu.qml
        components/SettingComboBox.qml
        components/SettingSwitch.qml
        components/SideButton.qml
        components/StatusTicks.qml
        components/StayAtTop.qml
        components/StickerCell.qml
        components/StickerPicker.qml
        components/Style.qml
        components/SyncText.qml
        components/SystemBack.qml
        components/ThreadAvatar.qml
        components/ThreadDelegate.qml
        components/TopicList.qml
        components/TouchCheckBox.qml
        components/TouchField.qml
        components/TypingDots.qml
        components/UnreadBadge.qml
        components/VerifiedBadge.qml
        components/VoiceRecordButton.qml
        components/Watermark.qml
        js/Emoji.js
        pages/BlockedPage.qml
        pages/ChatDetailsPage.qml
        pages/ChatListPage.qml
        pages/ChatPage.qml
        pages/DeleteAccountPage.qml
        pages/DevicesPage.qml
        pages/ForwardPage.qml
        pages/GroupMembersPage.qml
        pages/ImageViewerPage.qml
        pages/LinkDevicePage.qml
        pages/LoginPage.qml
        pages/NewChatPage.qml
        pages/PasswordFormPage.qml
        pages/PasswordPage.qml
        pages/PeoplePickerPage.qml
        pages/PhoneChangePage.qml
        pages/PollPage.qml
        pages/PrivacyPage.qml
        pages/PrivacyRulePage.qml
        pages/ProfilePage.qml
        pages/ScheduledPage.qml
        pages/SettingsPage.qml
        pages/StartPage.qml
        pages/StickerSetPage.qml
        pages/UsernamePage.qml
        pages/WelcomePage.qml
    RESOURCES
        ${CMAKE_SOURCE_DIR}/data/icons/org.teleling.Teleling.svg
        ${CMAKE_SOURCE_DIR}/data/icons/teleling-pattern-light.svg
        ${CMAKE_SOURCE_DIR}/data/icons/teleling-pattern-dark.svg
)

# German (and later other) translations: po/<lang>/teleling.po
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/po)
    ki18n_install(po)
endif()
