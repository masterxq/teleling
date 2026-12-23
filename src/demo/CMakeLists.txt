# SPDX-License-Identifier: AGPL-3.0-or-later
# Demo mode: Teleling without a Telegram account, isolated from the user's data (teleling --demo, UI preview, UI tests).
add_library(teleling_demo STATIC
    DemoSession.cpp DemoSession.h
    DemoPhoneBook.cpp DemoPhoneBook.h
)
target_link_libraries(teleling_demo PUBLIC teleling_common teleling_bridge teleling_app Qt6::Core Qt6::Gui
                      PRIVATE KF6::ConfigCore)
