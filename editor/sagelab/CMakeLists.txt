# SPDX-License-Identifier: MPL-2.0
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
include("${PROJECT_SOURCE_DIR}/cmake/Sage2QtPolicy.cmake")
sage2_require_shared_qt()
add_executable(sagelab MACOSX_BUNDLE main.cpp theme.cpp icons.cpp widgets.cpp panels.cpp)
target_link_libraries(sagelab PRIVATE SAGE2::Engine SAGE2::AssetDb Qt6::Core Qt6::Gui Qt6::Widgets Vulkan::Headers)
target_compile_definitions(sagelab PRIVATE
    SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}"
    SAGE2_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)
if(SAGE2_BUILD_SCRIPTING)
    target_sources(sagelab PRIVATE "${PROJECT_SOURCE_DIR}/runtime/player/script_host.cpp")
    target_include_directories(sagelab PRIVATE "${SAGE2_HOSTING_NATIVE}")
    if(NOT WIN32)
        target_compile_definitions(sagelab PRIVATE NETHOST_USE_AS_STATIC)
    endif()
    target_link_libraries(sagelab PRIVATE "${SAGE2_NETHOST}" ${CMAKE_DL_LIBS} Threads::Threads)
    target_compile_definitions(sagelab PRIVATE
        SAGE2_WITH_SCRIPTING
        SAGE2_DOTNET_ROOT="${SAGE2_DOTNET_ROOT}"
        SAGE2_MANAGED_DIR="${SAGE2_MANAGED_DIR}"
    )
    add_dependencies(sagelab sage2_managed)
endif()
set_target_properties(sagelab PROPERTIES MACOSX_BUNDLE_GUI_IDENTIFIER org.sage2.lab MACOSX_BUNDLE_BUNDLE_NAME "SAGE Lab")
if(NOT MSVC)
    target_compile_options(sagelab PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
if(BUILD_TESTING)
    add_test(NAME m03.qt-window COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_window.py"
        --program "$<TARGET_FILE:sagelab>" --kind qt --output "${PROJECT_BINARY_DIR}/captures/qt")
    set_tests_properties(m03.qt-window PROPERTIES LABELS m03 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60 RUN_SERIAL TRUE)
    add_test(NAME m03.qt-policy COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_qt_policy.py"
        --source "${PROJECT_SOURCE_DIR}" --build "${PROJECT_BINARY_DIR}" --program "$<TARGET_FILE:sagelab>")
    set_tests_properties(m03.qt-policy PROPERTIES LABELS m03 TIMEOUT 30)
    add_test(NAME m1.lookdev-qt COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_lookdev.py"
        --program "$<TARGET_FILE:sagelab>" --kind qt --source "${PROJECT_SOURCE_DIR}" --output "${PROJECT_BINARY_DIR}/captures/m1-qt")
    set_tests_properties(m1.lookdev-qt PROPERTIES LABELS m1 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 90 RUN_SERIAL TRUE)
endif()

add_custom_target(run-lab COMMAND "${CMAKE_COMMAND}" -E env ${SAGE2_WINDOW_ENV} "$<TARGET_FILE:sagelab>" DEPENDS sagelab WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" USES_TERMINAL VERBATIM)
