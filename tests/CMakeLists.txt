function(sage2_test target source)
    add_executable(${target} "${source}")
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    sage2_sanitize(${target})
    add_test(NAME m01.${target} COMMAND ${target})
    set_tests_properties(m01.${target} PROPERTIES LABELS "m01" TIMEOUT 30)
endfunction()

sage2_test(assets_test assets_test.cpp)
sage2_test(scene_test scene_test.cpp)
foreach(target assets_test scene_test)
    target_compile_definitions(${target} PRIVATE ENTT_USE_ATOMIC)
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
    target_link_libraries(${target} PRIVATE EnTT::EnTT unordered_dense::unordered_dense Threads::Threads)
endforeach()

sage2_test(abi_c_test abi_c_test.c)
sage2_test(abi_cpp_test abi_cpp_test.cpp)
foreach(target abi_c_test abi_cpp_test)
    target_link_libraries(${target} PRIVATE SAGE2::Engine Threads::Threads)
endforeach()
if(NOT MSVC)
    target_compile_options(abi_c_test PRIVATE -pedantic-errors)
endif()
# The clock that both hosts use for Play; needs no engine.
sage2_test(fixed_step_test fixed_step_test.cpp)
# Keep the DLL beside its consumers on Windows; no PATH changes are needed.
if(WIN32)
    foreach(target abi_c_test abi_cpp_test)
        add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:sage2_engine>" "$<TARGET_FILE_DIR:${target}>" VERBATIM)
    endforeach()
endif()
add_test(NAME m01.build-policy
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m01_build.py"
        --build "${PROJECT_BINARY_DIR}" --library "$<TARGET_FILE:sage2_engine>")
set_tests_properties(m01.build-policy PROPERTIES LABELS "m01" TIMEOUT 30)

