# Local pinned headers, dispatch and allocator. Hosts provide the loader.
set(VULKAN_HEADERS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(VULKAN_HEADERS_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(VULKAN_HEADERS_ENABLE_MODULE OFF CACHE BOOL "" FORCE)
set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
set(VOLK_INSTALL OFF CACHE BOOL "" FORCE)
set(VMA_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(vendor/Vulkan-Headers EXCLUDE_FROM_ALL)
add_subdirectory(vendor/volk EXCLUDE_FROM_ALL)
add_subdirectory(vendor/VulkanMemoryAllocator EXCLUDE_FROM_ALL)
target_link_libraries(volk PUBLIC Vulkan::Headers)
set_target_properties(volk PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
if(WIN32)
    set(SAGE2_VULKAN_LIBRARY "vulkan-1.dll" CACHE STRING "Vulkan loader DLL")
else()
    find_library(SAGE2_VULKAN_LIBRARY NAMES vulkan.1 vulkan libvulkan.so.1 REQUIRED PATHS /usr/local/lib)
endif()
if(APPLE)
    set(SAGE2_VULKAN_ICD "${PROJECT_SOURCE_DIR}/.cache/vulkan/MoltenVK/MoltenVK/dynamic/dylib/macOS/MoltenVK_icd.json" CACHE FILEPATH "Explicit portability ICD")
    if(NOT EXISTS "${SAGE2_VULKAN_ICD}")
        message(FATAL_ERROR "Install the pinned local MoltenVK ICD: python3 tools/install_moltenvk.py")
    endif()
endif()
set(SAGE2_WINDOW_ENV "QT_VULKAN_LIB=${SAGE2_VULKAN_LIBRARY}" "MVK_CONFIG_LOG_LEVEL=1")
if(SAGE2_VULKAN_ICD)
    list(APPEND SAGE2_WINDOW_ENV "VK_DRIVER_FILES=${SAGE2_VULKAN_ICD}" "VK_ICD_FILENAMES=${SAGE2_VULKAN_ICD}")
endif()
find_program(SAGE2_SLANGC slangc)
find_program(SAGE2_SPIRV_VAL spirv-val REQUIRED)
set(SAGE2_SHADER_DIR "${PROJECT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${SAGE2_SHADER_DIR}")
if(SAGE2_SLANGC)
    set(SAGE2_SHADER_COMPILER "${SAGE2_SLANGC}")
    set(vertex_entry vertex_main)
    set(fragment_entry fragment_main)
    foreach(stage vertex fragment)
        add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/triangle.${stage}.spv"
            COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/triangle.slang" -target spirv -profile spirv_1_5
                -entry ${stage}_main -stage ${stage} -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/triangle.${stage}.spv"
            COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/triangle.${stage}.spv"
            DEPENDS "${PROJECT_SOURCE_DIR}/shaders/triangle.slang" VERBATIM)
    endforeach()
    # M1 Look-Dev compute path tracer, post-process denoiser/bloom & HDR filmic present pass
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/pathtrace.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/pathtrace.slang" -target spirv -profile spirv_1_5
            -entry compute_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/pathtrace.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/pathtrace.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/pathtrace.slang" VERBATIM)
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/postprocess.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/postprocess.slang" -target spirv -profile spirv_1_5
            -entry compute_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/postprocess.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/postprocess.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/postprocess.slang" VERBATIM)
    foreach(stage vertex fragment)
        add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/present.${stage}.spv"
            COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/present.slang" -target spirv -profile spirv_1_5
                -entry ${stage}_main -stage ${stage} -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/present.${stage}.spv"
            COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/present.${stage}.spv"
            DEPENDS "${PROJECT_SOURCE_DIR}/shaders/present.slang" VERBATIM)
    endforeach()
    # Hillaire EGSR 2020 physical atmosphere LUT compute passes
    foreach(atmo_entry transmittance sky aerial)
        add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/atmosphere_${atmo_entry}.compute.spv"
            COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/atmosphere_lut.slang" -target spirv -profile spirv_1_5
                -entry ${atmo_entry}_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/atmosphere_${atmo_entry}.compute.spv"
            COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/atmosphere_${atmo_entry}.compute.spv"
            DEPENDS "${PROJECT_SOURCE_DIR}/shaders/atmosphere_lut.slang" VERBATIM)
    endforeach()
    # Instanced 2D SDF overlay & GPU Quadratic Bezier Vector Text passes
    foreach(ov_kind sdf text)
        foreach(stage vertex fragment)
            add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/overlay_${ov_kind}.${stage}.spv"
                COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/overlay2d.slang" -target spirv -profile spirv_1_5
                    -entry ${ov_kind}_${stage}_main -stage ${stage} -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/overlay_${ov_kind}.${stage}.spv"
                COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/overlay_${ov_kind}.${stage}.spv"
                DEPENDS "${PROJECT_SOURCE_DIR}/shaders/overlay2d.slang" VERBATIM)
        endforeach()
    endforeach()
    # M6 GPU-Driven Visibility Buffer, Two-Pass Hi-Z, Hybrid HW/SW Raster & Clustered Decals (ZERO TCS/TES)
    foreach(vb_entry clear cull_pass1 prep_pass2 cull_pass2)
        add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/visbuf_${vb_entry}.compute.spv"
            COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/visbuf_cull.slang" -target spirv -profile spirv_1_5
                -entry ${vb_entry}_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/visbuf_${vb_entry}.compute.spv"
            COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_${vb_entry}.compute.spv"
            DEPENDS "${PROJECT_SOURCE_DIR}/shaders/visbuf_cull.slang" VERBATIM)
    endforeach()
    foreach(stage vertex fragment)
        add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/visbuf_hw.${stage}.spv"
            COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/visbuf_raster.slang" -target spirv -profile spirv_1_5
                -entry hw_${stage}_main -stage ${stage} -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/visbuf_hw.${stage}.spv"
            COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_hw.${stage}.spv"
            DEPENDS "${PROJECT_SOURCE_DIR}/shaders/visbuf_raster.slang" VERBATIM)
    endforeach()
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/visbuf_sw_raster.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/visbuf_raster.slang" -target spirv -profile spirv_1_5
            -entry sw_raster_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/visbuf_sw_raster.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_sw_raster.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/visbuf_raster.slang" VERBATIM)
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/visbuf_hiz.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/visbuf_hiz.slang" -target spirv -profile spirv_1_5
            -entry hiz_build_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/visbuf_hiz.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_hiz.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/visbuf_hiz.slang" VERBATIM)
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/visbuf_shade.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/visbuf_shade.slang" -target spirv -profile spirv_1_5
            -entry shade_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/visbuf_shade.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/visbuf_shade.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/visbuf_shade.slang" VERBATIM)
    # M7 Toggleable Hybrid Lighting (RT-OFF <-> RT-ON), Lobe-Demodulated SVGF & Halton TAA/ACEScg
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/lighting_gbuffer.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/lighting_gbuffer.slang" -target spirv -profile spirv_1_5
            -entry gbuffer_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/lighting_gbuffer.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_gbuffer.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/lighting_gbuffer.slang" VERBATIM)
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/lighting_eval.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/lighting_eval.slang" -target spirv -profile spirv_1_5
            -entry lighting_eval_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/lighting_eval.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_eval.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/lighting_eval.slang" VERBATIM)
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/lighting_svgf_temporal.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/lighting_svgf.slang" -target spirv -profile spirv_1_5
            -entry svgf_temporal_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/lighting_svgf_temporal.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_svgf_temporal.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/lighting_svgf.slang" VERBATIM)
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/lighting_svgf_atrous.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/lighting_svgf.slang" -DSTAGE_ATROUS -target spirv -profile spirv_1_5
            -entry svgf_atrous_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/lighting_svgf_atrous.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_svgf_atrous.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/lighting_svgf.slang" VERBATIM)
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/lighting_taa.compute.spv"
        COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/lighting_taa.slang" -target spirv -profile spirv_1_5
            -entry taa_resolve_main -stage compute -fvk-use-entrypoint-name -o "${SAGE2_SHADER_DIR}/lighting_taa.compute.spv"
        COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/lighting_taa.compute.spv"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/lighting_taa.slang" VERBATIM)
    # M8 streamed world: GPU expansion, impostors, shadow cascades, and world variants of the M6/M7 passes
    set(SAGE2_WORLD_SHADERS
        "world_reset|world_geometry|world_reset_main|compute|-DSTAGE_COMPUTE"
        "world_expand|world_geometry|world_expand_main|compute|-DSTAGE_COMPUTE"
        "world_args|world_geometry|world_args_main|compute|-DSTAGE_COMPUTE"
        "world_shadow_cull|world_geometry|world_shadow_cull_main|compute|-DSTAGE_COMPUTE"
        "world_shadow|world_geometry|world_shadow_vertex|vertex|"
        "world_card|world_geometry|world_card_vertex|vertex|"
        "world_card|world_geometry|world_card_fragment|fragment|"
        "world_card_shadow|world_geometry|world_card_shadow_vertex|vertex|"
        "world_card_shadow|world_geometry|world_card_shadow_fragment|fragment|"
        "world_cloth|world_geometry|world_cloth_vertex|vertex|"
        "world_cloth|world_geometry|world_cloth_fragment|fragment|"
        "world_cloth_shadow|world_geometry|world_cloth_shadow_vertex|vertex|"
        "world_mirror_cull|world_geometry|world_mirror_cull_main|compute|-DSTAGE_COMPUTE"
        "world_mirror|world_geometry|world_mirror_vertex|vertex|"
        "world_mirror|world_geometry|world_mirror_fragment|fragment|"
        "world_mirror_card|world_geometry|world_mirror_card_vertex|vertex|"
        "world_mirror_card|world_geometry|world_mirror_card_fragment|fragment|"
        "world_mirror_cloth|world_geometry|world_mirror_cloth_vertex|vertex|"
        "world_mirror_shade|world_mirror|mirror_shade_main|compute|"
        "world_visbuf_cull_pass1|visbuf_cull|cull_pass1_main|compute|-DSAGE2_WORLD"
        "world_visbuf_cull_pass2|visbuf_cull|cull_pass2_main|compute|-DSAGE2_WORLD"
        "world_lighting_gbuffer|lighting_gbuffer|gbuffer_main|compute|-DSAGE2_WORLD"
        "world_lighting_eval|lighting_eval|lighting_eval_main|compute|-DSAGE2_WORLD"
        "world_lighting_svgf_temporal|lighting_svgf|svgf_temporal_main|compute|-DSAGE2_WORLD"
        "world_lighting_svgf_atrous|lighting_svgf|svgf_atrous_main|compute|-DSAGE2_WORLD -DSTAGE_ATROUS"
        "world_field_wind|world_fields|field_wind_main|compute|"
        "world_field_marks|world_fields|field_marks_main|compute|"
        "world_field_parity|world_fields|field_parity_main|compute|-DFIELD_PARITY"
        "world_fog_scatter|world_fog|fog_scatter_main|compute|"
        "world_fog_integrate|world_fog|fog_integrate_main|compute|"
        "world_air_move|world_air|air_move_main|compute|"
        "world_air_gather|world_air|air_gather_main|compute|"
        "world_air_solve|world_air|air_solve_main|compute|"
        "world_air_settle|world_air|air_settle_main|compute|"
        "world_cloud_shape|world_clouds|cloud_shape_main|compute|"
        "world_cloud_detail|world_clouds|cloud_detail_main|compute|"
        "world_cloud_shadow|world_clouds|cloud_shadow_main|compute|"
        "world_cloud_sky|world_clouds|cloud_sky_main|compute|"
        "world_cloud_dome|world_clouds|cloud_dome_main|compute|"
        "world_cloud_view|world_clouds|cloud_view_main|compute|"
        "world_sea_rows|world_ocean|sea_rows_main|compute|"
        "world_sea_columns|world_ocean|sea_columns_main|compute|"
        "world_sea_surface|world_ocean|sea_surface_main|compute|"
        "world_sea_slopes|world_ocean|sea_slopes_main|compute|"
        "world_sea_texels|world_ocean|sea_texels_main|compute|"
        "world_near_prepare|world_near|near_prepare_main|compute|"
        "world_near_push|world_near|near_push_main|compute|"
        "world_near_flow|world_near|near_flow_main|compute|"
        "world_near_show|world_near|near_show_main|compute|"
        "world_near_slopes|world_near|near_slopes_main|compute|"
        "near_test_prepare|world_near|near_prepare_main|compute|-DNEAR_FIXTURE"
        "near_test_push|world_near|near_push_main|compute|-DNEAR_FIXTURE"
        "near_test_flow|world_near|near_flow_main|compute|-DNEAR_FIXTURE"
        "near_test_show|world_near|near_show_main|compute|-DNEAR_FIXTURE"
        "near_test_slopes|world_near|near_slopes_main|compute|-DNEAR_FIXTURE"
        "world_spray_born|world_spray|spray_born_main|compute|"
        "world_spray_args|world_spray|spray_args_main|compute|"
        "world_spray_clear|world_spray|spray_clear_main|compute|"
        "world_spray_step|world_spray|spray_step_main|compute|"
        "world_spray_link|world_spray|spray_link_main|compute|"
        "world_spray_press|world_spray|spray_press_main|compute|"
        "world_spray_shift|world_spray|spray_shift_main|compute|"
        "world_spray_settle|world_spray|spray_settle_main|compute|"
        "world_spray_land|world_spray|spray_land_main|compute|"
        "world_spray_light|world_spray|spray_light_main|compute|"
        "world_spray|world_spray|spray_vertex|vertex|-DSPRAY_PICTURE"
        "world_spray|world_spray|spray_fragment|fragment|-DSPRAY_PICTURE"
        "spray_test_born|world_spray|spray_born_main|compute|-DNEAR_FIXTURE"
        "spray_test_args|world_spray|spray_args_main|compute|-DNEAR_FIXTURE"
        "spray_test_clear|world_spray|spray_clear_main|compute|-DNEAR_FIXTURE"
        "spray_test_step|world_spray|spray_step_main|compute|-DNEAR_FIXTURE"
        "spray_test_link|world_spray|spray_link_main|compute|-DNEAR_FIXTURE"
        "spray_test_press|world_spray|spray_press_main|compute|-DNEAR_FIXTURE"
        "spray_test_shift|world_spray|spray_shift_main|compute|-DNEAR_FIXTURE"
        "spray_test_settle|world_spray|spray_settle_main|compute|-DNEAR_FIXTURE"
        "spray_test_land|world_spray|spray_land_main|compute|-DNEAR_FIXTURE"
        "world_cloth_begin|world_cloth|cloth_begin_main|compute|"
        "world_cloth_step|world_cloth|cloth_step_main|compute|"
        "world_cloth_finish|world_cloth|cloth_finish_main|compute|"
        "cloth_test_begin|world_cloth|cloth_begin_main|compute|-DCLOTH_FIXTURE"
        "cloth_test_step|world_cloth|cloth_step_main|compute|-DCLOTH_FIXTURE"
        "cloth_test_finish|world_cloth|cloth_finish_main|compute|-DCLOTH_FIXTURE"
        "sea_test|sea_test|sea_test_main|compute|"
        "bloom_take|bloom|bloom_take_main|compute|"
        "bloom_shrink|bloom|bloom_shrink_main|compute|"
        "bloom_grow|bloom|bloom_grow_main|compute|"
        "bloom_give|bloom|bloom_give_main|compute|"
        "clouds_test|clouds_test|clouds_test_main|compute|"
        "rock_test|rock_test|rock_test_main|compute|"
        "air_test_move|world_air|air_move_main|compute|-DAIR_FIXTURE"
        "fog_test_scatter|world_fog|fog_scatter_main|compute|-DFOG_FIXTURE"
        "fog_test_integrate|world_fog|fog_integrate_main|compute|-DFOG_FIXTURE"
        "fog_test_ask|world_fog|fog_ask_main|compute|-DFOG_FIXTURE"
        "world_ground_page|ground_page|ground_page_main|compute|"
        "fx_depth|fx_depth|fx_depth_main|compute|")
    set(SAGE2_WORLD_EMBEDS)
    set(SAGE2_WORLD_SPV)
    foreach(row IN LISTS SAGE2_WORLD_SHADERS)
        string(REPLACE "|" ";" col "${row}")
        list(GET col 0 name)
        list(GET col 1 source)
        list(GET col 2 entry)
        list(GET col 3 stage)
        list(GET col 4 defines)
        separate_arguments(defines)
        set(spv "${SAGE2_SHADER_DIR}/${name}.${stage}.spv")
        add_custom_command(OUTPUT "${spv}"
            COMMAND "${SAGE2_SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/${source}.slang" ${defines} -target spirv -profile spirv_1_5
                -entry ${entry} -stage ${stage} -fvk-use-entrypoint-name -o "${spv}"
            COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${spv}"
            DEPENDS "${PROJECT_SOURCE_DIR}/shaders/${source}.slang" "${PROJECT_SOURCE_DIR}/shaders/world_common.slangh" "${PROJECT_SOURCE_DIR}/shaders/world_fields.slangh" "${PROJECT_SOURCE_DIR}/shaders/world_fog.slangh"
                "${PROJECT_SOURCE_DIR}/shaders/world_mist.slangh" "${PROJECT_SOURCE_DIR}/shaders/world_air.slangh" "${PROJECT_SOURCE_DIR}/shaders/world_clouds.slangh" "${PROJECT_SOURCE_DIR}/shaders/world_ocean.slangh" "${PROJECT_SOURCE_DIR}/shaders/world_near.slangh" "${PROJECT_SOURCE_DIR}/shaders/world_cloth.slangh"
                "${PROJECT_SOURCE_DIR}/shaders/terrain_material.slangh" "${PROJECT_SOURCE_DIR}/shaders/world_pass.slangh" "${PROJECT_SOURCE_DIR}/shaders/prop_colors.slangh" VERBATIM)
        list(APPEND SAGE2_WORLD_EMBEDS --extra "${name}_${stage}=${spv}")
        list(APPEND SAGE2_WORLD_SPV "${spv}")
    endforeach()
