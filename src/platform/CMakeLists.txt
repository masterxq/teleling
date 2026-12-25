# SPDX-License-Identifier: GPL-3.0-or-later
# Platform services: network, sleep/wakeup, power, notifications, tray, address book, settings.
add_library(teleling_platform STATIC
    AddressBook.cpp AddressBook.h
    ContactDirectory.cpp ContactDirectory.h
    ClockJumpDetector.cpp ClockJumpDetector.h
    LauncherBadge.cpp LauncherBadge.h
    MessageText.cpp MessageText.h
    NetworkMonitor.cpp NetworkMonitor.h
    Notifier.cpp Notifier.h
    PhoneNumbers.cpp PhoneNumbers.h
    PowerState.cpp PowerState.h
    PushReceiver.cpp PushReceiver.h
    Settings.cpp Settings.h
    SleepMonitor.cpp SleepMonitor.h
    TrayIndicator.cpp TrayIndicator.h
    WakeupScheduler.cpp WakeupScheduler.h
)
target_compile_definitions(teleling_platform PRIVATE TRANSLATION_DOMAIN="teleling")
target_link_libraries(teleling_platform
    PUBLIC
        teleling_common
        teleling_sync
        teleling_backend
        KF6::I18n
        Qt6::Core
        Qt6::DBus
        Qt6::Gui
        KF6::ConfigCore
    PRIVATE
        Qt6::Network
        KF6::Notifications
        KF6::StatusNotifierItem
)
if(TARGET KF6::People)
    target_link_libraries(teleling_platform PRIVATE KF6::People KF6::PeopleBackend)
    target_compile_definitions(teleling_platform PRIVATE TELELING_HAVE_KPEOPLE=1)
else()
    target_compile_definitions(teleling_platform PRIVATE TELELING_HAVE_KPEOPLE=0)
endif()
if(TARGET KUnifiedPush)
    target_link_libraries(teleling_platform PRIVATE KUnifiedPush)
    target_compile_definitions(teleling_platform PRIVATE TELELING_HAVE_KUNIFIEDPUSH=1)
else()
    target_compile_definitions(teleling_platform PRIVATE TELELING_HAVE_KUNIFIEDPUSH=0)
endif()
if(TUXLING)
    target_sources(teleling_platform PRIVATE LullRuns.cpp LullRuns.h)
    target_link_libraries(teleling_platform PUBLIC Lull::Client)
    target_compile_definitions(teleling_platform PUBLIC TUXLING)
endif()
