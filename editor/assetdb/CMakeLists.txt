# SPDX-License-Identifier: MPL-2.0
# Editor-only SQLite Asset Database and offline deterministic cooker.
# Runtime targets (sage2_engine, sage2_player) MUST NEVER link this library.
find_package(SQLite3 REQUIRED)

add_library(sage2_assetdb STATIC asset_db.cpp)
add_library(SAGE2::AssetDb ALIAS sage2_assetdb)
target_include_directories(sage2_assetdb PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(sage2_assetdb PRIVATE SQLite3::SQLite3)
if(MSVC)
    target_compile_options(sage2_assetdb PRIVATE /W4 /WX)
else()
    target_compile_options(sage2_assetdb PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_executable(sage2_cooker "${PROJECT_SOURCE_DIR}/tools/cooker/main.cpp")
target_link_libraries(sage2_cooker PRIVATE SAGE2::AssetDb)
if(MSVC)
    target_compile_options(sage2_cooker PRIVATE /W4 /WX)
else()
    target_compile_options(sage2_cooker PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
