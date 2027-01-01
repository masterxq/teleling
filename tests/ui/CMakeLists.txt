# SPDX-License-Identifier: GPL-3.0-or-later
# teleling-ui-preview: the real QML in the demo mode (DemoSession), for screenshots (QT_QPA_PLATFORM=offscreen) and manual UI work.
add_executable(teleling-ui-preview preview.cpp PushStandIn.h)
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

# Every text has a German translation, and the C++ parts find it.
add_test(NAME catalog COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/check-catalog.sh ${CMAKE_SOURCE_DIR})
if(TARGET teleling-ui-preview-mo)
    add_executable(tst_catalog tst_catalog.cpp)
    target_link_libraries(tst_catalog PRIVATE teleling_demo teleling_models teleling_platform Qt6::Test KF6::I18n)
    target_compile_definitions(tst_catalog PRIVATE TELELING_LOCALE_DIR="${CMAKE_CURRENT_BINARY_DIR}/locale")
    add_dependencies(tst_catalog teleling-ui-preview-mo)
    add_test(NAME catalog-domain COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_catalog>)
    set_tests_properties(catalog-domain PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# Loads every page once offscreen and fails on QML warnings.
add_test(NAME ui-smoke COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:teleling-ui-preview> --check)
set_tests_properties(ui-smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1" TIMEOUT 600)

add_executable(tst_models tst_models.cpp)
target_link_libraries(tst_models PRIVATE teleling_demo teleling_models teleling_platform Qt6::Test Qt6::Gui)
add_test(NAME ui-models COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_models>)
set_tests_properties(ui-models PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The message and chat list models against a stand-in core: loading older pages, albums, changed ids, order.
add_executable(tst_history tst_history.cpp)
target_link_libraries(tst_history PRIVATE teleling_models teleling_platform Qt6::Test Qt6::Gui)
add_test(NAME ui-history COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_history>)
set_tests_properties(ui-history PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Touch input on the real pages: a tap opens a chat without a menu, long press and right click open it.
add_executable(tst_touch tst_touch.cpp)
target_link_libraries(tst_touch PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-touch COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_touch>)
set_tests_properties(ui-touch PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1" TIMEOUT 600)

# Voice messages by touch: hold, slide to cancel, tap. A generated tone stands in for the microphone; the audio
# servers of the session are out of reach.
add_executable(tst_voice tst_voice.cpp)
target_link_libraries(tst_voice PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-voice COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_voice>)
set_tests_properties(ui-voice PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1;TELELING_VOICE_SOURCE=tone;PULSE_SERVER=unix:/nonexistent;PIPEWIRE_REMOTE=nonexistent"
    TIMEOUT 120)

# The account pages and the login against the demo core. A file stands in for the camera (raw pictures with a QR code).
add_executable(tst_account tst_account.cpp PushStandIn.h)
target_link_libraries(tst_account PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-account COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_account>)
set_tests_properties(ui-account PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1;PIPEWIRE_REMOTE=nonexistent" TIMEOUT 600)

# Sending: files, silent and scheduled messages, stickers, the position, polls.
add_executable(tst_send tst_send.cpp)
target_link_libraries(tst_send PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-send COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_send>)
set_tests_properties(ui-send PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1;PIPEWIRE_REMOTE=nonexistent" TIMEOUT 600)

# Sponsored messages: where they are, when they count as seen, opening, reporting.
add_executable(tst_ads tst_ads.cpp)
target_link_libraries(tst_ads PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-ads COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_ads>)
set_tests_properties(ui-ads PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1;PULSE_SERVER=unix:/nonexistent;PIPEWIRE_REMOTE=nonexistent" TIMEOUT 600)

# Bots: buttons, keyboards, commands, starting one.
add_executable(tst_bots tst_bots.cpp)
target_link_libraries(tst_bots PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-bots COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_bots>)
set_tests_properties(ui-bots PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1;PULSE_SERVER=unix:/nonexistent;PIPEWIRE_REMOTE=nonexistent" TIMEOUT 600)

# Forums: the topics of a group, the way back, forwarding, topics that go away, hundreds of them.
add_executable(tst_forum tst_forum.cpp)
target_link_libraries(tst_forum PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
add_test(NAME ui-forum COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_forum>)
set_tests_properties(ui-forum PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1;PULSE_SERVER=unix:/nonexistent;PIPEWIRE_REMOTE=nonexistent" TIMEOUT 600)

# Animated stickers: playing, limits, broken files.
add_executable(tst_sticker tst_sticker.cpp)
target_link_libraries(tst_sticker PRIVATE teleling_models Qt6::Quick Qt6::Test)
target_compile_definitions(tst_sticker PRIVATE TELELING_WEBM="${CMAKE_SOURCE_DIR}/core/teleling-core/src/demo/media/sticker.webm")
add_test(NAME ui-sticker COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_sticker>)
set_tests_properties(ui-sticker PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 600)

# Nothing above reaches the camera, the portals or notifications of the session.
add_executable(tst_isolation tst_isolation.cpp)
target_link_libraries(tst_isolation PRIVATE teleling_demo teleling_models teleling_platform Qt6::Test Qt6::DBus Qt6::Multimedia)
add_dependencies(tst_isolation teleling-ui-preview tst_account)
target_compile_definitions(tst_isolation PRIVATE
    TELELING_PREVIEW="$<TARGET_FILE:teleling-ui-preview>" TELELING_TST_ACCOUNT="$<TARGET_FILE:tst_account>")
add_test(NAME ui-isolation COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_isolation>)
set_tests_properties(ui-isolation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1" TIMEOUT 600)

# Cameras that do not answer: the window goes on, the camera is free afterwards. The camera portal is a stand-in.
add_executable(tst_camera tst_camera.cpp)
target_link_libraries(tst_camera PRIVATE teleling_models Qt6::Multimedia Qt6::Test Qt6::DBus)
add_test(NAME ui-camera COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:tst_camera>)
# Alone: it measures how long the event loop stands still.
set_tests_properties(ui-camera PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120 RUN_SERIAL TRUE)

# The onboarding pages (welcome, login) without an account.
add_test(NAME ui-smoke-onboarding COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:teleling-ui-preview> --check --unregistered)
set_tests_properties(ui-smoke-onboarding PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1" TIMEOUT 600)

# The preview keeps its configuration in the temporary folder: one for each of its tests, they run side by side.
foreach(_t ui-smoke ui-smoke-onboarding)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/tmp/${_t})
    set_property(TEST ${_t} APPEND PROPERTY ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}/tmp/${_t}")
endforeach()

# About the seconds each one takes: ctest -j starts the longest first, also in a new build folder.
set_tests_properties(ui-touch ui-smoke PROPERTIES COST 150)
set_tests_properties(ui-account ui-ads ui-bots PROPERTIES COST 75)
set_tests_properties(ui-send ui-forum PROPERTIES COST 35)

# Timings with a large phone book; run by hand.
add_executable(bench_phonebook bench_phonebook.cpp)
target_link_libraries(bench_phonebook PRIVATE
    teleling_demo teleling_models teleling_platform teleling_qmlplugin
    Qt6::Quick Qt6::QuickControls2 Qt6::Test KF6::I18n KF6::I18nQml)
