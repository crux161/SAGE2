// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <sage2/sage2_host_abi.h>
#include <cstdint>
#include <filesystem>
#include <thread>

namespace sage2::player {
// Loaded runtimes/libraries are retained for the process lifetime. In particular
// Native AOT must never be unloaded with dlclose/FreeLibrary after shutdown.
void* open_library(const std::filesystem::path& path);
void* library_symbol(void* library, const char* name);
bool coreclr_loaded();

class CoreClrHost {
public:
    CoreClrHost(const std::filesystem::path& dotnet_root, const std::filesystem::path& host_dll);
    ~CoreClrHost();
    CoreClrHost(const CoreClrHost&) = delete;
    CoreClrHost& operator=(const CoreClrHost&) = delete;
    Sage2Result load(const std::filesystem::path& assembly);
    Sage2Result initialize(const Sage2EngineApi& engine_api, Sage2Engine engine, void* user_override = nullptr);
    Sage2Result unload(std::uint32_t* gc_cycles);
    const Sage2GameApi& game() const noexcept { return game_; }
    const Sage2ScriptHostApi& api() const noexcept { return host_; }
    bool is_initialized() const noexcept { return initialized_; }
private:
    const std::thread::id owner_{std::this_thread::get_id()};
    Sage2ScriptHostApi host_{};
    Sage2GameApi game_{};
    void* active_user_{};
    bool loaded_{};
    bool initialized_{};
};
} // namespace sage2::player
