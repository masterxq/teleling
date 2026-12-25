# SPDX-License-Identifier: GPL-3.0-or-later
find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_library(teleling_app STATIC
    Application.cpp Application.h
    PushStatus.cpp PushStatus.h
    Services.cpp Services.h
    UiSettings.cpp UiSettings.h
    CoreBoot.cpp CoreBoot.h
)
target_link_libraries(teleling_app PUBLIC teleling_common teleling_platform teleling_sync teleling_bridge teleling_models Qt6::Quick
                      PRIVATE KF6::WindowSystem KF6::ConfigCore KF6::I18n)
target_compile_definitions(teleling_app PRIVATE TRANSLATION_DOMAIN="teleling")

add_executable(teleling main.cpp)
target_compile_definitions(teleling PRIVATE TELELING_VERSION="${PROJECT_VERSION}" TRANSLATION_DOMAIN="teleling")
target_link_libraries(teleling PRIVATE
    teleling_app teleling_demo teleling_models teleling_qmlplugin
    Qt6::Widgets Qt6::Quick
    KF6::CoreAddons KF6::DBusAddons KF6::I18n KF6::I18nQml
)
install(TARGETS teleling ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
