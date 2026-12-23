# SPDX-License-Identifier: AGPL-3.0-or-later
# Logging: categories, the one message handler (format, anonymisation, file) and the bridge for Rust log lines.
add_library(teleling_log STATIC
    Log.cpp Log.h
    LogCategories.cpp LogCategories.h
)
target_include_directories(teleling_log PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(teleling_log PUBLIC Qt6::Core)
