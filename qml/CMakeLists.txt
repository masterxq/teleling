# SPDX-License-Identifier: AGPL-3.0-or-later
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
        components/ActionSheet.qml
        components/AudioAttachment.qml
        components/AvatarPicker.qml
        components/BusyBar.qml
        components/Composer.qml
        components/ContactsPlaceholder.qml
        components/ContactDelegate.qml
        components/EmojiPicker.qml
        components/FloatingActionButton.qml
        components/LazyPopup.qml
        components/MediaAttachment.qml
        components/MessageDelegate.qml
        components/MessageFocus.qml
        components/MuteSheet.qml
        components/PendingCommand.qml
        components/PollView.qml
        components/ReactionPicker.qml
        components/SettingComboBox.qml
        components/SettingSwitch.qml
        components/StatusTicks.qml
        components/StayAtTop.qml
        components/Style.qml
        components/SyncText.qml
        components/SystemBack.qml
        components/ThreadAvatar.qml
        components/ThreadDelegate.qml
        components/TypingDots.qml
        components/UnreadBadge.qml
        components/VerifiedBadge.qml
        components/VoiceRecordButton.qml
        components/Watermark.qml
        js/Emoji.js
        pages/ChatDetailsPage.qml
        pages/ChatListPage.qml
        pages/ChatPage.qml
        pages/ForwardPage.qml
        pages/GroupMembersPage.qml
        pages/ImageViewerPage.qml
        pages/NewChatPage.qml
        pages/ProfilePage.qml
        pages/LoginPage.qml
        pages/SettingsPage.qml
        pages/StartPage.qml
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
