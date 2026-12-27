# SPDX-License-Identifier: Apache-2.0
# Trial steps 3 and 4. A project of its own: it compiles copies of the engine files it needs and
# changes nothing in the engine. build.py configures it.
cmake_minimum_required(VERSION 3.25)
project(voxel_dig_scene LANGUAGES C CXX)
set(VOXEL_DIG_LIBRARY "" CACHE FILEPATH "The library that build.py made")
option(DIG_SANITIZE "AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(NOT VOXEL_DIG_LIBRARY)
    message(FATAL_ERROR "Set VOXEL_DIG_LIBRARY, or run build.py")
endif()
get_filename_component(SAGE2 "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
find_package(Threads REQUIRED)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The same Jolt files and flags as engine/CMakeLists.txt.
set(JOLT "${SAGE2}/vendor/Jolt/Jolt")
file(GLOB_RECURSE JOLT_SOURCES "${JOLT}/AABBTree/*.cpp" "${JOLT}/Core/*.cpp" "${JOLT}/Geometry/*.cpp" "${JOLT}/Math/*.cpp"
    "${JOLT}/Physics/*.cpp" "${JOLT}/Skeleton/*.cpp" "${JOLT}/TriangleSplitter/*.cpp")
list(APPEND JOLT_SOURCES "${JOLT}/ObjectStream/SerializableObject.cpp" "${JOLT}/RegisterTypes.cpp")
set(ENGINE_SOURCES "${SAGE2}/engine/src/physics.cpp" "${SAGE2}/engine/src/core/jobs.cpp"
    "${SAGE2}/engine/src/render/bvh.cpp" "${SAGE2}/engine/src/render/cluster_dag.cpp")
add_library(engine_parts OBJECT ${ENGINE_SOURCES} ${JOLT_SOURCES})
set_source_files_properties(${JOLT_SOURCES} "${SAGE2}/engine/src/physics.cpp" PROPERTIES COMPILE_OPTIONS "-w")
target_include_directories(engine_parts SYSTEM PUBLIC "${SAGE2}/vendor/Jolt" "${SAGE2}/vendor/entt/src" "${SAGE2}/vendor/unordered_dense/include")
target_include_directories(engine_parts PUBLIC "${SAGE2}/engine/src" "${SAGE2}/include" "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_compile_definitions(engine_parts PUBLIC ENTT_USE_ATOMIC JPH_DOUBLE_PRECISION)
target_compile_options(engine_parts PUBLIC -fno-exceptions -fno-rtti)
target_link_libraries(engine_parts PUBLIC Threads::Threads)
if(DIG_SANITIZE)
    target_compile_options(engine_parts PUBLIC -fsanitize=address,undefined -fno-sanitize-recover=all)
    target_link_options(engine_parts PUBLIC -fsanitize=address,undefined)
endif()

add_library(chunk_mesh OBJECT chunk_mesh.cpp)
target_compile_options(chunk_mesh PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(chunk_mesh PUBLIC engine_parts "${VOXEL_DIG_LIBRARY}")
get_filename_component(VOXEL_DIG_DIR "${VOXEL_DIG_LIBRARY}" DIRECTORY)
foreach(program show_test measure)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${program}.cpp")
        add_executable(${program} ${program}.cpp)
        target_compile_options(${program} PRIVATE -Wall -Wextra -Wpedantic -Werror)
        target_link_libraries(${program} PRIVATE chunk_mesh engine_parts) # objects, so no archiver is involved
        set_target_properties(${program} PROPERTIES BUILD_RPATH "${VOXEL_DIG_DIR}")
    endif()
endforeach()
