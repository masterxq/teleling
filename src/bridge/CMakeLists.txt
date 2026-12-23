# SPDX-License-Identifier: AGPL-3.0-or-later
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)

# The core interface alone (command tracking, logging): what platform services and models need.
add_library(teleling_backend STATIC CoreBackend.cpp CoreBackend.h)
target_link_libraries(teleling_backend PUBLIC teleling_common Qt6::Core)

add_library(teleling_bridge STATIC
    DatabaseKey.cpp DatabaseKey.h
    RustCore.cpp RustCore.h
)
target_link_libraries(teleling_bridge PUBLIC teleling_common teleling_backend teleling_core Qt6::Core
                      PRIVATE Qt6::DBus PkgConfig::LIBSECRET KF6::I18n)
target_compile_definitions(teleling_bridge PRIVATE TRANSLATION_DOMAIN="teleling")
