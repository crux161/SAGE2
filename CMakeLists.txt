cmake_minimum_required(VERSION 3.25)

# No engine targets exist in the bootstrap. Enable C and CXX in M0.1.
project(SAGE2 VERSION 0.0.0 LANGUAGES NONE)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
include(CTest)

add_custom_target(bootstrap-check
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/vendor.py" verify
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_bootstrap.py"
    COMMENT "Checking bootstrap provenance and pinned sources (not M0 tests)"
    VERBATIM)

if(BUILD_TESTING)
    add_test(NAME bootstrap.vendor-integrity
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/vendor.py" verify)
    add_test(NAME bootstrap.legacy-provenance
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_bootstrap.py")
    set_tests_properties(bootstrap.vendor-integrity bootstrap.legacy-provenance
        PROPERTIES LABELS "bootstrap")
endif()

message(STATUS "SAGE2 bootstrap only: M0 engine/player/editor targets are not implemented")
