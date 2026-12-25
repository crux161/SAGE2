if(SAGE2_BUILD_SCRIPTING)
add_executable(sage2_player main.cpp script_host.cpp)
target_compile_definitions(sage2_player PRIVATE SAGE2_WITH_SCRIPTING)
target_include_directories(sage2_player PRIVATE "${SAGE2_HOSTING_NATIVE}")
if(NOT WIN32)
    target_compile_definitions(sage2_player PRIVATE NETHOST_USE_AS_STATIC)
endif()
target_link_libraries(sage2_player PRIVATE SAGE2::Engine "${SAGE2_NETHOST}" ${CMAKE_DL_LIBS} Threads::Threads)
if(WIN32)
    add_custom_command(TARGET sage2_player POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:sage2_engine>" "${SAGE2_HOSTING_NATIVE}/nethost.dll"
        "$<TARGET_FILE_DIR:sage2_player>" VERBATIM)
endif()
if(MSVC)
    target_compile_options(sage2_player PRIVATE /W4 /WX)
else()
    target_compile_options(sage2_player PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_dependencies(sage2_player sage2_managed)
if(BUILD_TESTING)
    add_executable(abi_layout "${PROJECT_SOURCE_DIR}/tests/abi_layout.c")
    target_include_directories(abi_layout PRIVATE "${PROJECT_SOURCE_DIR}/include")
    if(NOT MSVC)
        target_compile_options(abi_layout PRIVATE -Wall -Wextra -Wpedantic -Werror -pedantic-errors)
    endif()
    add_test(NAME m02.abi-parity COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_abi_parity.py"
        --native "$<TARGET_FILE:abi_layout>" --dotnet "${SAGE2_DOTNET}"
        --managed "${SAGE2_MANAGED_DIR}/abi-probe/Sage2.AbiProbe.dll"
        --aot "${SAGE2_MANAGED_DIR}/abi-probe-aot/${SAGE2_AOT_PROBE_FILENAME}")
    add_test(NAME m02.native-aot COMMAND "${CMAKE_COMMAND}" -E env
        "DOTNET_ROOT=${PROJECT_BINARY_DIR}/no-dotnet-installed" "DOTNET_ROOT_ARM64=${PROJECT_BINARY_DIR}/no-dotnet-installed"
        "DOTNET_ROOT_X64=${PROJECT_BINARY_DIR}/no-dotnet-installed"
        "$<TARGET_FILE:sage2_player>" --aot "${SAGE2_MANAGED_DIR}/aot/${SAGE2_AOT_FILENAME}")
    add_test(NAME m02.coreclr-reload COMMAND sage2_player --coreclr "${SAGE2_DOTNET_ROOT}"
        "${SAGE2_MANAGED_DIR}/host/Sage2.Host.dll" "${SAGE2_MANAGED_DIR}/game-v1/Sage2.SampleGame.dll"
        "${SAGE2_MANAGED_DIR}/game-v2/Sage2.SampleGame.dll" "${SAGE2_MANAGED_DIR}/game-bad-abi/Sage2.SampleGame.dll")
    add_test(NAME m02.aot-artifact COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_aot_artifact.py"
        "${SAGE2_MANAGED_DIR}/aot/${SAGE2_AOT_FILENAME}")
    # A startup error has to end in a message, not in an abort.
    add_test(NAME m02.player-error COMMAND sage2_player --no-such-mode)
    set_tests_properties(m02.player-error PROPERTIES PASS_REGULAR_EXPRESSION "player: usage")
    set_tests_properties(m02.player-error m02.abi-parity m02.native-aot m02.coreclr-reload m02.aot-artifact
        PROPERTIES LABELS "m02" TIMEOUT 60)
endif()

else()
    add_executable(sage2_player window_main.cpp)
    target_link_libraries(sage2_player PRIVATE SAGE2::Engine Threads::Threads)
endif()

if(SAGE2_BUILD_GRAPHICS)
    target_sources(sage2_player PRIVATE window.cpp world_tour.cpp fx_self_test.cpp)
    target_link_libraries(sage2_player PRIVATE SDL3::SDL3-static Vulkan::Headers)
    if(APPLE)
        target_link_libraries(sage2_player PRIVATE "-framework CoreFoundation")
    endif()
    target_compile_definitions(sage2_player PRIVATE SAGE2_WITH_GRAPHICS SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}"
        SAGE2_FX_DIR="${PROJECT_SOURCE_DIR}/shaders/fx")
    set_target_properties(sage2_player PROPERTIES MACOSX_BUNDLE TRUE MACOSX_BUNDLE_GUI_IDENTIFIER org.sage2.player)
    sage2_bundle_icon(sage2_player "${PROJECT_SOURCE_DIR}/resources/icons/sage2.icns")
endif()

if(SAGE2_BUILD_GRAPHICS)
    add_custom_target(run-player COMMAND "${CMAKE_COMMAND}" -E env ${SAGE2_WINDOW_ENV} "$<TARGET_FILE:sage2_player>" --window DEPENDS sage2_player WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" USES_TERMINAL VERBATIM)
endif()
