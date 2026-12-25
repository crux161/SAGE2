if(CMAKE_CROSSCOMPILING)
    message(FATAL_ERROR "M0.2 qualifies native-host builds only; .NET AOT cross-publishing is not configured")
endif()
find_program(SAGE2_DOTNET NAMES dotnet HINTS "${PROJECT_SOURCE_DIR}/.cache/dotnet" NO_DEFAULT_PATH)
find_program(SAGE2_DOTNET NAMES dotnet REQUIRED)
file(REAL_PATH "${SAGE2_DOTNET}" _dotnet_executable)
get_filename_component(SAGE2_DOTNET_ROOT "${_dotnet_executable}" DIRECTORY)
file(READ "${PROJECT_SOURCE_DIR}/sdk/dotnet-sdk.json" _sdk_manifest)
string(JSON SAGE2_DOTNET_VERSION GET "${_sdk_manifest}" sdk_version)
string(JSON SAGE2_DOTNET_RUNTIME GET "${_sdk_manifest}" runtime_version)
execute_process(COMMAND "${SAGE2_DOTNET}" --version WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    OUTPUT_VARIABLE _sdk_version OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _sdk_status)
if(NOT _sdk_status EQUAL 0 OR NOT _sdk_version STREQUAL SAGE2_DOTNET_VERSION)
    message(FATAL_ERROR "Need .NET SDK ${SAGE2_DOTNET_VERSION}. Run python3 tools/install_dotnet.py or set SAGE2_DOTNET.")
endif()
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _processor)
if(_processor MATCHES "^(arm64|aarch64)$")
    set(_arch arm64)
elseif(_processor MATCHES "^(x86_64|amd64)$")
    set(_arch x64)
else()
    message(FATAL_ERROR "M0.2 supports x64/arm64 native hosts")
endif()
if(WIN32)
    set(SAGE2_RUNTIME_ID "win-${_arch}")
    set(_nethost_filename nethost.lib)
    set(SAGE2_AOT_FILENAME Sage2.SampleGame.dll)
    set(SAGE2_AOT_PROBE_FILENAME Sage2.AbiProbe.exe)
elseif(APPLE)
    set(SAGE2_RUNTIME_ID "osx-${_arch}")
    set(_nethost_filename libnethost.a)
    set(SAGE2_AOT_FILENAME Sage2.SampleGame.dylib)
    set(SAGE2_AOT_PROBE_FILENAME Sage2.AbiProbe)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(SAGE2_RUNTIME_ID "linux-${_arch}")
    set(_nethost_filename libnethost.a)
    set(SAGE2_AOT_FILENAME Sage2.SampleGame.so)
    set(SAGE2_AOT_PROBE_FILENAME Sage2.AbiProbe)
else()
    message(FATAL_ERROR "M0.2 supports Windows, macOS and Linux")
endif()
set(SAGE2_HOSTING_NATIVE "${SAGE2_DOTNET_ROOT}/packs/Microsoft.NETCore.App.Host.${SAGE2_RUNTIME_ID}/${SAGE2_DOTNET_RUNTIME}/runtimes/${SAGE2_RUNTIME_ID}/native")
set(SAGE2_NETHOST "${SAGE2_HOSTING_NATIVE}/${_nethost_filename}")
if(NOT EXISTS "${SAGE2_NETHOST}" OR NOT EXISTS "${SAGE2_HOSTING_NATIVE}/hostfxr.h")
    message(FATAL_ERROR "Native hosting pack is missing: ${SAGE2_HOSTING_NATIVE}")
endif()
set(SAGE2_MANAGED_DIR "${PROJECT_BINARY_DIR}/managed")
file(GLOB_RECURSE _managed_sources CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/sdk/csharp/*.cs" "${PROJECT_SOURCE_DIR}/sdk/csharp/*.csproj"
    "${PROJECT_SOURCE_DIR}/sdk/csharp/*.props" "${PROJECT_SOURCE_DIR}/sdk/csharp/*.lock.json")
# A deleted source is not newer than anything, so the list of names is an input of its own.
set(_managed_list "${PROJECT_BINARY_DIR}/managed-sources.txt")
file(CONFIGURE OUTPUT "${_managed_list}" CONTENT "${_managed_sources}" @ONLY)
add_custom_command(OUTPUT "${SAGE2_MANAGED_DIR}/complete.stamp"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/build_managed.py"
        --dotnet "${SAGE2_DOTNET}" --build "${PROJECT_BINARY_DIR}" --rid "${SAGE2_RUNTIME_ID}"
    DEPENDS ${_managed_sources} "${_managed_list}" "${PROJECT_SOURCE_DIR}/global.json" "${PROJECT_SOURCE_DIR}/NuGet.Config"
        "${PROJECT_SOURCE_DIR}/sdk/dotnet-sdk.json" "${PROJECT_SOURCE_DIR}/tools/build_managed.py"
    BYPRODUCTS "${SAGE2_MANAGED_DIR}/host/Sage2.Host.dll"
        "${SAGE2_MANAGED_DIR}/host/Sage2.Host.runtimeconfig.json"
        "${SAGE2_MANAGED_DIR}/abi-probe/Sage2.AbiProbe.dll"
        "${SAGE2_MANAGED_DIR}/game-v1/Sage2.SampleGame.dll"
        "${SAGE2_MANAGED_DIR}/game-v2/Sage2.SampleGame.dll"
        "${SAGE2_MANAGED_DIR}/game-bad-abi/Sage2.SampleGame.dll"
        "${SAGE2_MANAGED_DIR}/aot/${SAGE2_AOT_FILENAME}"
        "${SAGE2_MANAGED_DIR}/abi-probe-aot/${SAGE2_AOT_PROBE_FILENAME}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" VERBATIM
    COMMENT "Building pinned .NET 10 SDK projects and Native AOT (locked restore)")
# What new projects are made from: packages, the starter template and its locks.
set(SAGE2_SDK_DIR "${PROJECT_BINARY_DIR}/sdk")
file(GLOB_RECURSE _template_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/templates/*")
set(_template_list "${PROJECT_BINARY_DIR}/template-sources.txt")
file(CONFIGURE OUTPUT "${_template_list}" CONTENT "${_template_sources}" @ONLY)
add_custom_command(OUTPUT "${SAGE2_SDK_DIR}/sdk.json"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/build_sdk.py"
        --dotnet "${SAGE2_DOTNET}" --output "${SAGE2_SDK_DIR}" --rid "${SAGE2_RUNTIME_ID}"
    # The locks are made from the compiler packages that the managed build restores first.
    DEPENDS "${SAGE2_MANAGED_DIR}/complete.stamp" ${_template_sources} "${_template_list}" "${PROJECT_SOURCE_DIR}/tools/build_sdk.py"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" VERBATIM
    COMMENT "Building the SAGE2 SDK folder for standalone projects")
add_custom_target(sage2_sdk ALL DEPENDS "${SAGE2_SDK_DIR}/sdk.json")
add_custom_target(sage2_managed ALL DEPENDS "${SAGE2_MANAGED_DIR}/complete.stamp")
message(STATUS "SAGE2 scripting: SDK ${_sdk_version}, runtime ${SAGE2_DOTNET_RUNTIME}, RID ${SAGE2_RUNTIME_ID}")
