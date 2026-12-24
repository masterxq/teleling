# SPDX-License-Identifier: AGPL-3.0-or-later
# Each track adds its tests in a subdirectory here.

# Tests that build pages or talk to a bus: add_test(NAME ... COMMAND ${TELELING_ON_TEST_BUS} $<TARGET_FILE:...>).
set(TELELING_ON_TEST_BUS /bin/sh ${CMAKE_CURRENT_SOURCE_DIR}/on-test-bus.sh)

file(GLOB _test_dirs LIST_DIRECTORIES true RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/*)
foreach(_d ${_test_dirs})
    if(IS_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/${_d} AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${_d}/CMakeLists.txt)
        add_subdirectory(${_d})
        list(APPEND _subdirs ${_d})
    endif()
endforeach()

# No test program reaches the user's session, also when started by hand. The probe is meant to (PowerDevil).
foreach(_d ${_subdirs})
    get_property(_targets DIRECTORY ${_d} PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_t ${_targets})
        get_target_property(_type ${_t} TYPE)
        if(_type STREQUAL "EXECUTABLE" AND NOT _t STREQUAL "probe_powerdevil")
            target_sources(${_t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/isolate.cpp)
        endif()
    endforeach()
    # on-test-bus.sh without a bus
    get_property(_tests DIRECTORY ${_d} PROPERTY TESTS)
    if(_tests)
        set_property(TEST ${_tests} DIRECTORY ${_d} PROPERTY SKIP_RETURN_CODE 77)
    endif()
endforeach()

# Tests load QML modules, Qt plugins and their libraries at run time from the same place as the build found the
# libraries it links, whatever the environment ctest runs in. With frameworks outside the system prefix (a local
# sysroot) these are the paths of the configure environment: without them a test takes the system's QML modules, of
# another version than the linked libraries, and the pages misbehave.
foreach(_var QML_IMPORT_PATH QT_PLUGIN_PATH LD_LIBRARY_PATH)
    if(DEFINED ENV{${_var}})
        list(APPEND _runtime_env "${_var}=set:$ENV{${_var}}")
    endif()
endforeach()
if(_runtime_env)
    foreach(_d ${_subdirs})
        get_property(_tests DIRECTORY ${_d} PROPERTY TESTS)
        if(_tests)
            set_property(TEST ${_tests} DIRECTORY ${_d} APPEND PROPERTY ENVIRONMENT_MODIFICATION ${_runtime_env})
        endif()
    endforeach()
endif()
