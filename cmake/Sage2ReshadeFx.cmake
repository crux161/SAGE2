# ReShade FX compiler (vendor/reshade, BSD-3-Clause): only the portable effect compiler is built.
option(SAGE2_ENABLE_RESHADE_FX "Compile and run ReShade .fx effects in the render graph" ON)
set(SAGE2_HAS_RESHADE_FX OFF)
set(SAGE2_RESHADE_SOURCE "${PROJECT_SOURCE_DIR}/vendor/reshade/source")
if(NOT SAGE2_ENABLE_RESHADE_FX)
    message(STATUS "ReShade FX: disabled (SAGE2_ENABLE_RESHADE_FX=OFF)")
elseif(NOT EXISTS "${SAGE2_RESHADE_SOURCE}/effect_parser_stmt.cpp")
    message(STATUS "ReShade FX: disabled, vendor/reshade is not checked out (git submodule update --init vendor/reshade)")
else()
    find_path(SAGE2_SPIRV_HEADERS spirv.hpp
        HINTS "${PROJECT_SOURCE_DIR}/vendor/reshade/deps/spirv/include/spirv/unified1"
        PATHS "$ENV{VULKAN_SDK}/include" "$ENV{VULKAN_SDK}/Include" /usr/local/include /opt/homebrew/include
        PATH_SUFFIXES spirv/unified1
        DOC "Directory with spirv.hpp and GLSL.std.450.h")
    if(SAGE2_SPIRV_HEADERS AND EXISTS "${SAGE2_SPIRV_HEADERS}/GLSL.std.450.h")
        set(SAGE2_HAS_RESHADE_FX ON)
        message(STATUS "ReShade FX: enabled, SPIR-V headers in ${SAGE2_SPIRV_HEADERS}")
    else()
        message(STATUS "ReShade FX: disabled, spirv.hpp and GLSL.std.450.h not found (set SAGE2_SPIRV_HEADERS)")
    endif()
endif()

# Adds the compiler to `target`, which keeps its own exception and RTTI flags: the engine builds
# it without either, the headless test with both. Call it from the directory that owns the target,
# because source properties are scoped to it.
function(sage2_add_reshade_fx target)
    set(shim "${PROJECT_SOURCE_DIR}/engine/src/render/reshade_shim")
    set(sources "${shim}/open_guard.cpp")
    foreach(name lexer preprocessor expression symbol_table parser_exp parser_stmt codegen_spirv)
        list(APPEND sources "${SAGE2_RESHADE_SOURCE}/effect_${name}.cpp")
    endforeach()
    target_sources(${target} PRIVATE ${sources} "${PROJECT_SOURCE_DIR}/engine/src/render/reshade_fx_compile.cpp")
    target_include_directories(${target} SYSTEM PRIVATE "${SAGE2_RESHADE_SOURCE}")
    target_include_directories(${target} PRIVATE "${shim}")
    set(includes "${SAGE2_SPIRV_HEADERS}")
    if(APPLE) # no <malloc.h>
        list(APPEND includes "${shim}/apple")
    endif()
    if(MSVC)
        set(quiet /w)
        set(force "/FI${shim}/open_guard.hpp")
    else()
        set(quiet -w -Wno-narrowing -O2)
        set(force "-include;${shim}/open_guard.hpp")
    endif()
    # Upstream asserts on states that malformed effects can reach; those must be log lines, not aborts.
    set_source_files_properties(${sources} PROPERTIES SKIP_PRECOMPILE_HEADERS ON
        INCLUDE_DIRECTORIES "${includes}" COMPILE_DEFINITIONS NDEBUG COMPILE_OPTIONS "${quiet}")
    set_source_files_properties("${SAGE2_RESHADE_SOURCE}/effect_preprocessor.cpp" PROPERTIES
        COMPILE_DEFINITIONS "NDEBUG;SAGE2_FX_GUARD_OPENS" COMPILE_OPTIONS "${quiet};${force}")
endfunction()