else()
    find_program(SAGE2_GLSLC glslc REQUIRED)
    set(SAGE2_SHADER_COMPILER "${SAGE2_GLSLC}")
    set(vertex_entry main)
    set(fragment_entry main)
    foreach(stage vertex fragment)
        if(stage STREQUAL "vertex")
            set(suffix vert)
        else()
            set(suffix frag)
        endif()
        add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/triangle.${stage}.spv"
            COMMAND "${SAGE2_GLSLC}" --target-env=vulkan1.3 "${PROJECT_SOURCE_DIR}/shaders/triangle.${suffix}" -o "${SAGE2_SHADER_DIR}/triangle.${stage}.spv"
            COMMAND "${SAGE2_SPIRV_VAL}" --target-env vulkan1.3 "${SAGE2_SHADER_DIR}/triangle.${stage}.spv"
            DEPENDS "${PROJECT_SOURCE_DIR}/shaders/triangle.${suffix}" VERBATIM)
    endforeach()
endif()
message(STATUS "SAGE2 shader compiler: ${SAGE2_SHADER_COMPILER}")
add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/sage2_triangle_spv.hpp"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/embed_spirv.py"
        --vertex "${SAGE2_SHADER_DIR}/triangle.vertex.spv" --fragment "${SAGE2_SHADER_DIR}/triangle.fragment.spv"
        --vertex-entry "${vertex_entry}" --fragment-entry "${fragment_entry}"
        --output "${SAGE2_SHADER_DIR}/sage2_triangle_spv.hpp"
    DEPENDS "${SAGE2_SHADER_DIR}/triangle.vertex.spv" "${SAGE2_SHADER_DIR}/triangle.fragment.spv" "${PROJECT_SOURCE_DIR}/tools/embed_spirv.py" VERBATIM)
