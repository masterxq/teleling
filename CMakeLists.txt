# SPDX-License-Identifier: AGPL-3.0-or-later
cmake_minimum_required(VERSION 3.28)
project(teleling VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# Compiler cache, used when SCCACHE_DIR names a cache directory (debian/build.sh, local development): sccache for
# the C++ here and, through core/CMakeLists.txt, for Rust and the C of crates (cc-rs wraps itself in sccache when
# RUSTC_WRAPPER is sccache). Hits need the same absolute source path from build to build.
if(DEFINED ENV{SCCACHE_DIR})
    find_program(TELELING_SCCACHE sccache REQUIRED)
    set(CMAKE_CXX_COMPILER_LAUNCHER ${TELELING_SCCACHE})
    message(STATUS "Compiler cache: ${TELELING_SCCACHE}, directory $ENV{SCCACHE_DIR}")
endif()

find_package(ECM 6.0 REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(ECMQmlModule)

include(FeatureSummary)

option(BUILD_TESTING "Build tests" ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Quick Qml QuickControls2 DBus Network Svg Concurrent Multimedia)
if(BUILD_TESTING)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
endif()
find_package(KF6 6.10 REQUIRED COMPONENTS Kirigami Notifications StatusNotifierItem I18n CoreAddons DBusAddons
             Config WindowSystem)
# Phone book access (optional, read only).
find_package(KF6 6.10 COMPONENTS People)
set_package_properties(KF6People PROPERTIES TYPE RECOMMENDED PURPOSE "Names and photos from the phone book")
find_package(KF6KirigamiAddons 1.4 REQUIRED)
if(COMMAND qt_policy)
    # Extra qmldir files for QML subdirectories (components/, pages/).
    qt_policy(SET QTP0004 NEW)
endif()
# Runtime-only QML modules (not linked): org.kde.prison for QR codes, QtMultimedia for playing voice messages
# (recording links Qt6::Multimedia, see src/models).

# Common interface every C++ part links against (CoreBackend, shared helpers).
add_library(teleling_common INTERFACE)
target_include_directories(teleling_common INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(teleling_common INTERFACE Qt6::Core teleling_log)

# Extensions for the tuxling system: background runs from lull instead of wakeups of our own. Off: none of that is
# in the code and the program has no dependency on packages of tuxling.
option(TUXLING "Extensions for the tuxling system (lull)" OFF)
add_feature_info(Tuxling TUXLING "Background runs from lull")
if(TUXLING)
    find_package(LullClient REQUIRED)
endif()

find_package(Corrosion REQUIRED)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/core/CMakeLists.txt)
    add_subdirectory(core)
else()
    # Everything that does not use the Rust core directly (all but RustCore and the programs) builds without it.
    message(WARNING "core/CMakeLists.txt is missing: only the parts without the Rust core can be built")
    add_library(teleling_core INTERFACE)
endif()

add_subdirectory(src)
add_subdirectory(qml)
add_subdirectory(data)

if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
endif()

feature_summary(WHAT ALL INCLUDE_QUIET_PACKAGES FATAL_ON_MISSING_REQUIRED_PACKAGES)
