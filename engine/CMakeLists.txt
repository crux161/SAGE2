add_library(sage2_engine SHARED src/engine.cpp)
add_library(SAGE2::Engine ALIAS sage2_engine)
target_include_directories(sage2_engine PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(sage2_engine PRIVATE EnTT::EnTT unordered_dense::unordered_dense Threads::Threads)
target_compile_definitions(sage2_engine PRIVATE SAGE2_ENGINE_BUILD ENTT_USE_ATOMIC)
set_target_properties(sage2_engine PROPERTIES
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
# These restrictions belong to this target only. Qt and third-party targets
# must never inherit them through global options or a public interface.
if(MSVC)
    target_compile_options(sage2_engine PRIVATE /EHs-c- /D_HAS_EXCEPTIONS=0 /GR- /W4)
else()
    target_compile_options(sage2_engine PRIVATE -fno-exceptions -fno-rtti -Wall -Wextra -Wpedantic)
endif()
target_precompile_headers(sage2_engine PRIVATE <cstdint> <expected> <span> <vector>)
sage2_sanitize(sage2_engine)
