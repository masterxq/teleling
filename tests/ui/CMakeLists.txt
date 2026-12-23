# SPDX-License-Identifier: AGPL-3.0-or-later
# teleling-ui-preview: the real QML in the demo mode (DemoSession), for screenshots (QT_QPA_PLATFORM=offscreen) and manual UI work.
add_executable(teleling-ui-preview preview.cpp)
target_link_libraries(teleling-ui-preview PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 KF6::I18n KF6::I18nQml)
target_compile_definitions(teleling-ui-preview PRIVATE
    TELELING_PREVIEW_LOCALE_DIR="${CMAKE_CURRENT_BINARY_DIR}/locale")

# Compile the German catalog for the preview (installed translations come from qml/po via ki18n_install).
find_program(MSGFMT_EXECUTABLE msgfmt)
if(MSGFMT_EXECUTABLE AND EXISTS ${CMAKE_SOURCE_DIR}/qml/po/de/teleling.po)
    set(_mo ${CMAKE_CURRENT_BINARY_DIR}/locale/de/LC_MESSAGES/teleling.mo)
    add_custom_command(OUTPUT ${_mo}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/locale/de/LC_MESSAGES
        COMMAND ${MSGFMT_EXECUTABLE} -o ${_mo} ${CMAKE_SOURCE_DIR}/qml/po/de/teleling.po
        DEPENDS ${CMAKE_SOURCE_DIR}/qml/po/de/teleling.po)
    add_custom_target(teleling-ui-preview-mo ALL DEPENDS ${_mo})
    add_dependencies(teleling-ui-preview teleling-ui-preview-mo)
endif()

# Loads every page once offscreen and fails on QML warnings.
add_test(NAME ui-smoke COMMAND teleling-ui-preview --check)
set_tests_properties(ui-smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1" TIMEOUT 120)

add_executable(tst_models tst_models.cpp)
target_link_libraries(tst_models PRIVATE teleling_demo teleling_models teleling_platform Qt6::Test Qt6::Gui)
add_test(NAME ui-models COMMAND tst_models)
set_tests_properties(ui-models PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# CallSession, the call log and the video handoff against a stand-in core (no call library, no demo core needed).
add_executable(tst_callsession tst_callsession.cpp)
target_link_libraries(tst_callsession PRIVATE teleling_models teleling_platform teleling_test_corebackend Qt6::Test Qt6::Gui Qt6::Multimedia)
add_test(NAME ui-callsession COMMAND tst_callsession)
set_tests_properties(ui-callsession PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;TELELING_CAMERA_SOURCE=none")

# Calls by touch with the demo counterpart; generated camera pictures, no audio server or camera of the session.
add_executable(tst_calls tst_calls.cpp)
target_link_libraries(tst_calls PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-calls COMMAND tst_calls)
set_tests_properties(ui-calls PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1;TELELING_CAMERA_SOURCE=test;TELELING_CALLS_AUDIO=tone;PULSE_SERVER=unix:/nonexistent;PIPEWIRE_REMOTE=nonexistent"
    TIMEOUT 120)

# Touch input on the real pages: a tap opens a chat without a menu, long press and right click open it.
add_executable(tst_touch tst_touch.cpp)
target_link_libraries(tst_touch PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-touch COMMAND tst_touch)
set_tests_properties(ui-touch PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1" TIMEOUT 240)

# Voice messages by touch: hold, slide to cancel, tap. A generated tone stands in for the microphone; the audio
# servers of the session are out of reach.
add_executable(tst_voice tst_voice.cpp)
target_link_libraries(tst_voice PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-voice COMMAND tst_voice)
set_tests_properties(ui-voice PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1;TELELING_VOICE_SOURCE=tone;PULSE_SERVER=unix:/nonexistent;PIPEWIRE_REMOTE=nonexistent"
    TIMEOUT 120)

# The onboarding pages (welcome, registration, linking) without an account.
add_test(NAME ui-smoke-onboarding COMMAND teleling-ui-preview --check --unregistered)
set_tests_properties(ui-smoke-onboarding PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1" TIMEOUT 120)