if(SAGE2_SLANGC)
    add_custom_command(OUTPUT "${SAGE2_SHADER_DIR}/sage2_lookdev_spv.hpp"
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/embed_spirv.py"
            --extra "pathtrace_compute=${SAGE2_SHADER_DIR}/pathtrace.compute.spv"
            --extra "postprocess_compute=${SAGE2_SHADER_DIR}/postprocess.compute.spv"
            --extra "present_vertex=${SAGE2_SHADER_DIR}/present.vertex.spv"
            --extra "present_fragment=${SAGE2_SHADER_DIR}/present.fragment.spv"
            --extra "atmo_transmittance_compute=${SAGE2_SHADER_DIR}/atmosphere_transmittance.compute.spv"
            --extra "atmo_sky_compute=${SAGE2_SHADER_DIR}/atmosphere_sky.compute.spv"
            --extra "atmo_aerial_compute=${SAGE2_SHADER_DIR}/atmosphere_aerial.compute.spv"
            --extra "overlay_sdf_vertex=${SAGE2_SHADER_DIR}/overlay_sdf.vertex.spv"
            --extra "overlay_sdf_fragment=${SAGE2_SHADER_DIR}/overlay_sdf.fragment.spv"
            --extra "overlay_text_vertex=${SAGE2_SHADER_DIR}/overlay_text.vertex.spv"
            --extra "overlay_text_fragment=${SAGE2_SHADER_DIR}/overlay_text.fragment.spv"
            --extra "visbuf_clear_compute=${SAGE2_SHADER_DIR}/visbuf_clear.compute.spv"
            --extra "visbuf_cull_pass1_compute=${SAGE2_SHADER_DIR}/visbuf_cull_pass1.compute.spv"
            --extra "visbuf_prep_pass2_compute=${SAGE2_SHADER_DIR}/visbuf_prep_pass2.compute.spv"
            --extra "visbuf_cull_pass2_compute=${SAGE2_SHADER_DIR}/visbuf_cull_pass2.compute.spv"
            --extra "visbuf_hw_vertex=${SAGE2_SHADER_DIR}/visbuf_hw.vertex.spv"
            --extra "visbuf_hw_fragment=${SAGE2_SHADER_DIR}/visbuf_hw.fragment.spv"
            --extra "visbuf_sw_raster_compute=${SAGE2_SHADER_DIR}/visbuf_sw_raster.compute.spv"
            --extra "visbuf_hiz_compute=${SAGE2_SHADER_DIR}/visbuf_hiz.compute.spv"
            --extra "visbuf_shade_compute=${SAGE2_SHADER_DIR}/visbuf_shade.compute.spv"
            --extra "lighting_gbuffer_compute=${SAGE2_SHADER_DIR}/lighting_gbuffer.compute.spv"
            --extra "lighting_eval_compute=${SAGE2_SHADER_DIR}/lighting_eval.compute.spv"
            --extra "lighting_svgf_temporal_compute=${SAGE2_SHADER_DIR}/lighting_svgf_temporal.compute.spv"
            --extra "lighting_svgf_atrous_compute=${SAGE2_SHADER_DIR}/lighting_svgf_atrous.compute.spv"
            --extra "lighting_taa_compute=${SAGE2_SHADER_DIR}/lighting_taa.compute.spv"
            ${SAGE2_WORLD_EMBEDS}
            --output "${SAGE2_SHADER_DIR}/sage2_lookdev_spv.hpp"
        DEPENDS "${SAGE2_SHADER_DIR}/pathtrace.compute.spv"
                "${SAGE2_SHADER_DIR}/postprocess.compute.spv"
                "${SAGE2_SHADER_DIR}/present.vertex.spv"
                "${SAGE2_SHADER_DIR}/present.fragment.spv"
                "${SAGE2_SHADER_DIR}/atmosphere_transmittance.compute.spv"
                "${SAGE2_SHADER_DIR}/atmosphere_sky.compute.spv"
                "${SAGE2_SHADER_DIR}/atmosphere_aerial.compute.spv"
                "${SAGE2_SHADER_DIR}/overlay_sdf.vertex.spv"
                "${SAGE2_SHADER_DIR}/overlay_sdf.fragment.spv"
                "${SAGE2_SHADER_DIR}/overlay_text.vertex.spv"
                "${SAGE2_SHADER_DIR}/overlay_text.fragment.spv"
                "${SAGE2_SHADER_DIR}/visbuf_clear.compute.spv"
                "${SAGE2_SHADER_DIR}/visbuf_cull_pass1.compute.spv"
                "${SAGE2_SHADER_DIR}/visbuf_prep_pass2.compute.spv"
                "${SAGE2_SHADER_DIR}/visbuf_cull_pass2.compute.spv"
                "${SAGE2_SHADER_DIR}/visbuf_hw.vertex.spv"
                "${SAGE2_SHADER_DIR}/visbuf_hw.fragment.spv"
                "${SAGE2_SHADER_DIR}/visbuf_sw_raster.compute.spv"
                "${SAGE2_SHADER_DIR}/visbuf_hiz.compute.spv"
                "${SAGE2_SHADER_DIR}/visbuf_shade.compute.spv"
                "${SAGE2_SHADER_DIR}/lighting_gbuffer.compute.spv"
                "${SAGE2_SHADER_DIR}/lighting_eval.compute.spv"
                "${SAGE2_SHADER_DIR}/lighting_svgf_temporal.compute.spv"
                "${SAGE2_SHADER_DIR}/lighting_svgf_atrous.compute.spv"
                "${SAGE2_SHADER_DIR}/lighting_taa.compute.spv"
                ${SAGE2_WORLD_SPV}
                "${PROJECT_SOURCE_DIR}/tools/embed_spirv.py" VERBATIM)
    add_custom_target(sage2_shaders DEPENDS
        "${SAGE2_SHADER_DIR}/sage2_triangle_spv.hpp"
        "${SAGE2_SHADER_DIR}/sage2_lookdev_spv.hpp")
else()
    add_custom_target(sage2_shaders DEPENDS "${SAGE2_SHADER_DIR}/sage2_triangle_spv.hpp")
endif()
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(vendor/SDL EXCLUDE_FROM_ALL)
