// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <sage2/sage2_atmosphere_abi.h>
#include <sage2/sage2_gameplay_abi.h>
#include <sage2/sage2_graphics_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#include <sage2/sage2_overlay_abi.h>
#include <sage2/sage2_spline_abi.h>
#include <sage2/sage2_telemetry_abi.h>
#include <sage2/sage2_viewport_abi.h>
#include <sage2/sage2_visbuf_abi.h>
#include <sage2/sage2_lighting_abi.h>
#include <sage2/sage2_scene_abi.h>
#include <sage2/sage2_world_abi.h>
#include <sage2/sage2_fields_abi.h>
#include <sage2/sage2_fx_abi.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>
namespace sage2::window {
struct Session {
    Sage2EngineApi core{};
    Sage2GraphicsApi graphics{};
    Sage2LookDevApi lookdev{};
    Sage2GameplayApi gameplay{};
    Sage2ViewportApi viewport{};
    Sage2AtmosphereApi atmosphere{};
    Sage2SplineApi spline{};
    Sage2OverlayApi overlay{};
    Sage2TelemetryApi telemetry{};
    Sage2VisBufApi visbuf{};
    Sage2LightingApi lighting{};
    Sage2SceneApi scene{};
    Sage2WorldApi world{};
    Sage2FieldsApi fields{};
    Sage2FxApi fx{};
    Sage2Engine engine{};
    Session(void (SAGE2_CDECL *callback)(void*, Sage2LogLevel, Sage2StringView) = &log, void* user = nullptr,
            std::uint32_t max_entities=256,std::uint32_t max_assets=256) {
        check(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core), "core API");
        check(sage2_get_graphics_api(SAGE2_GRAPHICS_ABI_VERSION, sizeof(graphics), &graphics), "graphics API");
        check(sage2_get_lookdev_api(SAGE2_LOOKDEV_ABI_VERSION, sizeof(lookdev), &lookdev), "lookdev API");
        check(sage2_get_gameplay_api(SAGE2_GAMEPLAY_ABI_VERSION, sizeof(gameplay), &gameplay), "gameplay API");
        check(sage2_get_viewport_api(SAGE2_VIEWPORT_ABI_VERSION, sizeof(viewport), &viewport), "viewport API");
        check(sage2_get_atmosphere_api(SAGE2_ATMOSPHERE_ABI_VERSION, sizeof(atmosphere), &atmosphere), "atmosphere API");
        check(sage2_get_spline_api(SAGE2_SPLINE_ABI_VERSION, sizeof(spline), &spline), "spline API");
        check(sage2_get_overlay_api(SAGE2_OVERLAY_ABI_VERSION, sizeof(overlay), &overlay), "overlay API");
        check(sage2_get_telemetry_api(SAGE2_TELEMETRY_ABI_VERSION, sizeof(telemetry), &telemetry), "telemetry API");
        check(sage2_get_visbuf_api(SAGE2_VISBUF_ABI_VERSION, sizeof(visbuf), &visbuf), "visbuf API");
        check(sage2_get_lighting_api(SAGE2_LIGHTING_ABI_VERSION, sizeof(lighting), &lighting), "lighting API");
        check(sage2_get_scene_api(SAGE2_SCENE_ABI_VERSION,sizeof(scene),&scene), "scene import API");
        check(sage2_get_world_api(SAGE2_WORLD_ABI_VERSION, sizeof(world), &world), "world API");
        check(sage2_get_fields_api(SAGE2_FIELDS_ABI_VERSION, sizeof(fields), &fields), "fields API");
        check(sage2_get_fx_api(SAGE2_FX_ABI_VERSION, sizeof(fx), &fx), "fx API");
        const Sage2EngineConfig config{SAGE2_ABI_VERSION, sizeof(config), max_entities, max_assets, callback, user};
        check(core.create(&config, &engine), "engine create");
    }
    ~Session() { if (engine) (void)core.destroy(engine); }
    static void SAGE2_CDECL log(void*, Sage2LogLevel, Sage2StringView text) noexcept {
        std::printf("engine: %.*s\n", static_cast<int>(text.len), text.data);
    }
    void check(Sage2Result result, const char* operation) const {
        if (result == SAGE2_OK) return;
        Sage2GraphicsInfo info{};
        if (engine && graphics.info) (void)graphics.info(engine, &info);
        throw std::runtime_error(std::string(operation)+": status "+std::to_string(result)+" "+info.diagnostic);
    }
    void create(std::uint64_t proc, const std::vector<const char*>& names, bool validation) {
        std::vector<Sage2StringView> extensions;
        for (auto name : names) extensions.push_back({name, static_cast<std::uint32_t>(std::strlen(name)), 0});
        const Sage2GraphicsConfig config{SAGE2_GRAPHICS_ABI_VERSION, sizeof(config), proc, extensions.data(),
                                       static_cast<std::uint32_t>(extensions.size()), validation ? 1u : 0u};
        check(graphics.create(engine, &config), "graphics create");
        auto details = info();
        std::printf("Vulkan device=%s api=%u.%u.%u dynamic=%u sync2=%u runtime-array=%u partially-bound=%u nonuniform=%u portability=%u/%u validation=%u/%u\n",
            details.device_name, details.api_version>>22, (details.api_version>>12)&1023, details.api_version&4095,
            details.dynamic_rendering, details.synchronization2, details.runtime_descriptor_array, details.partially_bound,
            details.nonuniform_sampled_images, details.portability_enumeration, details.portability_subset, details.validation_enabled, details.sync_validation);
    }
    Sage2GraphicsInfo info() const { Sage2GraphicsInfo result{}; check(graphics.info(engine, &result), "graphics info"); return result; }
    void capture(const std::filesystem::path& path, const Sage2GraphicsFrame& frame) const {
        std::uint32_t count{}; check(graphics.read_pixels(engine, nullptr, 0, &count), "capture size");
        if (count != frame.width*frame.height*4 || !count) throw std::runtime_error("capture dimensions mismatch");
        std::vector<std::uint8_t> rgba(count); check(graphics.read_pixels(engine, rgba.data(), count, &count), "capture pixels");
        std::filesystem::create_directories(path.parent_path());
        auto file = std::fopen(path.string().c_str(), "wb");
        if (!file) throw std::runtime_error("cannot create capture");
        std::fprintf(file, "P6\n%u %u\n255\n", frame.width, frame.height);
        for (std::size_t pixel=0; pixel<rgba.size(); pixel+=4) std::fwrite(rgba.data()+pixel, 1, 3, file);
        std::fclose(file);
        std::printf("CAPTURE %s %ux%u draws=%u\n", path.string().c_str(), frame.width, frame.height, frame.draw_count);
    }
    void finish(const std::filesystem::path& dir, unsigned suspended) const {
        auto s=info();
        std::uint32_t entities{}, assets{};
        check(graphics.scene_items(engine, nullptr, 0, &entities), "scene snapshot");
        check(graphics.asset_items(engine, nullptr, 0, &assets), "asset snapshot");
        std::printf("RESULT frames=%llu draws=%llu rebuilds=%llu attaches=%llu suspended=%u errors=%llu warnings=%llu entities=%u assets=%u vma=%llu\n",
            static_cast<unsigned long long>(s.frames), static_cast<unsigned long long>(s.draw_calls),
            static_cast<unsigned long long>(s.swapchain_rebuilds), static_cast<unsigned long long>(s.surface_attaches), suspended,
            static_cast<unsigned long long>(s.validation_errors), static_cast<unsigned long long>(s.validation_warnings), entities, assets,
            static_cast<unsigned long long>(s.vma_bytes));
        if (s.frames<70 || s.draw_calls != s.frames*2 || s.swapchain_rebuilds<3 || s.surface_attaches<2 ||
            !suspended || s.validation_errors || s.validation_warnings || entities!=2 || assets!=5 || !s.vma_bytes)
            throw std::runtime_error("live-window gate counters failed");
        std::filesystem::create_directories(dir);
        auto file=std::fopen((dir/"result.json").string().c_str(), "w");
        if (!file) throw std::runtime_error("cannot create gate report");
        std::fprintf(file,"{\"device\":\"%s\",\"frames\":%llu,\"draws\":%llu,\"rebuilds\":%llu,\"attaches\":%llu,\"suspended\":%u,\"validation_errors\":%llu,\"validation_warnings\":%llu,\"entities\":%u,\"assets\":%u}\n",
            s.device_name, static_cast<unsigned long long>(s.frames), static_cast<unsigned long long>(s.draw_calls),
            static_cast<unsigned long long>(s.swapchain_rebuilds), static_cast<unsigned long long>(s.surface_attaches), suspended,
            static_cast<unsigned long long>(s.validation_errors), static_cast<unsigned long long>(s.validation_warnings), entities, assets);
        std::fclose(file);
    }
};
}
