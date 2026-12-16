// SPDX-License-Identifier: Apache-2.0
#include "../common/window_support.hpp"
#ifdef SAGE2_WITH_SCRIPTING
#include "script_host.hpp"
#endif
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
using sage2::window::Session;

int run_window(int argc, char** argv) {
    bool test = false, lookdevTest = false, showcase = false, playMode = false, playSelfTest = false;
    std::filesystem::path captures = "captures/sdl";
    std::string gltfPath, hdrPath, aotLibPath, manifestPath;
    for (int i = 1; i < argc; ++i) {
        const std::string arg{argv[i]};
        if (arg == "--self-test") test = true;
        else if (arg == "--lookdev-self-test") { lookdevTest = true; showcase = true; }
        else if (arg == "--showcase") showcase = true;
        else if (arg == "--play") { playMode = true; showcase = true; }
        else if (arg == "--play-self-test") { playMode = true; playSelfTest = true; showcase = true; }
        else if (arg == "--aot-lib" && i + 1 < argc) aotLibPath = argv[++i];
        else if (arg == "--manifest" && i + 1 < argc) manifestPath = argv[++i];
        else if (arg == "--capture-dir" && i + 1 < argc) captures = argv[++i];
        else if (arg == "--gltf" && i + 1 < argc) gltfPath = argv[++i];
        else if (arg == "--hdr" && i + 1 < argc) hdrPath = argv[++i];
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    if (!SDL_Vulkan_LoadLibrary(SAGE2_VULKAN_LIBRARY)) throw std::runtime_error(SDL_GetError());
    const char* title = playMode ? "SAGE2 · M3 Playable MarbleCourse (Native AOT + Jolt + Vulkan Path Tracer)"
                      : showcase ? "SAGE2 · M1 Look-Dev Path Tracer (SDL3)"
                                 : "SAGE2 · SDL3 Vulkan player";
    auto window = SDL_CreateWindow(title,
        800, 600, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) throw std::runtime_error(SDL_GetError());
    int result = 0;
    {
        struct PlayLog {
            std::vector<std::string> lines;
            static void SAGE2_CDECL on_log(void* user, Sage2LogLevel, Sage2StringView text) noexcept {
                auto* self = static_cast<PlayLog*>(user);
                if (self) self->lines.emplace_back(text.data, text.len);
                std::printf("player-log: %.*s\n", static_cast<int>(text.len), text.data);
            }
            bool has(const char* s) const {
                return std::find(lines.begin(), lines.end(), s) != lines.end();
            }
        } playLog;
        Session session(&PlayLog::on_log, &playLog);
        VkSurfaceKHR surface{};
        bool attached = false;
        Sage2GameApi game{};
        bool gameRunning = false;
        try {
            Uint32 count{};
            auto extensions = SDL_Vulkan_GetInstanceExtensions(&count);
            if (!extensions) throw std::runtime_error(SDL_GetError());
            session.create(reinterpret_cast<std::uint64_t>(SDL_Vulkan_GetVkGetInstanceProcAddr()),
                           std::vector<const char*>(extensions, extensions + count), test || lookdevTest || playSelfTest);
            const auto instance = reinterpret_cast<VkInstance>(session.info().instance);
            auto attach = [&] {
                if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface)) throw std::runtime_error(SDL_GetError());
                session.check(session.graphics.attach_surface(session.engine, reinterpret_cast<std::uint64_t>(surface)), "attach SDL surface");
                attached = true;
            };
            auto detach = [&] {
                if (attached) session.check(session.graphics.detach_surface(session.engine), "detach SDL surface");
                attached = false;
                if (surface) SDL_Vulkan_DestroySurface(instance, surface, nullptr);
                surface = {};
            };
            attach();
            if (showcase) {
                const Sage2StringView gv{gltfPath.empty() ? nullptr : gltfPath.data(), static_cast<std::uint32_t>(gltfPath.size()), 0};
                const Sage2StringView hv{hdrPath.empty() ? nullptr : hdrPath.data(), static_cast<std::uint32_t>(hdrPath.size()), 0};
                session.check(session.lookdev.load_showcase(session.engine, gv, hv), "load showcase");
            }
            if (playMode) {
#ifdef SAGE2_WITH_SCRIPTING
                if (sage2::player::coreclr_loaded()) throw std::runtime_error("Playable AOT runtime must start without CoreCLR");
                if (!manifestPath.empty()) {
                    std::uint32_t loaded = 0;
                    session.check(session.gameplay.manifest_load(session.engine,
                        {manifestPath.data(), static_cast<std::uint32_t>(manifestPath.size()), 0}, &loaded), "play manifest_load");
                    if (loaded == 0) throw std::runtime_error("Cooked manifest loaded zero assets");
                }
                if (aotLibPath.empty()) throw std::runtime_error("--play requires --aot-lib <Sage2.SampleGame.dylib>");
                auto* lib = sage2::player::open_library(std::filesystem::absolute(aotLibPath));
                using GetApi = Sage2Result(SAGE2_CDECL*)(std::uint32_t, std::uint32_t, Sage2GameApi*);
                const auto get_api = reinterpret_cast<GetApi>(sage2::player::library_symbol(lib, "sage2_game_get_api"));
                session.check(get_api(SAGE2_ABI_VERSION, sizeof(game), &game), "AOT game get_api");
                session.check(sage2_validate_game_api(&game), "AOT game validate");
                session.check(game.init(&session.gameplay, &session.core, session.engine), "AOT playable init");
                gameRunning = true;
                // Tune camera for clear third-person view of the MarbleCourse arena + Dragon/Glass showcase.
                Sage2Camera cam{};
                if (session.lookdev.camera_get(session.engine, &cam) == SAGE2_OK) {
                    cam.position = {0.2f, 2.55f, 5.15f};
                    cam.yaw_deg = 0.0f;
                    cam.pitch_deg = -20.0f;
                    (void)session.lookdev.camera_set(session.engine, &cam);
                }
                Sage2RenderSettings rs{};
                if (session.lookdev.settings_get(session.engine, &rs) == SAGE2_OK) {
                    rs.rays_per_pixel = 2;
                    rs.bounces_per_ray = 6;
                    rs.accumulate = 0; // Crisp real-time denoised frames while marble moves
                    (void)session.lookdev.settings_set(session.engine, &rs);
                }
#else
                throw std::runtime_error("--play requires SAGE2_BUILD_SCRIPTING=ON");
#endif
            }
            bool running = true;
            unsigned tick = 0, suspended = 0;
            std::vector<float> frameTimes;
            while (running) {
                SDL_Event event{};
                while (SDL_PollEvent(&event)) {
                    if (event.type == SDL_EVENT_QUIT ||
                        (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)) {
                        running = false;
                    } else if (showcase && !lookdevTest && event.type == SDL_EVENT_KEY_DOWN) {
                        const SDL_Keycode k = event.key.key;
                        if (k >= SDLK_1 && k <= SDLK_7) {
                            Sage2RenderSettings rs{};
                            if (session.lookdev.settings_get(session.engine, &rs) == SAGE2_OK) {
                                rs.debug_mode = static_cast<std::uint32_t>(k - SDLK_1);
                                (void)session.lookdev.settings_set(session.engine, &rs);
                            }
                        } else if (k == SDLK_F5) {
                            (void)session.lookdev.reload_shaders(session.engine);
                        } else if (k == SDLK_W || k == SDLK_S || k == SDLK_A || k == SDLK_D || k == SDLK_Q || k == SDLK_E) {
                            Sage2Camera cam{};
                            if (session.lookdev.camera_get(session.engine, &cam) == SAGE2_OK) {
                                const float yaw = cam.yaw_deg * 0.0174532925f;
                                const float fx = std::sin(yaw), fz = -std::cos(yaw);
                                const float rx = std::cos(yaw), rz = std::sin(yaw);
                                constexpr float step = 0.15f;
                                if (k == SDLK_W) { cam.position.x += fx * step; cam.position.z += fz * step; }
                                if (k == SDLK_S) { cam.position.x -= fx * step; cam.position.z -= fz * step; }
                                if (k == SDLK_D) { cam.position.x += rx * step; cam.position.z += rz * step; }
                                if (k == SDLK_A) { cam.position.x -= rx * step; cam.position.z -= rz * step; }
                                if (k == SDLK_E) cam.position.y += step;
                                if (k == SDLK_Q) cam.position.y -= step;
                                (void)session.lookdev.camera_set(session.engine, &cam);
                            }
                        }
                    }
                }
                ++tick;
                if (playMode && gameRunning) {
                    Sage2InputState inp{};
                    if (playSelfTest) {
                        inp.move_x = (tick >= 12 && tick <= 82) ? 1.0f : 0.0f;
                        inp.buttons = (tick == 28) ? SAGE2_INPUT_BTN_JUMP : 0u;
                    } else {
                        const bool* keys = SDL_GetKeyboardState(nullptr);
                        if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT]) inp.move_x += 1.0f;
                        if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT]) inp.move_x -= 1.0f;
                        if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN]) inp.move_y += 1.0f;
                        if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP]) inp.move_y -= 1.0f;
                        if (keys[SDL_SCANCODE_SPACE]) inp.buttons |= SAGE2_INPUT_BTN_JUMP;
                        if (keys[SDL_SCANCODE_R]) inp.buttons |= SAGE2_INPUT_BTN_RESET;
                    }
                    (void)session.gameplay.input_set(session.engine, &inp);
                    constexpr float dt = 1.0f / 60.0f;
                    // Step 2 fixed physics ticks per frame in self-test so marble traverses the full course in ~75 frames.
                    const int substeps = playSelfTest ? 2 : 1;
                    for (int sub = 0; sub < substeps; ++sub) {
                        session.check(session.core.advance_time(session.engine, dt), "play advance_time");
                        session.check(game.update(&session.gameplay, dt), "play update");
                        session.check(game.fixed_update(&session.gameplay, dt), "play fixed_update");
                    }
                }
                if (test && tick == 35) SDL_SetWindowSize(window, 960, 640);
                if (test && tick == 60) SDL_MinimizeWindow(window);
                if (test && tick == 67) SDL_RestoreWindow(window);
                if (test && tick == 90) { detach(); attach(); }
                if (lookdevTest) {
                    if (tick == 20) {
                        Sage2RenderSettings rs{};
                        session.check(session.lookdev.settings_get(session.engine, &rs), "sdl lookdev settings");
                        rs.debug_mode = SAGE2_DEBUG_AABB_HEATMAP;
                        session.check(session.lookdev.settings_set(session.engine, &rs), "sdl aabb heatmap");
                    } else if (tick == 24) {
                        Sage2RenderSettings rs{};
                        session.check(session.lookdev.settings_get(session.engine, &rs), "sdl lookdev settings");
                        rs.debug_mode = SAGE2_DEBUG_TRI_HEATMAP;
                        session.check(session.lookdev.settings_set(session.engine, &rs), "sdl tri heatmap");
                    } else if (tick == 28) {
                        Sage2RenderSettings rs{};
                        session.check(session.lookdev.settings_get(session.engine, &rs), "sdl lookdev settings");
                        rs.debug_mode = SAGE2_DEBUG_LIT;
                        session.check(session.lookdev.settings_set(session.engine, &rs), "sdl lit restore");
                    } else if (tick >= 41 && tick <= 70) {
                        // Moving-camera orbital sequence exercising À-Trous temporal stability,
                        // volumetric height fog, bloom, grazing highlights, and reflections.
                        const float t = static_cast<float>(tick - 41) / 29.0f;
                        const float angle = (t - 0.5f) * 1.4f; // ~80 deg arc around hero
                        Sage2Camera cam{};
                        session.check(session.lookdev.camera_get(session.engine, &cam), "sdl orbit camera");
                        constexpr float radius = 3.9f;
                        cam.position = {std::sin(angle) * radius, 1.25f + 0.25f * std::sin(t * 3.14159f), std::cos(angle) * radius};
                        cam.yaw_deg = -angle * (180.0f / 3.14159265f);
                        cam.pitch_deg = -11.0f;
                        session.check(session.lookdev.camera_set(session.engine, &cam), "sdl orbit camera set");
                        if (tick == 56) {
                            Sage2PostSettings ps{};
                            session.check(session.lookdev.post_get(session.engine, &ps), "sdl post get");
                            ps.auto_exposure = 1;
                            session.check(session.lookdev.post_set(session.engine, &ps), "sdl auto exposure");
                        }
                    }
                }
                int width{}, height{};
                SDL_GetWindowSizeInPixels(window, &width, &height);
                if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) || (test && tick >= 60 && tick < 67)) width = height = 0;
                const bool capture = (test && (tick == 25 || tick == 50 || tick == 110)) ||
                                     (lookdevTest && (tick == 18 || tick == 22 || tick == 26 || tick == 38 ||
                                                      tick == 46 || tick == 58 || tick == 70)) ||
                                     (playSelfTest && (tick == 24 || tick == 66));
                Sage2GraphicsFrame frame{};
                auto status = session.graphics.draw(session.engine, static_cast<std::uint32_t>(width),
                                                    static_cast<std::uint32_t>(height), capture ? 1 : 0, &frame);
                if (status == SAGE2_GRAPHICS_SURFACE_LOST) { detach(); attach(); continue; }
                session.check(status, "SDL draw");
                if (lookdevTest && !frame.skipped) {
                    Sage2LookDevStats st{};
                    if (session.lookdev.stats_get(session.engine, &st) == SAGE2_OK) frameTimes.push_back(st.last_frame_ms);
                }
                if (frame.skipped) ++suspended;
                if (capture && frame.captured_bytes) {
                    std::string fname = std::to_string(tick) + ".ppm";
                    if (lookdevTest) {
                        if (tick == 18) fname = "lit.ppm";
                        else if (tick == 22) fname = "aabb_heatmap.ppm";
                        else if (tick == 26) fname = "tri_heatmap.ppm";
                        else if (tick == 38) fname = "accumulated.ppm";
                        else if (tick == 46) fname = "orbit_0.ppm";
                        else if (tick == 58) fname = "orbit_1.ppm";
                        else if (tick == 70) fname = "orbit_2.ppm";
                    } else if (playSelfTest) {
                        fname = (tick < 45) ? "play_rolling.ppm" : "play_goal.ppm";
                    }
                    session.capture(captures / fname, frame);
                }
                if (playSelfTest && tick >= 76) {
                    const auto ginfo = session.info();
                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("SDL M3 playable validation errors/warnings");
                    if (!playLog.has("marble:goal"))
                        throw std::runtime_error("SDL M3 playable marble did not reach goal sensor");
#ifdef SAGE2_WITH_SCRIPTING
                    if (sage2::player::coreclr_loaded())
                        throw std::runtime_error("SDL M3 playable Native AOT loaded CoreCLR");
#endif
                    std::filesystem::create_directories(captures);
                    if (auto* f = std::fopen((captures / "m3_play_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"goal_reached\":true,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS SDL3 M3 Playable MarbleCourse (Native AOT + Jolt + Vulkan Compute Path Tracer, zero CoreCLR/SQLite/Qt)");
                    running = false;
                }
                if (test && tick >= 120) { session.finish(captures, suspended); running = false; }
                if (lookdevTest && tick >= 72) {
                    const auto ginfo = session.info();
                    Sage2LookDevStats st{};
                    session.check(session.lookdev.stats_get(session.engine, &st), "sdl lookdev stats");
                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("SDL Look-Dev validation errors/warnings");
                    if (st.total_triangles == 0 || st.total_bvh_nodes == 0 || frameTimes.size() < 40)
                        throw std::runtime_error("SDL Look-Dev stats check failed");
                    std::sort(frameTimes.begin(), frameTimes.end());
                    auto pct = [&](double q) {
                        const std::size_t idx = std::min(frameTimes.size() - 1, static_cast<std::size_t>(q * static_cast<double>(frameTimes.size() - 1)));
                        return frameTimes[idx];
                    };
                    unsigned hitches = 0;
                    for (float ms : frameTimes) if (ms > 33.33f) ++hitches;
                    std::filesystem::create_directories(captures);
                    auto* f = std::fopen((captures / "lookdev_result.json").string().c_str(), "w");
                    if (f) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"accumulated\":%llu,\"triangles\":%u,\"bvh_nodes\":%u,\"instances\":%u,\"skybox\":[%u,%u],\"p50_ms\":%.3f,\"p95_ms\":%.3f,\"p99_ms\":%.3f,\"max_ms\":%.3f,\"hitches_over_33ms\":%u,\"vma_bytes\":%llu,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            static_cast<unsigned long long>(st.accumulated_frames), st.total_triangles, st.total_bvh_nodes,
                            st.active_instances, st.skybox_width, st.skybox_height,
                            pct(0.50), pct(0.95), pct(0.99), frameTimes.back(), hitches,
                            static_cast<unsigned long long>(ginfo.vma_bytes),
                            static_cast<unsigned long long>(ginfo.validation_errors), static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS SDL3 M1 Look-Dev Showcase (fixed stills, moving-camera orbit, p50/p95/p99)");
                    running = false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
            if (gameRunning) { game.shutdown(&session.gameplay); gameRunning = false; }
            detach();
            session.check(session.graphics.destroy(session.engine), "graphics destroy");
            std::puts("PASS SDL3 Vulkan window and orderly surface/device teardown");
        } catch (const std::exception& e) {
            std::fprintf(stderr, "SDL window: %s\n", e.what());
            result = 1;
            if (gameRunning) { game.shutdown(&session.gameplay); gameRunning = false; }
            if (attached) (void)session.graphics.detach_surface(session.engine);
            if (surface) SDL_Vulkan_DestroySurface(reinterpret_cast<VkInstance>(session.info().instance), surface, nullptr);
            (void)session.graphics.destroy(session.engine);
        }
    }
    SDL_DestroyWindow(window);
    SDL_Vulkan_UnloadLibrary();
    SDL_Quit();
    return result;
}
