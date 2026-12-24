# Default biomes: the committed assets/world/default.s2biome, embedded the same way as the props below.
# Sculpted world props: the committed assets/world/props.s2p as a constexpr array, so the
# generator needs no runtime I/O. Regenerate the binary with tools/bake_world_props.py.
set(SAGE2_WORLD_ASSET_DIR "${PROJECT_BINARY_DIR}/world_assets")
add_custom_command(OUTPUT "${SAGE2_WORLD_ASSET_DIR}/sage2_world_props.hpp"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/bake_world_props.py"
        --embed "${PROJECT_SOURCE_DIR}/assets/world/props.s2p" --header "${SAGE2_WORLD_ASSET_DIR}/sage2_world_props.hpp"
    DEPENDS "${PROJECT_SOURCE_DIR}/assets/world/props.s2p" "${PROJECT_SOURCE_DIR}/tools/bake_world_props.py" VERBATIM)
add_custom_command(OUTPUT "${SAGE2_WORLD_ASSET_DIR}/sage2_world_biomes.hpp"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/embed_text.py"
        "${PROJECT_SOURCE_DIR}/assets/world/default.s2biome" "${SAGE2_WORLD_ASSET_DIR}/sage2_world_biomes.hpp" --name world_biomes
    DEPENDS "${PROJECT_SOURCE_DIR}/assets/world/default.s2biome" "${PROJECT_SOURCE_DIR}/tools/embed_text.py" VERBATIM)
add_custom_target(sage2_world_assets DEPENDS "${SAGE2_WORLD_ASSET_DIR}/sage2_world_props.hpp" "${SAGE2_WORLD_ASSET_DIR}/sage2_world_biomes.hpp")
# For every target that compiles engine/src/world/prop_blob.cpp or biome_graph.cpp.
function(sage2_use_world_assets target)
    add_dependencies(${target} sage2_world_assets)
    target_include_directories(${target} PRIVATE "${PROJECT_BINARY_DIR}/world_assets")
endfunction()
