# SPDX-License-Identifier: MPL-2.0
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
include("${PROJECT_SOURCE_DIR}/cmake/Sage2QtPolicy.cmake")
sage2_require_shared_qt()
get_target_property(lab_qt_include_dirs Qt6::Widgets INTERFACE_INCLUDE_DIRECTORIES)
sage2_reject_qscintilla(${lab_qt_include_dirs})
include(code/Scintilla.cmake)
add_library(sagelab_import STATIC process_plugin.cpp scene_import.cpp)
target_include_directories(sagelab_import PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(sagelab_import PUBLIC Qt6::Core)
# Tools in processes of their own. The transport is also used by the debugger client.
add_library(sagelab_rpc STATIC rpc/json_rpc.cpp)
target_include_directories(sagelab_rpc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/rpc")
target_link_libraries(sagelab_rpc PUBLIC Qt6::Core)
add_library(sagelab_lsp STATIC lsp/lsp_client.cpp)
target_include_directories(sagelab_lsp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/lsp")
target_link_libraries(sagelab_lsp PUBLIC sagelab_rpc)
set(SAGE2_LSP_ROOT "${PROJECT_SOURCE_DIR}/.cache/lsp" CACHE PATH "Language server installed by tools/install_lsp.py")
add_library(sagelab_startup OBJECT startup.cpp)
target_link_libraries(sagelab_startup PUBLIC Qt6::Widgets)
target_include_directories(sagelab_startup PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(sagelab_startup PRIVATE SAGELAB_VERSION="${PROJECT_VERSION}")
qt_add_resources(sagelab_startup splash PREFIX "/startup" BASE "${PROJECT_SOURCE_DIR}/resources/images"
    FILES "${PROJECT_SOURCE_DIR}/resources/images/SAGE-Lab-Splash.png")
set(lab_vendor "${PROJECT_SOURCE_DIR}/vendor")
qt_add_resources(sagelab_startup lab_fonts PREFIX "/lab-fonts" BASE "${lab_vendor}" FILES
    "${lab_vendor}/Inter/docs/font-files/InterVariable.ttf" "${lab_vendor}/Inter/LICENSE.txt"
    "${lab_vendor}/NotoSansJP/NotoSansJP-VF.otf" "${lab_vendor}/NotoSansJP/LICENSE"
    "${lab_vendor}/MapleMono/MapleMono-Regular.ttf" "${lab_vendor}/MapleMono/LICENSE.txt"
    "${lab_vendor}/Newsreader/Newsreader.ttf" "${lab_vendor}/Newsreader/OFL.txt"
    "${lab_vendor}/Gruppo/Gruppo-Regular.ttf" "${lab_vendor}/Gruppo/OFL.txt"
    "${lab_vendor}/Lucide/font/lucide.ttf" "${lab_vendor}/Lucide/LICENSE"
    "${lab_vendor}/scintilla/License.txt" "${lab_vendor}/lexilla/License.txt")
add_executable(sagelab MACOSX_BUNDLE main.cpp theme.cpp icons.cpp widgets.cpp panels.cpp world_map.cpp world_panel.cpp fx_panel.cpp project_session.cpp code/code_panel.cpp code/source_editor.cpp)
target_link_libraries(sagelab PRIVATE sagelab_import sagelab_startup sagelab_lsp sagelab_scintilla)
set(SAGE2_SALTIMBOCCA_MANIFEST "${PROJECT_SOURCE_DIR}/../saltimbocca/bridge/plugin.json" CACHE FILEPATH "Local Saltimbocca process manifest")
target_compile_definitions(sagelab PRIVATE SAGE2_SALTIMBOCCA_MANIFEST="${SAGE2_SALTIMBOCCA_MANIFEST}")
target_link_libraries(sagelab PRIVATE SAGE2::Engine SAGE2::AssetDb SAGE2::Project Qt6::Core Qt6::Gui Qt6::Widgets Vulkan::Headers)
if(APPLE)
    target_link_libraries(sagelab PRIVATE "-framework CoreFoundation")
endif()
target_compile_definitions(sagelab PRIVATE
    SAGELAB_LSP_MANIFEST="${SAGE2_LSP_ROOT}/server.json"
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
    target_compile_options(sagelab_startup PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_compile_options(sagelab_import PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_compile_options(sagelab_rpc PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_compile_options(sagelab_lsp PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
if(BUILD_TESTING)
    add_executable(sagelab_startup_test "${PROJECT_SOURCE_DIR}/tests/sagelab_startup_test.cpp" theme.cpp)
    target_link_libraries(sagelab_startup_test PRIVATE sagelab_startup)
    add_test(NAME lab.startup COMMAND sagelab_startup_test "${PROJECT_BINARY_DIR}/captures/startup")
    set_tests_properties(lab.startup PROPERTIES LABELS lab ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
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
    add_executable(sagelab_code_test "${PROJECT_SOURCE_DIR}/tests/sagelab_code_test.cpp"
        code/code_panel.cpp code/source_editor.cpp project_session.cpp theme.cpp icons.cpp)
    target_link_libraries(sagelab_code_test PRIVATE sagelab_startup sagelab_lsp sagelab_scintilla SAGE2::Project)
    add_test(NAME lab.code-widgets COMMAND sagelab_code_test "$<TARGET_FILE:sage2_cli>" "${SAGE2_SDK_DIR}")
    set_tests_properties(lab.code-widgets PROPERTIES LABELS lab ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
    add_test(NAME lab.editor-project COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_project_editor.py"
        --source "${PROJECT_SOURCE_DIR}" --program "$<TARGET_FILE:sagelab>" --cli "$<TARGET_FILE:sage2_cli>"
        --sdk "${SAGE2_SDK_DIR}" --output "${PROJECT_BINARY_DIR}/captures/lab-project")
    set_tests_properties(lab.editor-project PROPERTIES LABELS lab ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 180 RUN_SERIAL TRUE)
endif()

add_custom_target(run-lab COMMAND "${CMAKE_COMMAND}" -E env ${SAGE2_WINDOW_ENV} "$<TARGET_FILE:sagelab>" DEPENDS sagelab WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" USES_TERMINAL VERBATIM)

if(BUILD_TESTING)
    add_executable(json_rpc_test "${PROJECT_SOURCE_DIR}/tests/json_rpc_test.cpp")
    target_link_libraries(json_rpc_test PRIVATE sagelab_rpc)
    target_compile_definitions(json_rpc_test PRIVATE SAGE2_TEST_PYTHON="${Python3_EXECUTABLE}")
    add_test(NAME lab.json-rpc COMMAND json_rpc_test)
    set_tests_properties(lab.json-rpc PROPERTIES LABELS lab TIMEOUT 60)
    add_executable(lsp_client_test "${PROJECT_SOURCE_DIR}/tests/lsp_client_test.cpp")
    target_link_libraries(lsp_client_test PRIVATE sagelab_lsp)
    target_compile_definitions(lsp_client_test PRIVATE SAGE2_TEST_PYTHON="${Python3_EXECUTABLE}")
    add_test(NAME lab.lsp-client COMMAND lsp_client_test)
    set_tests_properties(lab.lsp-client PROPERTIES LABELS lab TIMEOUT 60)
    add_executable(language_server_test "${PROJECT_SOURCE_DIR}/tests/language_server_test.cpp")
    target_link_libraries(language_server_test PRIVATE sagelab_lsp SAGE2::Project)
    # The LAB.3 exit check, with the real server.
    if(TARGET sage2_sdk AND EXISTS "${SAGE2_LSP_ROOT}/server.json")
        add_test(NAME lab.language-server COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_language_server.py"
            --program "$<TARGET_FILE:language_server_test>" --server "${SAGE2_LSP_ROOT}/server.json" --cli "$<TARGET_FILE:sage2_cli>"
            --sdk "${SAGE2_SDK_DIR}" --dotnet-root "${SAGE2_DOTNET_ROOT}" --cache "${PROJECT_SOURCE_DIR}/.cache/nuget/packages")
        set_tests_properties(lab.language-server PROPERTIES LABELS lab TIMEOUT 180)
        add_test(NAME lab.editor-code COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_project_editor.py"
            --code --source "${PROJECT_SOURCE_DIR}" --program "$<TARGET_FILE:sagelab>" --cli "$<TARGET_FILE:sage2_cli>"
            --sdk "${SAGE2_SDK_DIR}" --output "${PROJECT_BINARY_DIR}/captures/lab-code")
        set_tests_properties(lab.editor-code PROPERTIES LABELS lab ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 180 RUN_SERIAL TRUE)
    else()
        message(STATUS "lab.language-server is not registered: it needs managed code and tools/install_lsp.py")
    endif()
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
