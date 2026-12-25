cmake_minimum_required(VERSION 3.25)

project(SAGE2 VERSION 0.1.0 LANGUAGES NONE)

option(SAGE2_BUILD_CORE "Build the M0.1 native core and ABI consumers" ON)
option(SAGE2_BUILD_SCRIPTING "Build the .NET 10 SDK and dual-mode script player" OFF)
option(SAGE2_BUILD_GRAPHICS "Build the Vulkan renderer and SDL3 player" OFF)
option(SAGE2_BUILD_EDITOR "Build the shared Qt6 Widgets SAGE Lab shell" OFF)
option(SAGE2_ENABLE_SANITIZERS "Instrument engine and native tests with ASan/UBSan" OFF)
option(SAGE2_ENABLE_TSAN "Instrument engine and native tests with ThreadSanitizer" OFF)

if(SAGE2_ENABLE_SANITIZERS AND SAGE2_ENABLE_TSAN)
    message(FATAL_ERROR "SAGE2_ENABLE_SANITIZERS and SAGE2_ENABLE_TSAN cannot be enabled together")
endif()
if(SAGE2_BUILD_EDITOR AND NOT SAGE2_BUILD_GRAPHICS)
    message(FATAL_ERROR "SAGE Lab requires SAGE2_BUILD_GRAPHICS")
endif()
if(SAGE2_BUILD_GRAPHICS AND NOT SAGE2_BUILD_CORE)
    message(FATAL_ERROR "Graphics requires SAGE2_BUILD_CORE")
endif()

if(SAGE2_BUILD_SCRIPTING AND (NOT SAGE2_BUILD_CORE OR SAGE2_ENABLE_SANITIZERS OR SAGE2_ENABLE_TSAN))
    message(FATAL_ERROR "M0.2 requires the native core; keep managed runtime and native sanitizer qualification in separate builds")
endif()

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

if(SAGE2_BUILD_CORE)
    enable_language(C)
    enable_language(CXX)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    find_package(Threads REQUIRED)
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles("#include <expected>
        int main() { std::expected<int, int> value{42}; return *value == 42 ? 0 : 1; }"
        SAGE2_HAS_STD_EXPECTED)
    if(NOT SAGE2_HAS_STD_EXPECTED)
        message(FATAL_ERROR "SAGE2 needs a C++23 compiler/STL providing std::expected")
    endif()
    # Consume only local, pinned source. No fetching or third-party build extras.
    set(ENTT_BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(ENTT_BUILD_TESTBED OFF CACHE BOOL "" FORCE)
    set(ENTT_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(ENTT_INSTALL OFF CACHE BOOL "" FORCE)
    set(ANKERL_ENABLE_MODULES OFF CACHE BOOL "" FORCE)
    set(ANKERL_ENABLE_EXAMPLE OFF CACHE BOOL "" FORCE)
    add_subdirectory(vendor/entt EXCLUDE_FROM_ALL)
    add_subdirectory(vendor/unordered_dense EXCLUDE_FROM_ALL)
    include(cmake/Sage2Sanitizers.cmake)
    include(cmake/Sage2BundleIcon.cmake)
    if(SAGE2_BUILD_GRAPHICS)
        include(cmake/Sage2Vulkan.cmake)
    endif()
    include(cmake/Sage2ReshadeFx.cmake)
    add_subdirectory(engine)
    add_subdirectory(editor/project)
    if(SAGE2_BUILD_SCRIPTING)
        include(cmake/Sage2Dotnet.cmake)
    endif()
    if(SAGE2_BUILD_SCRIPTING OR SAGE2_BUILD_GRAPHICS)
        add_subdirectory(runtime/player)
    endif()
    if(SAGE2_BUILD_EDITOR)
        add_subdirectory(editor/assetdb)
        add_subdirectory(editor/sagelab)
    endif()
    if(BUILD_TESTING)
        add_subdirectory(tests)
    endif()
else()
    message(STATUS "SAGE2 bootstrap checks only; SAGE2_BUILD_CORE=OFF")
endif()
