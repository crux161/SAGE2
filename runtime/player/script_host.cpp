// SPDX-License-Identifier: Apache-2.0
#include "script_host.hpp"
#include <nethost.h>
#include <hostfxr.h>
#include <coreclr_delegates.h>
#include <cstdio>
#include <stdexcept>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/dyld.h>
#else
#include <dlfcn.h>
#include <link.h>
#endif

namespace sage2::player {
namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}
void* open_library(const std::filesystem::path& path) {
#if defined(_WIN32)
    auto* library = reinterpret_cast<void*>(LoadLibraryW(path.c_str()));
#else
    auto* library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!library) std::fprintf(stderr, "dlopen: %s\n", dlerror());
#endif
    require(library != nullptr, "Cannot load native library");
    return library;
}
void* library_symbol(void* library, const char* name) {
#if defined(_WIN32)
    auto* symbol = reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(library), name));
#else
    auto* symbol = dlsym(library, name);
#endif
    require(symbol != nullptr, "Missing native entry point");
    return symbol;
}
bool coreclr_loaded() {
#if defined(_WIN32)
    return GetModuleHandleW(L"coreclr.dll") != nullptr;
#elif defined(__APPLE__)
    for (std::uint32_t i = 0; i < _dyld_image_count(); ++i) {
        if (std::filesystem::path{_dyld_get_image_name(i)}.filename() == "libcoreclr.dylib") return true;
    }
    return false;
#else
    bool found = false;
    dl_iterate_phdr([](dl_phdr_info* info, size_t, void* user) {
        if (std::filesystem::path{info->dlpi_name}.filename() == "libcoreclr.so") *static_cast<bool*>(user) = true;
        return 0;
    }, &found);
    return found;
#endif
}

CoreClrHost::CoreClrHost(const std::filesystem::path& root, const std::filesystem::path& dll) {
    const auto native_root = root.native();
    const get_hostfxr_parameters find{sizeof(get_hostfxr_parameters), nullptr, native_root.c_str()};
    std::size_t size = 0;
    (void)get_hostfxr_path(nullptr, &size, &find);
    require(size != 0, "nethost could not discover hostfxr in the selected SDK root");
    std::vector<char_t> path(size);
    require(get_hostfxr_path(path.data(), &size, &find) == 0, "nethost get_hostfxr_path failed");
    auto* library = open_library(path.data());
    const auto init = reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(
        library_symbol(library, "hostfxr_initialize_for_runtime_config"));
    const auto get_delegate = reinterpret_cast<hostfxr_get_runtime_delegate_fn>(
        library_symbol(library, "hostfxr_get_runtime_delegate"));
    const auto close = reinterpret_cast<hostfxr_close_fn>(library_symbol(library, "hostfxr_close"));
    const auto config = dll.parent_path() / "Sage2.Host.runtimeconfig.json";
    const hostfxr_initialize_parameters parameters{sizeof(hostfxr_initialize_parameters), nullptr, native_root.c_str()};
    hostfxr_handle context{};
    const auto initialized = init(config.c_str(), &parameters, &context);
    require(initialized >= 0 && context, "hostfxr runtime configuration initialization failed");
    void* load_pointer{};
    void* get_pointer{};
    const auto load_result = get_delegate(context, hdt_load_assembly, &load_pointer);
    const auto function_result = get_delegate(context, hdt_get_function_pointer, &get_pointer);
    const auto close_result = close(context); // Closes the hosting context, not CoreCLR.
    require(load_result == 0 && function_result == 0 && close_result == 0, "hostfxr runtime delegates failed");
    const auto load = reinterpret_cast<load_assembly_fn>(load_pointer);
    const auto get_function = reinterpret_cast<get_function_pointer_fn>(get_pointer);
    const auto bindings = dll.parent_path() / "Sage2.Bindings.dll";
    // Unlike load_assembly_and_get_function_pointer's component ALC, these
    // delegates explicitly load the stable bootstrap/contracts into Default.
    require(load(bindings.c_str(), nullptr, nullptr) == 0, "Cannot load default-ALC bindings");
    require(load(dll.c_str(), nullptr, nullptr) == 0, "Cannot load default-ALC bootstrapper");
#if defined(_WIN32)
    const char_t* type = L"Sage2.Host.Bootstrap, Sage2.Host";
    const char_t* method = L"GetApi";
#else
    const char_t* type = "Sage2.Host.Bootstrap, Sage2.Host";
    const char_t* method = "GetApi";
#endif
    void* entry{};
    require(get_function(type, method, UNMANAGEDCALLERSONLY_METHOD, nullptr, nullptr, &entry) == 0,
            "Cannot resolve Cdecl managed bootstrap entry point");
    using GetHostApi = Sage2Result(SAGE2_CDECL*)(std::uint32_t, std::uint32_t, Sage2ScriptHostApi*);
    const auto get_api = reinterpret_cast<GetHostApi>(entry);
    require(get_api(99, sizeof(host_), &host_) == SAGE2_ERROR_ABI_VERSION && host_.abi_version == 0,
            "Host ABI version guard failed");
    require(get_api(SAGE2_HOST_ABI_VERSION, 8, &host_) == SAGE2_ERROR_BUFFER_SIZE && host_.abi_version == 0,
            "Host ABI size guard failed");
    require(get_api(SAGE2_HOST_ABI_VERSION, sizeof(host_), &host_) == SAGE2_OK,
            "Host must be initialized in the default AssemblyLoadContext");
    require(host_.abi_version == SAGE2_HOST_ABI_VERSION && host_.struct_size == sizeof(host_) &&
            host_.load && host_.unload && host_.stats, "Invalid host function table");
    std::puts("CoreCLR initialized via nethost/hostfxr; bootstrap and bindings verified in Default ALC");
}
CoreClrHost::~CoreClrHost() {
    if (loaded_) { std::uint32_t ignored{}; (void)unload(&ignored); }
}
Sage2Result CoreClrHost::load(const std::filesystem::path& assembly) {
    if (std::this_thread::get_id() != owner_) return SAGE2_ERROR_THREAD;
    const auto utf8 = assembly.u8string();
    if (utf8.size() > UINT32_MAX) return SAGE2_ERROR_ARGUMENT;
    const Sage2StringView path{reinterpret_cast<const char*>(utf8.data()), static_cast<std::uint32_t>(utf8.size()), 0};
    const auto result = host_.load(path, &game_);
    if (result == SAGE2_OK) {
        loaded_ = true;
        return sage2_validate_game_api(&game_);
    }
    return result;
}
Sage2Result CoreClrHost::initialize(const Sage2EngineApi& engine_api, Sage2Engine engine, void* user_override) {
    if (std::this_thread::get_id() != owner_) return SAGE2_ERROR_THREAD;
    if (!loaded_ || initialized_) return SAGE2_HOST_ERROR_STATE;
    active_user_ = user_override ? user_override : game_.user_data;
    const auto result = game_.init(active_user_, &engine_api, engine);
    // Even failed init must be quiesced/cleaned before releasing its ALC.
    initialized_ = true;
    return result;
}
Sage2Result CoreClrHost::unload(std::uint32_t* gc_cycles) {
    if (std::this_thread::get_id() != owner_) return SAGE2_ERROR_THREAD;
    if (!gc_cycles) return SAGE2_ERROR_ARGUMENT;
    if (initialized_) game_.shutdown(active_user_);
    active_user_ = nullptr;
    initialized_ = false;
    game_ = {}; // Critical handshake: no native pointer into the game survives.
    loaded_ = false;
    return host_.unload(&game_, gc_cycles);
}
} // namespace sage2::player
