# SPDX-License-Identifier: AGPL-3.0-or-later
# Rust core. Provides the C++ target `teleling_core`:
#   #include "teleling_core/lib.h"      (generated cxx bridge, namespace teleling::ffi)
#   #include "teleling/event_sink.h"    (abstract EventSink to implement in C++)
# Cargo builds into the CMake build directory (Corrosion chooses the target dir). TDLib (libtdjson) is loaded at run
# time and not needed for the build.

corrosion_import_crate(MANIFEST_PATH ${CMAKE_CURRENT_SOURCE_DIR}/Cargo.toml CRATES teleling-ffi LOCKED)

# api_id and api_hash of the program; keep the configure-time values for builds started from an IDE.
foreach(_teleling_var TELELING_API_ID TELELING_API_HASH)
    if(DEFINED ENV{${_teleling_var}})
        corrosion_set_env_vars(teleling_ffi "${_teleling_var}=$ENV{${_teleling_var}}")
    endif()
endforeach()
# Compiler cache (top-level CMakeLists.txt), likewise kept for builds started without the environment.
if(TELELING_SCCACHE)
    corrosion_set_env_vars(teleling_ffi "RUSTC_WRAPPER=${TELELING_SCCACHE}" "SCCACHE_DIR=$ENV{SCCACHE_DIR}")
endif()

corrosion_add_cxxbridge(teleling_core CRATE teleling_ffi FILES lib.rs)
target_include_directories(teleling_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/teleling-ffi/include)
target_compile_features(teleling_core PUBLIC cxx_std_17)
# The bridge reports errors as C++ exceptions (rust::Error); KDECompilerSettings disables them by default.
# Code calling teleling_core_start() needs them as well.
if(COMMAND kde_target_enable_exceptions)
    kde_target_enable_exceptions(teleling_core PUBLIC)
else()
    target_compile_options(teleling_core PUBLIC -fexceptions)
endif()
find_package(Threads REQUIRED)
target_link_libraries(teleling_core PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)

if(BUILD_TESTING)
    add_subdirectory(ffi-test)
endif()
