add_library(sage2_engine SHARED src/engine.cpp src/physics.cpp src/core/jobs.cpp src/render/render_graph.cpp src/render/cluster_dag.cpp src/render/visbuf_pipeline.cpp src/render/hybrid_lighting.cpp src/render/world_renderer.cpp src/render/bloom.cpp src/render/clouds.cpp src/render/ocean.cpp src/render/near_water.cpp src/render/near_spray.cpp src/render/cloth.cpp src/render/hangings.cpp src/render/water_mirror.cpp src/render/ground_pages.cpp
    src/world/lz4_block.cpp src/world/async_io.cpp src/world/terrain_maps.cpp src/world/erosion.cpp src/world/growth.cpp src/world/flora.cpp src/world/biome_graph.cpp src/world/river.cpp src/world/river_flow.cpp src/world/city.cpp src/render/color_lut.cpp src/world/generator.cpp src/world/prop_blob.cpp src/world/world.cpp src/world/weather.cpp src/world/ocean.cpp)
include("${PROJECT_SOURCE_DIR}/cmake/Sage2WorldAssets.cmake")
sage2_use_world_assets(sage2_engine)
if(NOT MSVC) # cooking a world is numeric work that a debug build would stretch from seconds to a minute;
    # without fused operations, so that processors with and without them grow the same world
    set_source_files_properties(src/world/erosion.cpp src/world/terrain_maps.cpp src/world/growth.cpp src/world/flora.cpp src/world/biome_graph.cpp src/world/river.cpp src/world/river_flow.cpp src/world/city.cpp src/world/generator.cpp src/world/world.cpp src/world/ocean.cpp src/world/weather.cpp
        src/world/lz4_block.cpp src/render/cluster_dag.cpp src/render/ground_pages.cpp PROPERTIES COMPILE_OPTIONS "-O2;-ffp-contract=off" SKIP_PRECOMPILE_HEADERS ON)
