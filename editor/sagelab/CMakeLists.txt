# SPDX-License-Identifier: MPL-2.0
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
include("${PROJECT_SOURCE_DIR}/cmake/Sage2QtPolicy.cmake")
sage2_require_shared_qt()
add_library(sagelab_import STATIC process_plugin.cpp scene_import.cpp)
target_include_directories(sagelab_import PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(sagelab_import PUBLIC Qt6::Core)
add_executable(sagelab MACOSX_BUNDLE main.cpp theme.cpp icons.cpp widgets.cpp panels.cpp world_map.cpp world_panel.cpp fx_panel.cpp project_session.cpp)
target_link_libraries(sagelab PRIVATE sagelab_import)
set(SAGE2_SALTIMBOCCA_MANIFEST "${PROJECT_SOURCE_DIR}/../saltimbocca/bridge/plugin.json" CACHE FILEPATH "Local Saltimbocca process manifest")
target_compile_definitions(sagelab PRIVATE SAGE2_SALTIMBOCCA_MANIFEST="${SAGE2_SALTIMBOCCA_MANIFEST}")
target_link_libraries(sagelab PRIVATE SAGE2::Engine SAGE2::AssetDb SAGE2::Project Qt6::Core Qt6::Gui Qt6::Widgets Vulkan::Headers)
if(APPLE)
    target_link_libraries(sagelab PRIVATE "-framework CoreFoundation")
endif()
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
# The application's own icon: in the bundle for macOS, inside the program for its windows everywhere.
qt_add_resources(sagelab sagelab_icons PREFIX "/icons" BASE "${PROJECT_SOURCE_DIR}/resources/icons" FILES "${PROJECT_SOURCE_DIR}/resources/icons/sagelab.png")
sage2_bundle_icon(sagelab "${PROJECT_SOURCE_DIR}/resources/images/SAGE-Lab_Icon.icns")
if(NOT MSVC)
    target_compile_options(sagelab PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_compile_options(sagelab_import PRIVATE -Wall -Wextra -Wpedantic -Werror)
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

if(BUILD_TESTING AND SAGE2_BUILD_SCRIPTING)
    add_test(NAME lab.editor-project COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_project_editor.py"
        --source "${PROJECT_SOURCE_DIR}" --program "$<TARGET_FILE:sagelab>" --cli "$<TARGET_FILE:sage2_cli>"
        --sdk "${SAGE2_SDK_DIR}" --output "${PROJECT_BINARY_DIR}/captures/lab-project")
    set_tests_properties(lab.editor-project PROPERTIES LABELS lab ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 180 RUN_SERIAL TRUE)
endif()

add_custom_target(run-lab COMMAND "${CMAKE_COMMAND}" -E env ${SAGE2_WINDOW_ENV} "$<TARGET_FILE:sagelab>" DEPENDS sagelab WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" USES_TERMINAL VERBATIM)

if(BUILD_TESTING)
    add_executable(scene_import_test "${PROJECT_SOURCE_DIR}/tests/scene_import_test.cpp")
    target_link_libraries(scene_import_test PRIVATE sagelab_import SAGE2::Project SAGE2::Engine Qt6::Core)
    target_compile_definitions(scene_import_test PRIVATE
        SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}"
        SAGE2_TEST_PYTHON="${Python3_EXECUTABLE}")
    if(NOT MSVC)
        target_compile_options(scene_import_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME dcc.scene-import COMMAND scene_import_test)
    set_tests_properties(dcc.scene-import PROPERTIES LABELS dcc ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
    add_test(NAME dcc.material-visibility COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_import_materials.py"
        --program "$<TARGET_FILE:sagelab>" --output "${PROJECT_BINARY_DIR}/captures/material-visibility")
    set_tests_properties(dcc.material-visibility PROPERTIES LABELS dcc ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 180 RUN_SERIAL TRUE)
    find_program(SAGE2_TEST_BLENDER NAMES blender Blender HINTS "/Applications/Blender.app/Contents/MacOS")
    if(SAGE2_TEST_BLENDER AND EXISTS "${SAGE2_SALTIMBOCCA_MANIFEST}")
        add_test(NAME dcc.blend-editor COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_blend_import.py"
            --program "$<TARGET_FILE:sagelab>" --blender "${SAGE2_TEST_BLENDER}"
            --source "${PROJECT_SOURCE_DIR}" --manifest "${SAGE2_SALTIMBOCCA_MANIFEST}"
            --output "${PROJECT_BINARY_DIR}/captures/blend-import")
        set_tests_properties(dcc.blend-editor PROPERTIES LABELS dcc ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 240 RUN_SERIAL TRUE)
    endif()
endif()