if(SAGE2_BUILD_GRAPHICS)
    add_executable(graphics_abi_test graphics_abi_test.c)
    target_link_libraries(graphics_abi_test PRIVATE SAGE2::Engine ${CMAKE_DL_LIBS})
    target_compile_definitions(graphics_abi_test PRIVATE SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    if(NOT MSVC)
        target_compile_options(graphics_abi_test PRIVATE -Wall -Wextra -Wpedantic -Werror -pedantic-errors)
    endif()
    add_test(NAME m03.capabilities-c11 COMMAND graphics_abi_test)
    foreach(stage vertex fragment)
        add_test(NAME m03.shader-${stage} COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/triangle.${stage}.spv")
        set_tests_properties(m03.shader-${stage} PROPERTIES LABELS m03)
    endforeach()
    add_test(NAME m03.sdl-window COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_window.py"
        --program "$<TARGET_FILE:sage2_player>" --kind sdl --output "${PROJECT_BINARY_DIR}/captures/sdl")
    set_tests_properties(m03.capabilities-c11 m03.sdl-window PROPERTIES LABELS m03 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
    set_tests_properties(m03.sdl-window PROPERTIES RUN_SERIAL TRUE)

    # M1 Look-Dev unit, shader, and live path-tracing showcase tests
    add_executable(bvh_test bvh_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/bvh.cpp")
    target_include_directories(bvh_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
    if(NOT MSVC)
        target_compile_options(bvh_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME m1.bvh-math COMMAND bvh_test)
    set_tests_properties(m1.bvh-math PROPERTIES LABELS m1 TIMEOUT 30)

    add_executable(pass_scheduler_test pass_scheduler_test.cpp)
    target_include_directories(pass_scheduler_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
    target_link_libraries(pass_scheduler_test PRIVATE Vulkan::Headers)
    if(NOT MSVC)
        target_compile_options(pass_scheduler_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME m1.pass-scheduler COMMAND pass_scheduler_test)
    set_tests_properties(m1.pass-scheduler PROPERTIES LABELS m1 TIMEOUT 30)

    if(SAGE2_SLANGC)
        add_test(NAME m1.shader-pathtrace COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/pathtrace.compute.spv")
        add_test(NAME m1.shader-postprocess COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/postprocess.compute.spv")
        add_test(NAME m1.shader-present-vertex COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/present.vertex.spv")
        add_test(NAME m1.shader-present-fragment COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/present.fragment.spv")
        add_test(NAME m4.shader-atmo-transmittance COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/atmosphere_transmittance.compute.spv")
        add_test(NAME m4.shader-atmo-sky COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/atmosphere_sky.compute.spv")
        add_test(NAME m4.shader-atmo-aerial COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/atmosphere_aerial.compute.spv")
        add_test(NAME m4.shader-overlay-sdf-vert COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/overlay_sdf.vertex.spv")
        add_test(NAME m4.shader-overlay-sdf-frag COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/overlay_sdf.fragment.spv")
        add_test(NAME m4.shader-overlay-text-vert COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/overlay_text.vertex.spv")
        add_test(NAME m4.shader-overlay-text-frag COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/overlay_text.fragment.spv")
        add_test(NAME m6.shader-visbuf-clear COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_clear.compute.spv")
        add_test(NAME m6.shader-visbuf-cull1 COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_cull_pass1.compute.spv")
        add_test(NAME m6.shader-visbuf-prep2 COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_prep_pass2.compute.spv")
        add_test(NAME m6.shader-visbuf-cull2 COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_cull_pass2.compute.spv")
        add_test(NAME m6.shader-visbuf-hw-vert COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_hw.vertex.spv")
        add_test(NAME m6.shader-visbuf-hw-frag COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_hw.fragment.spv")
        add_test(NAME m6.shader-visbuf-sw-raster COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_sw_raster.compute.spv")
        add_test(NAME m6.shader-visbuf-hiz COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_hiz.compute.spv")
        add_test(NAME m6.shader-visbuf-shade COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_shade.compute.spv")
        add_test(NAME m7.shader-lighting-gbuffer COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_gbuffer.compute.spv")
        add_test(NAME m7.shader-lighting-eval COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_eval.compute.spv")
        add_test(NAME m7.shader-lighting-svgf-temporal COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_svgf_temporal.compute.spv")
        add_test(NAME m7.shader-lighting-svgf-atrous COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_svgf_atrous.compute.spv")
        add_test(NAME m7.shader-lighting-taa COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_taa.compute.spv")
        set_tests_properties(m1.shader-pathtrace m1.shader-postprocess m1.shader-present-vertex m1.shader-present-fragment PROPERTIES LABELS m1)
        set_tests_properties(m4.shader-atmo-transmittance m4.shader-atmo-sky m4.shader-atmo-aerial
                             m4.shader-overlay-sdf-vert m4.shader-overlay-sdf-frag
                             m4.shader-overlay-text-vert m4.shader-overlay-text-frag PROPERTIES LABELS m4)
        set_tests_properties(m6.shader-visbuf-clear m6.shader-visbuf-cull1 m6.shader-visbuf-prep2
                             m6.shader-visbuf-cull2 m6.shader-visbuf-hw-vert m6.shader-visbuf-hw-frag
                             m6.shader-visbuf-sw-raster m6.shader-visbuf-hiz m6.shader-visbuf-shade PROPERTIES LABELS m6)
        set_tests_properties(m7.shader-lighting-gbuffer m7.shader-lighting-eval m7.shader-lighting-svgf-temporal
                             m7.shader-lighting-svgf-atrous m7.shader-lighting-taa PROPERTIES LABELS m7)
        foreach(spv IN LISTS SAGE2_WORLD_SPV)
            get_filename_component(name "${spv}" NAME_WLE)
            string(REPLACE "_" "-" name "${name}")
            string(REPLACE "." "-" name "${name}")
            add_test(NAME m8.shader-${name} COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${spv}")
            set_tests_properties(m8.shader-${name} PROPERTIES LABELS m8)
        endforeach()
    endif()
    add_test(NAME m1.lookdev-sdl COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_lookdev.py"
        --program "$<TARGET_FILE:sage2_player>" --kind sdl --source "${PROJECT_SOURCE_DIR}" --output "${PROJECT_BINARY_DIR}/captures/m1-sdl")
    set_tests_properties(m1.lookdev-sdl PROPERTIES LABELS m1 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 90 RUN_SERIAL TRUE)
endif()

add_executable(atmosphere_test atmosphere_test.cpp)
target_include_directories(atmosphere_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(atmosphere_test PRIVATE SAGE2::Engine Threads::Threads)
if(MSVC)
    target_compile_options(atmosphere_test PRIVATE /W4 /WX)
else()
    target_compile_options(atmosphere_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(atmosphere_test)
add_test(NAME m4.atmosphere-math COMMAND atmosphere_test)
set_tests_properties(m4.atmosphere-math PROPERTIES LABELS m4 TIMEOUT 30)

add_executable(spline_test spline_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/bvh.cpp")
target_include_directories(spline_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(spline_test PRIVATE SAGE2::Engine Threads::Threads)
if(MSVC)
    target_compile_options(spline_test PRIVATE /W4 /WX)
else()
    target_compile_options(spline_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(spline_test)
add_test(NAME m4.spline-rmf COMMAND spline_test)
set_tests_properties(m4.spline-rmf PROPERTIES LABELS m4 TIMEOUT 30)

add_executable(overlay_text_test overlay_text_test.cpp)
target_include_directories(overlay_text_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(overlay_text_test PRIVATE SAGE2::Engine unordered_dense::unordered_dense Threads::Threads)
target_compile_definitions(overlay_text_test PRIVATE SAGE2_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(MSVC)
    target_compile_options(overlay_text_test PRIVATE /W4 /WX)
else()
    target_compile_options(overlay_text_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(overlay_text_test)
add_test(NAME m4.overlay-text COMMAND overlay_text_test)
set_tests_properties(m4.overlay-text PROPERTIES LABELS m4 TIMEOUT 30)

# M2 Gameplay, Physics, AssetDB/Cooker, Roslyn SourceGen, and Authoring Loop tests
add_executable(physics_test physics_test.cpp)
target_link_libraries(physics_test PRIVATE SAGE2::Engine Threads::Threads)
if(MSVC)
    target_compile_options(physics_test PRIVATE /W4 /WX)
else()
    target_compile_options(physics_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(physics_test)
add_test(NAME m2.physics-jolt COMMAND physics_test)
set_tests_properties(m2.physics-jolt PROPERTIES LABELS m2 TIMEOUT 30)

if(SAGE2_BUILD_EDITOR)
    add_executable(assetdb_test assetdb_test.cpp)
    target_link_libraries(assetdb_test PRIVATE SAGE2::AssetDb SAGE2::Engine Threads::Threads)
    if(MSVC)
        target_compile_options(assetdb_test PRIVATE /W4 /WX)
    else()
        target_compile_options(assetdb_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME m2.assetdb-cooker COMMAND assetdb_test)
    set_tests_properties(m2.assetdb-cooker PROPERTIES LABELS m2 TIMEOUT 30)
endif()

if(SAGE2_BUILD_SCRIPTING)
    add_test(NAME m2.sourcegen-diagnostics
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_sourcegen.py"
            --dotnet "${SAGE2_DOTNET}" --source "${PROJECT_SOURCE_DIR}")
    set_tests_properties(m2.sourcegen-diagnostics PROPERTIES LABELS m2 TIMEOUT 60)
endif()

if(SAGE2_BUILD_SCRIPTING AND SAGE2_BUILD_EDITOR)
    add_test(NAME m2.player-policy
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m2_player.py"
            --player "$<TARGET_FILE:sage2_player>"
            --cooker "$<TARGET_FILE:sage2_cooker>"
            --source "${PROJECT_SOURCE_DIR}"
            --dotnet-root "${SAGE2_DOTNET_ROOT}"
            --host-dll "${SAGE2_MANAGED_DIR}/host/Sage2.Host.dll"
            --game-v1 "${SAGE2_MANAGED_DIR}/game-v1/Sage2.SampleGame.dll"
            --game-v2 "${SAGE2_MANAGED_DIR}/game-v2/Sage2.SampleGame.dll"
            --aot-lib "${SAGE2_MANAGED_DIR}/aot/${SAGE2_AOT_FILENAME}")
    set_tests_properties(m2.player-policy PROPERTIES LABELS m2 TIMEOUT 60)

    add_test(NAME m2.editor-loop
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m2_editor.py"
            --program "$<TARGET_FILE:sagelab>"
            --output "${PROJECT_BINARY_DIR}/captures/m2-qt")
    set_tests_properties(m2.editor-loop PROPERTIES LABELS m2 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

# M3 Viewport Picking, 3D Gizmo, Selection Outline & Playable Native AOT Runtime tests
if(SAGE2_BUILD_GRAPHICS)
    add_executable(viewport_test viewport_test.cpp)
    target_link_libraries(viewport_test PRIVATE SAGE2::Engine ${CMAKE_DL_LIBS} Threads::Threads)
    target_compile_definitions(viewport_test PRIVATE SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    if(MSVC)
        target_compile_options(viewport_test PRIVATE /W4 /WX)
    else()
        target_compile_options(viewport_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME m3.picking-gizmo COMMAND viewport_test)
    set_tests_properties(m3.picking-gizmo PROPERTIES LABELS m3 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 30)
endif()

if(SAGE2_BUILD_GRAPHICS AND SAGE2_BUILD_EDITOR)
    add_test(NAME m3.editor-gizmo
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m3_editor.py"
            --program "$<TARGET_FILE:sagelab>"
            --output "${PROJECT_BINARY_DIR}/captures/m3-qt")
    set_tests_properties(m3.editor-gizmo PROPERTIES LABELS m3 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

if(SAGE2_BUILD_GRAPHICS AND SAGE2_BUILD_SCRIPTING AND SAGE2_BUILD_EDITOR)
    add_test(NAME m3.player-playable
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m3_player.py"
            --player "$<TARGET_FILE:sage2_player>"
            --cooker "$<TARGET_FILE:sage2_cooker>"
            --aot-lib "${SAGE2_MANAGED_DIR}/aot/${SAGE2_AOT_FILENAME}"
            --source "${PROJECT_SOURCE_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m3-sdl")
    set_tests_properties(m3.player-playable PROPERTIES LABELS m3 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
    # MarbleCourse at three frame rates: Play must keep to real time at each.
    add_test(NAME m3.player-play-speed COMMAND sage2_player --play-clock-test
        --aot-lib "${SAGE2_MANAGED_DIR}/aot/${SAGE2_AOT_FILENAME}")
    set_tests_properties(m3.player-play-speed PROPERTIES LABELS m3 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60 RUN_SERIAL TRUE)
endif()

# M4 Live GPU Atmosphere, RMF Spline Geometry & GPU Vector HUD Showcase tests
if(SAGE2_BUILD_GRAPHICS)
    add_test(NAME m4.player-showcase
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m4_player.py"
            --player "$<TARGET_FILE:sage2_player>"
            --source "${PROJECT_SOURCE_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m4-sdl")
    set_tests_properties(m4.player-showcase PROPERTIES LABELS m4 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

if(SAGE2_BUILD_GRAPHICS AND SAGE2_BUILD_EDITOR)
    add_test(NAME m4.editor-showcase
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m4_editor.py"
            --program "$<TARGET_FILE:sagelab>"
            --source "${PROJECT_SOURCE_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m4-qt")
    set_tests_properties(m4.editor-showcase PROPERTIES LABELS m4 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

# M5 Engine Scale, Work-Stealing Jobs, Production Render Graph, GPU Infra & Telemetry ABI tests
add_executable(jobs_test jobs_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/core/jobs.cpp")
target_compile_definitions(jobs_test PRIVATE ENTT_USE_ATOMIC)
target_include_directories(jobs_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(jobs_test PRIVATE SAGE2::Engine EnTT::EnTT unordered_dense::unordered_dense Threads::Threads)
if(MSVC)
    target_compile_options(jobs_test PRIVATE /W4 /WX)
else()
    target_compile_options(jobs_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(jobs_test)
if(WIN32)
    add_custom_command(TARGET jobs_test POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:sage2_engine>" "$<TARGET_FILE_DIR:jobs_test>" VERBATIM)
endif()
add_test(NAME m5.jobs-parallel-ecs COMMAND jobs_test)
set_tests_properties(m5.jobs-parallel-ecs PROPERTIES LABELS m5 TIMEOUT 60)

add_executable(render_graph_test render_graph_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/render_graph.cpp")
target_include_directories(render_graph_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(render_graph_test PRIVATE Threads::Threads)
if(MSVC)
    target_compile_options(render_graph_test PRIVATE /W4 /WX)
else()
    target_compile_options(render_graph_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(render_graph_test)
add_test(NAME m5.render-graph COMMAND render_graph_test)
set_tests_properties(m5.render-graph PROPERTIES LABELS m5 TIMEOUT 30)

if(SAGE2_BUILD_GRAPHICS)
    add_executable(render_graph_vk_test render_graph_vk_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/render_graph.cpp")
    target_include_directories(render_graph_vk_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
    target_link_libraries(render_graph_vk_test PRIVATE volk::volk GPUOpen::VulkanMemoryAllocator ${CMAKE_DL_LIBS} Threads::Threads)
    target_compile_definitions(render_graph_vk_test PRIVATE
        SAGE2_WITH_GRAPHICS
        VMA_STATIC_VULKAN_FUNCTIONS=0
        VMA_DYNAMIC_VULKAN_FUNCTIONS=1
        SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    if(MSVC)
        target_compile_options(render_graph_vk_test PRIVATE /W4)
    else()
        target_compile_options(render_graph_vk_test PRIVATE -Wall -Wextra -Wpedantic -Werror -Wno-missing-field-initializers -Wno-unused-parameter -Wno-unused-variable -Wno-unused-private-field -Wno-nullability-completeness -Wno-nullability-extension)
    endif()
    add_test(NAME m5.vulkan-graph-live COMMAND render_graph_vk_test)
    set_tests_properties(m5.vulkan-graph-live PROPERTIES LABELS m5 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60 RUN_SERIAL TRUE)

    add_test(NAME m5.player-telemetry
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m5_player.py"
            --player "$<TARGET_FILE:sage2_player>"
            --source "${PROJECT_SOURCE_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m5-sdl")
    set_tests_properties(m5.player-telemetry PROPERTIES LABELS m5 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

if(SAGE2_BUILD_GRAPHICS AND SAGE2_BUILD_EDITOR)
    add_test(NAME m5.editor-telemetry
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m5_editor.py"
            --program "$<TARGET_FILE:sagelab>"
            --source "${PROJECT_SOURCE_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m5-qt")
    set_tests_properties(m5.editor-telemetry PROPERTIES LABELS m5 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

# M6 GPU-Driven Visibility Buffer, Cluster-DAG 64 KiB Pages, Active VRAM Eviction & Clustered Decals tests
add_executable(cluster_dag_test cluster_dag_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/cluster_dag.cpp")
target_include_directories(cluster_dag_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(cluster_dag_test PRIVATE SAGE2::Engine Threads::Threads)
if(MSVC)
    target_compile_options(cluster_dag_test PRIVATE /W4 /WX)
else()
    target_compile_options(cluster_dag_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(cluster_dag_test)
if(WIN32)
    add_custom_command(TARGET cluster_dag_test POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:sage2_engine>" "$<TARGET_FILE_DIR:cluster_dag_test>" VERBATIM)
endif()
add_test(NAME m6.cluster-dag-streamer COMMAND cluster_dag_test)
set_tests_properties(m6.cluster-dag-streamer PROPERTIES LABELS m6 TIMEOUT 60)

if(SAGE2_BUILD_GRAPHICS)
    add_test(NAME m6.player-visbuf
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m6_player.py"
            --player "$<TARGET_FILE:sage2_player>"
            --source "${PROJECT_SOURCE_DIR}"
            --shader-dir "${SAGE2_SHADER_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m6-sdl")
    set_tests_properties(m6.player-visbuf PROPERTIES LABELS m6 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

if(SAGE2_BUILD_GRAPHICS AND SAGE2_BUILD_EDITOR)
    add_test(NAME m6.editor-visbuf
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m6_editor.py"
            --program "$<TARGET_FILE:sagelab>"
            --source "${PROJECT_SOURCE_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m6-qt")
    set_tests_properties(m6.editor-visbuf PROPERTIES LABELS m6 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

# M8 large world: codec, deadline I/O, generation, partition, overrides, precision
add_executable(world_test world_test.cpp
    "${PROJECT_SOURCE_DIR}/engine/src/world/world.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/ocean.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/generator.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/biome_graph.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/river.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/river_flow.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/city.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/color_lut.cpp"
    "${PROJECT_SOURCE_DIR}/engine/src/world/terrain_maps.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/erosion.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/growth.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/flora.cpp"
    "${PROJECT_SOURCE_DIR}/engine/src/world/async_io.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/lz4_block.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/prop_blob.cpp"
    "${PROJECT_SOURCE_DIR}/engine/src/render/cluster_dag.cpp" "${PROJECT_SOURCE_DIR}/engine/src/core/jobs.cpp")
target_include_directories(world_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(world_test PRIVATE Threads::Threads)
sage2_use_world_assets(world_test)
if(MSVC)
    target_compile_options(world_test PRIVATE /W4 /WX)
else()
    target_compile_options(world_test PRIVATE -Wall -Wextra -Wpedantic -Werror -O2 -ffp-contract=off) # cooks a whole world, exactly as the engine does
endif()
sage2_sanitize(world_test)
add_test(NAME m8.world-core COMMAND world_test core)
add_test(NAME m8.world-roadside COMMAND world_test roadside)
add_test(NAME m8.world-ecology COMMAND world_test ecology)
add_test(NAME m9.river-beds COMMAND world_test river-beds)
add_test(NAME m8.world-streaming COMMAND world_test streaming)
add_test(NAME m8.world-corruption COMMAND world_test corruption)
add_test(NAME m8.world-robust COMMAND world_test robust)
add_executable(biome_graph_test biome_graph_test.cpp
    "${PROJECT_SOURCE_DIR}/engine/src/world/generator.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/biome_graph.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/river.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/river_flow.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/city.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/color_lut.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/terrain_maps.cpp"
    "${PROJECT_SOURCE_DIR}/engine/src/world/erosion.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/growth.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/flora.cpp"
    "${PROJECT_SOURCE_DIR}/engine/src/world/prop_blob.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/cluster_dag.cpp" "${PROJECT_SOURCE_DIR}/engine/src/core/jobs.cpp")
target_include_directories(biome_graph_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(biome_graph_test PRIVATE Threads::Threads)
sage2_use_world_assets(biome_graph_test)
if(MSVC)
    target_compile_options(biome_graph_test PRIVATE /W4 /WX)
else()
    target_compile_options(biome_graph_test PRIVATE -Wall -Wextra -Wpedantic -Werror -O2 -ffp-contract=off)
endif()
sage2_sanitize(biome_graph_test)
add_test(NAME m8.biome-graph COMMAND biome_graph_test)
add_executable(ground_pages_test ground_pages_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/ground_pages.cpp")
target_include_directories(ground_pages_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
if(MSVC)
    target_compile_options(ground_pages_test PRIVATE /W4 /WX)
else()
    target_compile_options(ground_pages_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(ground_pages_test)
add_test(NAME m8.ground-pages COMMAND ground_pages_test)
add_executable(world_abi_test world_abi_test.cpp)
target_link_libraries(world_abi_test PRIVATE SAGE2::Engine Threads::Threads)
if(MSVC)
    target_compile_options(world_abi_test PRIVATE /W4 /WX)
else()
    target_compile_options(world_abi_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(world_abi_test)
add_test(NAME m8.world-abi COMMAND world_abi_test "${CMAKE_CURRENT_BINARY_DIR}/world_abi_test.sageworld")
set_tests_properties(m8.biome-graph m8.ground-pages m8.world-core m8.world-roadside m8.world-ecology m8.world-streaming m8.world-corruption m8.world-robust m8.world-abi PROPERTIES LABELS m8 TIMEOUT 1800) # ten times slower under the thread sanitizer
set_tests_properties(m9.river-beds PROPERTIES LABELS m9 TIMEOUT 1800)

# M9 world field bus: authoritative weather, the wind function on both processors, and the C table
add_executable(weather_test weather_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/world/weather.cpp")
add_executable(fields_abi_test fields_abi_test.cpp)
target_link_libraries(fields_abi_test PRIVATE SAGE2::Engine)
add_executable(calm_water_test calm_water_test.cpp)
set(SAGE2_M9_TESTS weather_test fields_abi_test calm_water_test)
# The sea that bodies feel, with the generator its shore map is read from.
add_library(sea_world OBJECT "${PROJECT_SOURCE_DIR}/engine/src/world/ocean.cpp"
    "${PROJECT_SOURCE_DIR}/engine/src/world/generator.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/biome_graph.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/river.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/river_flow.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/city.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/color_lut.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/terrain_maps.cpp"
    "${PROJECT_SOURCE_DIR}/engine/src/world/erosion.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/growth.cpp" "${PROJECT_SOURCE_DIR}/engine/src/world/flora.cpp"
    "${PROJECT_SOURCE_DIR}/engine/src/world/prop_blob.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/cluster_dag.cpp" "${PROJECT_SOURCE_DIR}/engine/src/core/jobs.cpp")
target_include_directories(sea_world PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
sage2_use_world_assets(sea_world)
add_executable(sea_test sea_test.cpp $<TARGET_OBJECTS:sea_world>)
target_link_libraries(sea_test PRIVATE Threads::Threads)
add_executable(river_flow_test river_flow_test.cpp $<TARGET_OBJECTS:sea_world>)
target_link_libraries(river_flow_test PRIVATE Threads::Threads)
foreach(target sea_world sea_test river_flow_test)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -O2) # as the engine builds it
    endif()
endforeach()
list(APPEND SAGE2_M9_TESTS sea_world sea_test river_flow_test)
add_executable(hangings_test hangings_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/hangings.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/cloth.cpp" $<TARGET_OBJECTS:sea_world>)
target_link_libraries(hangings_test PRIVATE Threads::Threads)
list(APPEND SAGE2_M9_TESTS hangings_test)
add_test(NAME m9.hangings COMMAND hangings_test)
add_test(NAME m9.sea COMMAND sea_test)
add_test(NAME m9.rivers COMMAND river_flow_test)
add_test(NAME m9.calm-water COMMAND calm_water_test)
add_test(NAME m9.weather COMMAND weather_test)
add_test(NAME m9.fields-abi COMMAND fields_abi_test)
if(SAGE2_BUILD_GRAPHICS AND SAGE2_SLANGC)
    add_executable(field_bus_vk_test field_bus_vk_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/world/weather.cpp")
    add_dependencies(field_bus_vk_test sage2_shaders)
    target_link_libraries(field_bus_vk_test PRIVATE volk::volk ${CMAKE_DL_LIBS})
    target_compile_definitions(field_bus_vk_test PRIVATE SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    list(APPEND SAGE2_M9_TESTS field_bus_vk_test)
    add_test(NAME m9.wind-parity COMMAND field_bus_vk_test "${SAGE2_SHADER_DIR}/world_field_parity.compute.spv")
    set_tests_properties(m9.wind-parity PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
    add_executable(volume_fog_vk_test volume_fog_vk_test.cpp)
    add_dependencies(volume_fog_vk_test sage2_shaders)
    target_link_libraries(volume_fog_vk_test PRIVATE volk::volk ${CMAKE_DL_LIBS})
    target_compile_definitions(volume_fog_vk_test PRIVATE SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    add_executable(air_grid_vk_test air_grid_vk_test.cpp)
    add_dependencies(air_grid_vk_test sage2_shaders)
    target_link_libraries(air_grid_vk_test PRIVATE volk::volk ${CMAKE_DL_LIBS})
    target_compile_definitions(air_grid_vk_test PRIVATE SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    add_executable(finish_vk_test finish_vk_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/bloom.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/render_graph.cpp")
    add_dependencies(finish_vk_test sage2_shaders)
    target_link_libraries(finish_vk_test PRIVATE volk::volk GPUOpen::VulkanMemoryAllocator ${CMAKE_DL_LIBS} Threads::Threads)
    target_compile_definitions(finish_vk_test PRIVATE SAGE2_WITH_GRAPHICS VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1 SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    add_test(NAME m9.surface-finish COMMAND finish_vk_test "${SAGE2_SHADER_DIR}/rock_test.compute.spv" "${SAGE2_SHADER_DIR}/bloom_take.compute.spv"
        "${SAGE2_SHADER_DIR}/bloom_shrink.compute.spv" "${SAGE2_SHADER_DIR}/bloom_grow.compute.spv" "${SAGE2_SHADER_DIR}/bloom_give.compute.spv")
    set_tests_properties(m9.surface-finish PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
    add_executable(clouds_vk_test clouds_vk_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/clouds.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/render_graph.cpp")
    add_dependencies(clouds_vk_test sage2_shaders)
    target_link_libraries(clouds_vk_test PRIVATE volk::volk GPUOpen::VulkanMemoryAllocator ${CMAKE_DL_LIBS} Threads::Threads)
    target_compile_definitions(clouds_vk_test PRIVATE SAGE2_WITH_GRAPHICS VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1 SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    add_test(NAME m9.clouds COMMAND clouds_vk_test "${SAGE2_SHADER_DIR}/clouds_test.compute.spv" "${SAGE2_SHADER_DIR}/world_cloud_shape.compute.spv" "${SAGE2_SHADER_DIR}/world_cloud_detail.compute.spv"
        "${SAGE2_SHADER_DIR}/world_cloud_shadow.compute.spv" "${SAGE2_SHADER_DIR}/world_cloud_sky.compute.spv" "${SAGE2_SHADER_DIR}/world_cloud_dome.compute.spv" "${SAGE2_SHADER_DIR}/world_cloud_view.compute.spv")
    set_tests_properties(m9.clouds PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
    add_executable(ocean_vk_test ocean_vk_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/ocean.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/render_graph.cpp" $<TARGET_OBJECTS:sea_world>)
    add_dependencies(ocean_vk_test sage2_shaders)
    target_link_libraries(ocean_vk_test PRIVATE volk::volk GPUOpen::VulkanMemoryAllocator ${CMAKE_DL_LIBS} Threads::Threads)
    target_compile_definitions(ocean_vk_test PRIVATE SAGE2_WITH_GRAPHICS VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1 SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    add_test(NAME m9.ocean COMMAND ocean_vk_test "${SAGE2_SHADER_DIR}/sea_test.compute.spv" "${SAGE2_SHADER_DIR}/world_sea_rows.compute.spv" "${SAGE2_SHADER_DIR}/world_sea_columns.compute.spv"
        "${SAGE2_SHADER_DIR}/world_sea_surface.compute.spv" "${SAGE2_SHADER_DIR}/world_sea_slopes.compute.spv" "${SAGE2_SHADER_DIR}/world_sea_texels.compute.spv")
    set_tests_properties(m9.ocean PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
    add_executable(near_water_vk_test near_water_vk_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/near_water.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/near_spray.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/render_graph.cpp" $<TARGET_OBJECTS:sea_world>)
    add_dependencies(near_water_vk_test sage2_shaders)
    target_link_libraries(near_water_vk_test PRIVATE volk::volk GPUOpen::VulkanMemoryAllocator ${CMAKE_DL_LIBS} Threads::Threads)
    target_compile_definitions(near_water_vk_test PRIVATE SAGE2_WITH_GRAPHICS VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1 SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    add_test(NAME m9.near-water COMMAND near_water_vk_test "${SAGE2_SHADER_DIR}/near_test_prepare.compute.spv" "${SAGE2_SHADER_DIR}/near_test_push.compute.spv" "${SAGE2_SHADER_DIR}/near_test_flow.compute.spv"
        "${SAGE2_SHADER_DIR}/near_test_show.compute.spv" "${SAGE2_SHADER_DIR}/near_test_slopes.compute.spv")
    set_tests_properties(m9.near-water PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
    set(SAGE2_SPRAY_SPV)
    foreach(pass born args clear step link press shift settle land)
        list(APPEND SAGE2_SPRAY_SPV "${SAGE2_SHADER_DIR}/spray_test_${pass}.compute.spv")
    endforeach()
    add_test(NAME m9.near-spray COMMAND near_water_vk_test "${SAGE2_SHADER_DIR}/near_test_prepare.compute.spv" "${SAGE2_SHADER_DIR}/near_test_push.compute.spv" "${SAGE2_SHADER_DIR}/near_test_flow.compute.spv"
        "${SAGE2_SHADER_DIR}/near_test_show.compute.spv" "${SAGE2_SHADER_DIR}/near_test_slopes.compute.spv" ${SAGE2_SPRAY_SPV})
    set_tests_properties(m9.near-spray PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
    add_executable(cloth_vk_test cloth_vk_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/cloth.cpp" "${PROJECT_SOURCE_DIR}/engine/src/render/render_graph.cpp")
    add_dependencies(cloth_vk_test sage2_shaders)
    target_link_libraries(cloth_vk_test PRIVATE volk::volk GPUOpen::VulkanMemoryAllocator ${CMAKE_DL_LIBS} Threads::Threads)
    target_compile_definitions(cloth_vk_test PRIVATE SAGE2_WITH_GRAPHICS VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1 SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    add_test(NAME m9.cloth COMMAND cloth_vk_test "${SAGE2_SHADER_DIR}/cloth_test_begin.compute.spv" "${SAGE2_SHADER_DIR}/cloth_test_step.compute.spv" "${SAGE2_SHADER_DIR}/cloth_test_finish.compute.spv")
    set_tests_properties(m9.cloth PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 90)
    list(APPEND SAGE2_M9_TESTS cloth_vk_test near_water_vk_test volume_fog_vk_test air_grid_vk_test finish_vk_test clouds_vk_test ocean_vk_test)
    add_test(NAME m9.air-grid COMMAND air_grid_vk_test "${SAGE2_SHADER_DIR}/air_test_move.compute.spv" "${SAGE2_SHADER_DIR}/world_air_gather.compute.spv"
        "${SAGE2_SHADER_DIR}/world_air_solve.compute.spv" "${SAGE2_SHADER_DIR}/world_air_settle.compute.spv")
    set_tests_properties(m9.air-grid PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
    add_test(NAME m9.fog-volume COMMAND volume_fog_vk_test "${SAGE2_SHADER_DIR}/fog_test_scatter.compute.spv" "${SAGE2_SHADER_DIR}/fog_test_integrate.compute.spv" "${SAGE2_SHADER_DIR}/fog_test_ask.compute.spv")
    set_tests_properties(m9.fog-volume PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 60)
endif()
foreach(target IN LISTS SAGE2_M9_TESTS)
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror -ffp-contract=off -Wno-nullability-completeness -Wno-nullability-extension)
    endif()
    sage2_sanitize(${target})
endforeach()
if(TARGET finish_vk_test AND NOT MSVC) # engine sources and Vulkan structs, after the flags above
    target_compile_options(finish_vk_test PRIVATE -Wno-missing-field-initializers -Wno-unused-parameter -Wno-unused-variable -Wno-unused-private-field)
    target_compile_options(cloth_vk_test PRIVATE -Wno-missing-field-initializers -Wno-unused-parameter -Wno-unused-variable -Wno-unused-private-field)
    target_compile_options(near_water_vk_test PRIVATE -Wno-missing-field-initializers -Wno-unused-parameter -Wno-unused-variable -Wno-unused-private-field)
    target_compile_options(ocean_vk_test PRIVATE -Wno-missing-field-initializers -Wno-unused-parameter -Wno-unused-variable -Wno-unused-private-field)
    target_compile_options(clouds_vk_test PRIVATE -Wno-missing-field-initializers -Wno-unused-parameter -Wno-unused-variable -Wno-unused-private-field)
endif()
set_tests_properties(m9.calm-water m9.weather m9.fields-abi m9.sea m9.hangings PROPERTIES LABELS m9 TIMEOUT 120)
set_tests_properties(m9.rivers PROPERTIES LABELS m9 TIMEOUT 600) # three worlds, also under the sanitizers

# M7 Toggleable Hybrid Lighting, Shadows, Temporal Pipeline (SVGF + TAA/TAAU) & RT GI tests
add_executable(hybrid_lighting_test hybrid_lighting_test.cpp "${PROJECT_SOURCE_DIR}/engine/src/render/hybrid_lighting.cpp")
target_include_directories(hybrid_lighting_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(hybrid_lighting_test PRIVATE SAGE2::Engine Threads::Threads)
if(MSVC)
    target_compile_options(hybrid_lighting_test PRIVATE /W4 /WX)
else()
    target_compile_options(hybrid_lighting_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(hybrid_lighting_test)
if(WIN32)
    add_custom_command(TARGET hybrid_lighting_test POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:sage2_engine>" "$<TARGET_FILE_DIR:hybrid_lighting_test>" VERBATIM)
endif()
add_test(NAME m7.hybrid-lighting-core COMMAND hybrid_lighting_test)
set_tests_properties(m7.hybrid-lighting-core PROPERTIES LABELS m7 TIMEOUT 60)

if(SAGE2_BUILD_GRAPHICS)
    add_test(NAME m7.player-hybrid-rt
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m7_player.py"
            --player "$<TARGET_FILE:sage2_player>"
            --source "${PROJECT_SOURCE_DIR}"
            --shader-dir "${SAGE2_SHADER_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m7-sdl")
    set_tests_properties(m7.player-hybrid-rt PROPERTIES LABELS m7 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

if(SAGE2_BUILD_GRAPHICS AND SAGE2_BUILD_EDITOR)
    add_test(NAME m7.editor-hybrid-rt
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m7_editor.py"
            --program "$<TARGET_FILE:sagelab>"
            --source "${PROJECT_SOURCE_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m7-qt")
    set_tests_properties(m7.editor-hybrid-rt PROPERTIES LABELS m7 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 120 RUN_SERIAL TRUE)
endif()

if(SAGE2_BUILD_GRAPHICS)
    add_executable(viewport_world_test viewport_world_test.cpp)
    target_link_libraries(viewport_world_test PRIVATE SAGE2::Engine ${CMAKE_DL_LIBS} Threads::Threads)
    target_compile_definitions(viewport_world_test PRIVATE SAGE2_VULKAN_LIBRARY="${SAGE2_VULKAN_LIBRARY}")
    if(MSVC)
        target_compile_options(viewport_world_test PRIVATE /W4 /WX)
    else()
        target_compile_options(viewport_world_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME m8.picking-gizmo-64 COMMAND viewport_world_test "${CMAKE_CURRENT_BINARY_DIR}/viewport_world_test.sageworld")
    set_tests_properties(m8.picking-gizmo-64 PROPERTIES LABELS m8 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 300)
    add_test(NAME m8.player-world
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m8_player.py"
            --player "$<TARGET_FILE:sage2_player>"
            --source "${PROJECT_SOURCE_DIR}"
            --shader-dir "${SAGE2_SHADER_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m8-sdl")
    set_tests_properties(m8.player-world PROPERTIES LABELS m8 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 300 RUN_SERIAL TRUE)
    add_test(NAME m9.player-fields
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m9_player.py"
            --player "$<TARGET_FILE:sage2_player>"
            --output "${PROJECT_BINARY_DIR}/captures/m9-sdl")
    set_tests_properties(m9.player-fields PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 600 RUN_SERIAL TRUE)
    add_test(NAME m9.player-start
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_player_start.py"
            --player "$<TARGET_FILE:sage2_player>"
            --output "${PROJECT_BINARY_DIR}/captures/m9-start")
    set_tests_properties(m9.player-start PROPERTIES LABELS m9 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

if(SAGE2_BUILD_GRAPHICS AND SAGE2_BUILD_EDITOR)
    add_test(NAME m8.editor-world
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_m8_editor.py"
            --program "$<TARGET_FILE:sagelab>"
            --source "${PROJECT_SOURCE_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/m8-qt")
    set_tests_properties(m8.editor-world PROPERTIES LABELS m8 ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 240 RUN_SERIAL TRUE)
endif()

# The effects table exists in every build, with or without the compiler
add_executable(fx_abi_test fx_abi_test.cpp)
target_link_libraries(fx_abi_test PRIVATE SAGE2::Engine)
if(SAGE2_BUILD_GRAPHICS AND SAGE2_HAS_RESHADE_FX)
    target_compile_definitions(fx_abi_test PRIVATE EXPECT_RESHADE_FX)
endif()
if(MSVC)
    target_compile_options(fx_abi_test PRIVATE /W4 /WX)
else()
    target_compile_options(fx_abi_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(fx_abi_test)
add_test(NAME fx.abi COMMAND fx_abi_test)
set_tests_properties(fx.abi PROPERTIES LABELS fx TIMEOUT 30)

# Native ReShade FX: compiler limits and confinement (no GPU), SPIR-V validity, then the live player
if(SAGE2_HAS_RESHADE_FX)
    add_executable(fx_compiler_test fx_compiler_test.cpp)
    sage2_add_reshade_fx(fx_compiler_test)
    target_include_directories(fx_compiler_test PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
    if(MSVC)
        target_compile_options(fx_compiler_test PRIVATE /W4)
    else()
        target_compile_options(fx_compiler_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    sage2_sanitize(fx_compiler_test)
    add_test(NAME fx.compiler COMMAND fx_compiler_test "${PROJECT_SOURCE_DIR}/shaders/fx"
        "${CMAKE_CURRENT_SOURCE_DIR}/fx/effects" "${CMAKE_CURRENT_BINARY_DIR}/fx-spirv")
    set_tests_properties(fx.compiler PROPERTIES LABELS fx TIMEOUT 60 FIXTURES_SETUP fx_spirv)
endif()
if(SAGE2_HAS_RESHADE_FX AND SAGE2_SPIRV_VAL)
    add_test(NAME fx.shader-valid COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_fx_spirv.py"
        --spirv-val "${SAGE2_SPIRV_VAL}" --dir "${CMAKE_CURRENT_BINARY_DIR}/fx-spirv")
    set_tests_properties(fx.shader-valid PROPERTIES LABELS fx TIMEOUT 60 FIXTURES_REQUIRED fx_spirv)
endif()
if(SAGE2_BUILD_GRAPHICS AND SAGE2_HAS_RESHADE_FX)
    add_test(NAME fx.player
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_fx_player.py"
            --player "$<TARGET_FILE:sage2_player>"
            --source "${PROJECT_SOURCE_DIR}"
            --output "${PROJECT_BINARY_DIR}/captures/fx-sdl")
    set_tests_properties(fx.player PROPERTIES LABELS fx ENVIRONMENT "${SAGE2_WINDOW_ENV}" TIMEOUT 300 RUN_SERIAL TRUE)
endif()

# LAB.1 standalone projects.
add_executable(project_test project_test.cpp)
target_link_libraries(project_test PRIVATE SAGE2::Project)
target_compile_definitions(project_test PRIVATE SAGE2_TEMPLATE_DIR="${PROJECT_SOURCE_DIR}/templates/core-blank")
if(MSVC)
    target_compile_options(project_test PRIVATE /W4 /WX /utf-8)
else()
    target_compile_options(project_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
sage2_sanitize(project_test)
add_test(NAME lab.project-files COMMAND project_test)
set_tests_properties(lab.project-files PROPERTIES LABELS lab TIMEOUT 120)

if(SAGE2_BUILD_SCRIPTING)
    # Generators, SAGE2001 to SAGE2006 and the quick fixes, inside one process.
    add_test(NAME lab.script-tools
        COMMAND "${SAGE2_DOTNET}" "${SAGE2_MANAGED_DIR}/sourcegen-tests/Sage2.SourceGen.Tests.dll"
            "${PROJECT_SOURCE_DIR}/templates/core-blank/Scripts"
            "${SAGE2_DOTNET_ROOT}/sdk/${SAGE2_DOTNET_VERSION}/Roslyn/bincore"
            "${SAGE2_DOTNET_ROOT}/sdk/${SAGE2_DOTNET_VERSION}/DotnetTools/dotnet-format")
    set_tests_properties(lab.script-tools PROPERTIES LABELS lab TIMEOUT 60)
    # The LAB.2 exit check: a renamed asset is a compile error at every use.
    add_test(NAME lab.metadata
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_metadata.py"
            --cli "$<TARGET_FILE:sage2_cli>" --sdk "${SAGE2_SDK_DIR}" --dotnet-root "${SAGE2_DOTNET_ROOT}"
            --cache "${PROJECT_SOURCE_DIR}/.cache/nuget/packages")
    set_tests_properties(lab.metadata PROPERTIES LABELS lab TIMEOUT 180)
    # The LAB.1 exit check: a project outside this repository, built without a network.
    add_test(NAME lab.standalone-project
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_project.py"
            --source "${PROJECT_SOURCE_DIR}" --cli "$<TARGET_FILE:sage2_cli>" --player "$<TARGET_FILE:sage2_player>"
            --sdk "${SAGE2_SDK_DIR}" --dotnet-root "${SAGE2_DOTNET_ROOT}" --rid "${SAGE2_RUNTIME_ID}"
            --host-dll "${SAGE2_MANAGED_DIR}/host/Sage2.Host.dll")
    set_tests_properties(lab.standalone-project PROPERTIES LABELS lab TIMEOUT 300)
endif()