endif()
add_library(SAGE2::Engine ALIAS sage2_engine)
target_include_directories(sage2_engine PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_include_directories(sage2_engine PRIVATE "${PROJECT_SOURCE_DIR}/vendor/Jolt")
file(GLOB_RECURSE SAGE2_JOLT_SOURCES
    "${PROJECT_SOURCE_DIR}/vendor/Jolt/Jolt/AABBTree/*.cpp"
    "${PROJECT_SOURCE_DIR}/vendor/Jolt/Jolt/Core/*.cpp"
    "${PROJECT_SOURCE_DIR}/vendor/Jolt/Jolt/Geometry/*.cpp"
    "${PROJECT_SOURCE_DIR}/vendor/Jolt/Jolt/Math/*.cpp"
    "${PROJECT_SOURCE_DIR}/vendor/Jolt/Jolt/Physics/*.cpp"
    "${PROJECT_SOURCE_DIR}/vendor/Jolt/Jolt/Skeleton/*.cpp"
    "${PROJECT_SOURCE_DIR}/vendor/Jolt/Jolt/TriangleSplitter/*.cpp"
)
list(APPEND SAGE2_JOLT_SOURCES
    "${PROJECT_SOURCE_DIR}/vendor/Jolt/Jolt/ObjectStream/SerializableObject.cpp"
    "${PROJECT_SOURCE_DIR}/vendor/Jolt/Jolt/RegisterTypes.cpp"
)
target_sources(sage2_engine PRIVATE ${SAGE2_JOLT_SOURCES})
set_source_files_properties(${SAGE2_JOLT_SOURCES} src/physics.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
if(MSVC)
    set_source_files_properties(${SAGE2_JOLT_SOURCES} PROPERTIES COMPILE_OPTIONS "/w")
else()
    set_source_files_properties(${SAGE2_JOLT_SOURCES} PROPERTIES COMPILE_OPTIONS "-w;-ffp-contract=on") # Jolt shares no code with the cook
endif()
target_link_libraries(sage2_engine PRIVATE EnTT::EnTT unordered_dense::unordered_dense Threads::Threads)
target_compile_definitions(sage2_engine PRIVATE SAGE2_ENGINE_BUILD ENTT_USE_ATOMIC JPH_DOUBLE_PRECISION)
set_target_properties(sage2_engine PROPERTIES
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
# These restrictions belong to this target only. Qt and third-party targets
# must never inherit them through global options or a public interface.
if(MSVC)
    target_compile_options(sage2_engine PRIVATE /EHs-c- /D_HAS_EXCEPTIONS=0 /GR- /W4)
else()
    # No fused operations anywhere: the linker may take an inline function that the world cook uses from any file.
    target_compile_options(sage2_engine PRIVATE -fno-exceptions -fno-rtti -Wall -Wextra -Wpedantic -ffp-contract=off)
endif()
target_precompile_headers(sage2_engine PRIVATE <cstdint> <expected> <span> <vector>)
sage2_sanitize(sage2_engine)
target_sources(sage2_engine PRIVATE src/render/reshade_fx.cpp)

if(SAGE2_BUILD_GRAPHICS)
    add_dependencies(sage2_engine sage2_shaders)
    set(SAGE2_VENDOR_INGEST_SOURCES
        "${PROJECT_SOURCE_DIR}/vendor/simdjson/singleheader/simdjson.cpp"
        "${PROJECT_SOURCE_DIR}/vendor/simdutf/src/simdutf.cpp"
        "${PROJECT_SOURCE_DIR}/vendor/fastgltf/src/base64.cpp"
        "${PROJECT_SOURCE_DIR}/vendor/fastgltf/src/crc32.cpp"
        "${PROJECT_SOURCE_DIR}/vendor/fastgltf/src/io.cpp"
        "${PROJECT_SOURCE_DIR}/vendor/fastgltf/src/parser.cpp"
        "${PROJECT_SOURCE_DIR}/vendor/fastgltf/src/uri.cpp"
        "${PROJECT_SOURCE_DIR}/vendor/fastgltf/src/validate.cpp"
    )
    target_sources(sage2_engine PRIVATE
        src/render/bvh.cpp
        src/render/ingest.cpp
        src/render/renderer.cpp
        "${SAGE2_SHADER_DIR}/sage2_triangle_spv.hpp"
        "${SAGE2_SHADER_DIR}/sage2_lookdev_spv.hpp"
        ${SAGE2_VENDOR_INGEST_SOURCES}
    )
    target_include_directories(sage2_engine PRIVATE
        "${SAGE2_SHADER_DIR}"
        "${PROJECT_SOURCE_DIR}/vendor/fastgltf/include"
        "${PROJECT_SOURCE_DIR}/vendor/simdjson/singleheader"
        "${PROJECT_SOURCE_DIR}/vendor/simdutf/include"
        "${PROJECT_SOURCE_DIR}/vendor/simdutf/src"
        "${PROJECT_SOURCE_DIR}/vendor/stb"
    )
    target_link_libraries(sage2_engine PRIVATE volk::volk GPUOpen::VulkanMemoryAllocator)
    target_compile_definitions(sage2_engine PRIVATE
        SAGE2_WITH_GRAPHICS
        VMA_STATIC_VULKAN_FUNCTIONS=0
        VMA_DYNAMIC_VULKAN_FUNCTIONS=1
        SIMDJSON_EXCEPTIONS=0
        SIMDUTF_FEATURE_BASE64=1
        SIMDUTF_FEATURE_DETECT_ENCODING=0
        SIMDUTF_FEATURE_ASCII=0
        SIMDUTF_FEATURE_LATIN1=0
        SIMDUTF_FEATURE_UTF8=0
        SIMDUTF_FEATURE_UTF16=0
        SIMDUTF_FEATURE_UTF32=0
        SAGE2_SHADER_SOURCE_DIR="${PROJECT_SOURCE_DIR}/shaders"
        SAGE2_SHADER_COMPILER="${SAGE2_SHADER_COMPILER}"
        SAGE2_SPIRV_VAL="${SAGE2_SPIRV_VAL}"
    )
    set_source_files_properties(${SAGE2_VENDOR_INGEST_SOURCES} src/render/ingest.cpp
        PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    if(NOT MSVC)
        target_compile_options(sage2_engine PRIVATE -Wno-missing-field-initializers)
        set_source_files_properties(src/engine.cpp src/render/renderer.cpp src/render/render_graph.cpp src/render/visbuf_pipeline.cpp src/render/hybrid_lighting.cpp src/render/world_renderer.cpp src/render/bloom.cpp src/render/clouds.cpp src/render/ocean.cpp src/render/near_water.cpp src/render/near_spray.cpp src/render/cloth.cpp src/render/hangings.cpp src/render/water_mirror.cpp PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter;-Wno-unused-variable;-Wno-unused-private-field;-Wno-nullability-completeness;-Wno-nullability-extension")
        set_source_files_properties(${SAGE2_VENDOR_INGEST_SOURCES} src/render/ingest.cpp
            PROPERTIES COMPILE_OPTIONS "-w;-include;cstdlib")
    else()
        set_source_files_properties(${SAGE2_VENDOR_INGEST_SOURCES} src/render/ingest.cpp
            PROPERTIES COMPILE_OPTIONS "/w")
    endif()
endif()

if(SAGE2_BUILD_GRAPHICS AND SAGE2_HAS_RESHADE_FX)
    sage2_add_reshade_fx(sage2_engine)
    target_compile_definitions(sage2_engine PRIVATE SAGE2_WITH_RESHADE_FX)
endif()
if(SAGE2_BUILD_GRAPHICS AND NOT MSVC) # as for renderer.cpp, vendored Vulkan headers
    set_source_files_properties(src/render/reshade_fx.cpp PROPERTIES
        COMPILE_OPTIONS "-Wno-nullability-completeness;-Wno-nullability-extension")
endif()
