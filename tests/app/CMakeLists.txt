# SPDX-License-Identifier: GPL-3.0-or-later
# Tests for src/app: process life cycle of the teleling executable on a private session bus.
find_program(DBUS_RUN_SESSION dbus-run-session)
find_program(GDBUS gdbus)
if(DBUS_RUN_SESSION AND GDBUS)
    add_test(NAME app-dbus-activation
             COMMAND /bin/sh ${CMAKE_CURRENT_SOURCE_DIR}/dbus_activation.sh $<TARGET_FILE:teleling>
                     ${CMAKE_CURRENT_BINARY_DIR}/dbus-activation)
    set_tests_properties(app-dbus-activation PROPERTIES TIMEOUT 120)
    if(TARGET KUnifiedPush)
        add_test(NAME app-push-activation
                 COMMAND /bin/sh ${CMAKE_CURRENT_SOURCE_DIR}/push_activation.sh $<TARGET_FILE:teleling>
                         ${CMAKE_CURRENT_BINARY_DIR}/push-activation)
        set_tests_properties(app-push-activation PROPERTIES TIMEOUT 60)
    endif()
endif()

# The program itself uses the real camera, microphone and position, its demo mode never; tests/isolate.cpp is not in it.
add_test(NAME app-real-devices
         COMMAND ${TELELING_ON_TEST_BUS} /bin/sh ${CMAKE_CURRENT_SOURCE_DIR}/real_devices.sh $<TARGET_FILE:teleling>
                 $<TARGET_FILE:test_application> ${CMAKE_CURRENT_BINARY_DIR}/real-devices)
set_tests_properties(app-real-devices PROPERTIES TIMEOUT 120)

# Window life cycle with the real QML on sample data.
add_executable(test_application test_application.cpp)
target_include_directories(test_application PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(test_application PRIVATE
    teleling_app teleling_demo teleling_models teleling_qmlplugin
    Qt6::Test Qt6::Widgets Qt6::Quick KF6::I18n KF6::I18nQml)
add_test(NAME app-application COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:test_application>)
set_tests_properties(app-application PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_MOBILE=1;QT_LOGGING_RULES=teleling.*.debug=false"
    TIMEOUT 120)

# Start of the core: key file, key and database errors, starting over.
add_executable(test_coreboot test_coreboot.cpp)
target_include_directories(test_coreboot PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(test_coreboot PRIVATE teleling_app Qt6::Test)
add_test(NAME app-coreboot COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:test_coreboot>)
set_tests_properties(app-coreboot PROPERTIES
    ENVIRONMENT "TELELING_PRIVATE_BUS=1;QT_LOGGING_RULES=teleling.*.debug=false" TIMEOUT 60)

# Command tracking of CoreBackend (results, time limits, stop).
add_executable(test_corebackend test_corebackend.cpp)
target_link_libraries(test_corebackend PRIVATE teleling_backend Qt6::Test)
add_test(NAME app-corebackend COMMAND test_corebackend)
set_tests_properties(app-corebackend PROPERTIES TIMEOUT 60)

# One log stream: anonymisation, levels, file size limit.
add_executable(test_log test_log.cpp)
target_link_libraries(test_log PRIVATE teleling_log Qt6::Test)
add_test(NAME app-log COMMAND test_log)
set_tests_properties(app-log PROPERTIES TIMEOUT 60)

# What Services tells the core about the device, on a private session bus and without a system bus.
if(DBUS_RUN_SESSION)
    add_executable(test_services test_services.cpp)
    target_include_directories(test_services PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
    target_link_libraries(test_services PRIVATE teleling_app teleling_demo teleling_test_corebackend Qt6::Test Qt6::Widgets Qt6::DBus KF6::ConfigCore)
    add_test(NAME app-services COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:test_services>)
    set(_xdg ${CMAKE_CURRENT_BINARY_DIR}/xdg)
    configure_file(${PROJECT_SOURCE_DIR}/data/teleling.notifyrc ${_xdg}/data/knotifications6/teleling.notifyrc COPYONLY)
    set_tests_properties(app-services PROPERTIES TIMEOUT 60 ENVIRONMENT
        "TELELING_PRIVATE_BUS=1;DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent;QT_QPA_PLATFORM=offscreen;QT_LOGGING_RULES=teleling.*.debug=false;XDG_CONFIG_HOME=${_xdg}/config;XDG_DATA_HOME=${_xdg}/home;XDG_CACHE_HOME=${_xdg}/cache;XDG_DATA_DIRS=${_xdg}/data:/usr/local/share:/usr/share")

    # Push messages on a bus with a push service of the test.
    if(TARGET KUnifiedPush)
        add_executable(test_push test_push.cpp)
        target_include_directories(test_push PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
        target_link_libraries(test_push PRIVATE teleling_app teleling_test_corebackend Qt6::Test Qt6::DBus KF6::ConfigCore)
        add_test(NAME app-push COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:test_push>)
        set(_xdg_push ${CMAKE_CURRENT_BINARY_DIR}/xdg-push)
        file(MAKE_DIRECTORY ${_xdg_push})
        set_tests_properties(app-push PROPERTIES TIMEOUT 120 ENVIRONMENT
            "QT_LOGGING_RULES=teleling.*.info=false;XDG_CONFIG_HOME=${_xdg_push};XDG_DATA_HOME=${_xdg_push};XDG_CACHE_HOME=${_xdg_push}")
    endif()
endif()
