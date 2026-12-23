# SPDX-License-Identifier: AGPL-3.0-or-later
# Links the Rust core into a C++ program and checks start, query, command and shutdown without network.
add_executable(teleling_core_ffi_test ffi_test.cpp)
target_link_libraries(teleling_core_ffi_test PRIVATE teleling_core)
add_test(NAME teleling_core_ffi COMMAND teleling_core_ffi_test ${CMAKE_CURRENT_BINARY_DIR}/ffi-test-data)
