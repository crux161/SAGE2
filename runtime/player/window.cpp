// SPDX-License-Identifier: Apache-2.0
#include "../common/mac_restore.hpp"
#include "../common/window_support.hpp"
#include "../common/fx_support.hpp"
#include "../common/fixed_step.hpp"
#ifdef SAGE2_WITH_SCRIPTING
#include "script_host.hpp"
#endif
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <thread>
using sage2::window::Session;

int run_window(int argc, char** argv) {
    bool test = false, lookdevTest = false, showcase = false, playMode = false, playSelfTest = false, playClockTest = false, m4SelfTest = false, m5SelfTest = false, m6SelfTest = false, m7SelfTest = false;
    std::filesystem::path captures = "captures/sdl";
    std::string gltfPath, hdrPath, aotLibPath, manifestPath, fontPath, fxList;
    for (int i = 1; i < argc; ++i) {
        const std::string arg{argv[i]};
        if (arg == "--self-test") test = true;
        else if (arg == "--lookdev-self-test") { lookdevTest = true; showcase = true; }
        else if (arg == "--showcase") showcase = true;
        else if (arg == "--play") { playMode = true; showcase = true; }
        else if (arg == "--play-self-test") { playMode = true; playSelfTest = true; showcase = true; }
        else if (arg == "--play-clock-test") { playMode = true; playClockTest = true; showcase = true; }
        else if (arg == "--m4-self-test") { m4SelfTest = true; showcase = true; }
        else if (arg == "--m5-self-test") { m5SelfTest = true; showcase = true; }
        else if (arg == "--m6-self-test") { m6SelfTest = true; }
        else if (arg == "--m7-self-test") { m7SelfTest = true; }
        else if (arg == "--aot-lib" && i + 1 < argc) aotLibPath = argv[++i];
        else if (arg == "--manifest" && i + 1 < argc) manifestPath = argv[++i];
        else if (arg == "--font" && i + 1 < argc) fontPath = argv[++i];
        else if (arg == "--capture-dir" && i + 1 < argc) captures = argv[++i];
        else if (arg == "--gltf" && i + 1 < argc) gltfPath = argv[++i];
        else if (arg == "--hdr" && i + 1 < argc) hdrPath = argv[++i];
        else if (arg == "--fx" && i + 1 < argc) fxList = argv[++i];
    }
    if (!fxList.empty() && !test && !m6SelfTest && !m7SelfTest) showcase = true; // the plain preview has no post-processing to hook
    sage2::window::ignore_saved_windows();
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    if (!SDL_Vulkan_LoadLibrary(SAGE2_VULKAN_LIBRARY)) throw std::runtime_error(SDL_GetError());
    const char* title = m7SelfTest ? "SAGE2 · M7 Toggleable Hybrid Lighting, Rain Puddles & RT GI (SDL3)"
                      : m6SelfTest ? "SAGE2 · M6 GPU-Driven 20M-Poly Visibility Buffer & Pagoda Courtyard (SDL3)"
                      : m4SelfTest ? "SAGE2 · M4 Physical Atmosphere, RMF Splines & GPU Vector HUD (SDL3)"
                      : playMode ? "SAGE2 · Playable MarbleCourse (Native AOT + Jolt + Vulkan Path Tracer)"
                      : showcase ? "SAGE2 · Look-Dev Path Tracer (SDL3)"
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
                           std::vector<const char*>(extensions, extensions + count), test || lookdevTest || playSelfTest || playClockTest || m4SelfTest || m5SelfTest || m6SelfTest || m7SelfTest);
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
            if (m6SelfTest) {
                session.check(session.visbuf.build_courtyard_showcase(session.engine, 20u), "m6 build 20M courtyard");
                // Start with 4 MiB (64 fixed 64 KiB slots < 74 total pages) so hero pagoda streams to LOD0
                // while remaining strictly bounded; then tighten to 1.5 MiB during traversal to prove live eviction!
                Sage2VisBufSettings vbs{};
                session.check(session.visbuf.settings_get(session.engine, &vbs), "m6 settings get");
                vbs.vram_page_budget_bytes = 4u * 1024u * 1024u;
                vbs.eviction_grace_frames = 3u;
                vbs.max_uploads_per_frame = 12u;
                vbs.lod_error_threshold_px = 1.25f;
                session.check(session.visbuf.settings_set(session.engine, &vbs), "m6 settings set");
            }
            std::vector<std::uint8_t> m7RtOffRgb, m7RtOnRgb, m7RefRgb;
            std::uint32_t m7CapW = 0, m7CapH = 0;
            float m7RtOffGpuMs = 0.0f, m7RtOnGpuMs = 0.0f;
            auto capture_rgb_copy = [&](std::vector<std::uint8_t>& outRgb, const Sage2GraphicsFrame& f) {
                std::uint32_t cnt = 0;
                session.check(session.graphics.read_pixels(session.engine, nullptr, 0, &cnt), "m7 read size");
                std::vector<std::uint8_t> rgba(cnt);
                session.check(session.graphics.read_pixels(session.engine, rgba.data(), cnt, &cnt), "m7 read pixels");
                outRgb.resize(static_cast<std::size_t>(f.width) * f.height * 3u);
                for (std::size_t p = 0, q = 0; p + 3 < rgba.size() && q + 2 < outRgb.size(); p += 4, q += 3) {
                    outRgb[q] = rgba[p]; outRgb[q + 1] = rgba[p + 1]; outRgb[q + 2] = rgba[p + 2];
                }
                m7CapW = f.width; m7CapH = f.height;
            };
            if (m7SelfTest) {
                session.check(session.lighting.build_firelit_courtyard_showcase(session.engine, 20u), "m7 build firelit courtyard");
            }
            if (!fxList.empty()) sage2::window::enable_fx(session, fxList);
            Sage2FontId hudFont = SAGE2_INVALID_FONT;
            Sage2SplineId m4Spline = SAGE2_INVALID_SPLINE;
            float m4SplineLength = 0.0f;
            std::uint32_t m4HudShapes = 0, m4HudGlyphs = 0;
            auto push_m4_hud = [&](const char* titleLine, const char* detailLine, bool warmAccent) {
                session.check(session.overlay.clear(session.engine), "overlay clear");
                if (hudFont == SAGE2_INVALID_FONT) return;
                // Top-left dark translucent rounded SDF HUD panel
                Sage2OverlayShape panel{};
                panel.type = SAGE2_OVERLAY_RECT;
                panel.param0 = 10.0f;
                panel.a[0] = 248.0f; panel.a[1] = 56.0f;
                panel.b[0] = 228.0f; panel.b[1] = 38.0f;
                panel.color[0] = 0.04f; panel.color[1] = 0.06f; panel.color[2] = 0.10f; panel.color[3] = 0.84f;
                session.check(session.overlay.push_shape(session.engine, &panel), "hud panel");

                // Crisp accent bar along top edge of HUD panel
                Sage2OverlayShape bar{};
                bar.type = SAGE2_OVERLAY_LINE;
                bar.param0 = 3.5f;
                bar.a[0] = 30.0f; bar.a[1] = 20.0f;
                bar.b[0] = 466.0f; bar.b[1] = 20.0f;
                bar.color[0] = warmAccent ? 0.98f : 0.24f;
                bar.color[1] = warmAccent ? 0.56f : 0.72f;
                bar.color[2] = warmAccent ? 0.18f : 0.98f;
                bar.color[3] = 0.96f;
                session.check(session.overlay.push_shape(session.engine, &bar), "hud bar");

                // Status ring + glowing center dot
                Sage2OverlayShape ring{};
                ring.type = SAGE2_OVERLAY_RING;
                ring.param0 = 2.5f;
                ring.a[0] = 42.0f; ring.a[1] = 44.0f;
                ring.b[0] = 9.0f; ring.b[1] = 9.0f;
                ring.color[0] = bar.color[0]; ring.color[1] = bar.color[1]; ring.color[2] = bar.color[2]; ring.color[3] = 0.95f;
                session.check(session.overlay.push_shape(session.engine, &ring), "hud ring");

                Sage2OverlayShape dot{};
                dot.type = SAGE2_OVERLAY_CIRCLE;
                dot.a[0] = 42.0f; dot.a[1] = 44.0f;
                dot.b[0] = 4.0f; dot.b[1] = 4.0f;
                dot.color[0] = 0.98f; dot.color[1] = 0.98f; dot.color[2] = 1.0f; dot.color[3] = 0.95f;
                session.check(session.overlay.push_shape(session.engine, &dot), "hud dot");

                // Resolution-independent GPU Quadratic Bezier vector text
                Sage2OverlayTextDesc td{};
                td.font = hudFont;
                td.x = 62.0f; td.y = 30.0f; td.font_size_px = 20.0f;
                td.color[0] = 0.96f; td.color[1] = 0.98f; td.color[2] = 1.0f; td.color[3] = 1.0f;
                td.align = SAGE2_TEXT_ALIGN_LEFT;
                session.check(session.overlay.push_text(session.engine, &td,
                    {titleLine, static_cast<std::uint32_t>(std::strlen(titleLine)), 0}), "hud title");

                td.y = 58.0f; td.font_size_px = 15.0f;
                td.color[0] = 0.72f; td.color[1] = 0.80f; td.color[2] = 0.90f; td.color[3] = 0.96f;
                session.check(session.overlay.push_text(session.engine, &td,
                    {detailLine, static_cast<std::uint32_t>(std::strlen(detailLine)), 0}), "hud detail");
                session.check(session.overlay.stats_get(session.engine, &m4HudShapes, &m4HudGlyphs), "hud stats");
            };

            if (!fontPath.empty() && std::filesystem::is_regular_file(fontPath)) {
                session.check(session.overlay.load_font_file(session.engine,
                    {fontPath.data(), static_cast<std::uint32_t>(fontPath.size()), 0}, &hudFont), "load hud font");
            }
            if (m4SelfTest) {
                // Create a sweeping 3D closed-loop RMF Cubic Bezier spline around the showcase hero!
                const std::array<Sage2Vec3, 8> anchors{{
                    { 2.6f, 0.25f,  0.0f},
                    { 1.9f, 0.55f,  2.1f},
                    { 0.0f, 0.85f,  2.7f},
                    {-2.0f, 0.55f,  2.0f},
                    {-2.7f, 0.25f,  0.0f},
                    {-1.9f, 0.45f, -2.1f},
                    { 0.0f, 0.95f, -2.6f},
                    { 2.0f, 0.55f, -2.0f},
                }};
                Sage2SplineDesc sdesc{};
                sdesc.closed = 1u;
                sdesc.spacing = 0.14f;
                sdesc.auto_control_length = 0.35f;
                session.check(session.spline.create_from_anchors(session.engine, anchors.data(),
                    static_cast<std::uint32_t>(anchors.size()), &sdesc, &m4Spline), "m4 create spline");
                Sage2SplineBounds sb{};
                session.check(session.spline.bounds_get(session.engine, m4Spline, &sb), "m4 spline bounds");
                m4SplineLength = sb.total_length;

                // Extrude 3D road slab + metallic guard-rail tube directly into AssetPool + SAH BVH
                Sage2SplineExtrudeDesc roadDesc{SAGE2_SPLINE_EXTRUDE_ROAD, 12u, 0u, 0u, 0.42f, 0.12f, 0.8f, 0.0f};
                Sage2AssetHandle roadMesh = SAGE2_INVALID_ASSET;
                session.check(session.spline.create_mesh_asset(session.engine, m4Spline, 0x534147454D340001ULL, &roadDesc, &roadMesh), "m4 extrude road");

                Sage2SplineExtrudeDesc tubeDesc{SAGE2_SPLINE_EXTRUDE_TUBE, 14u, 0u, 0u, 0.085f, 0.0f, 0.6f, 0.0f};
                Sage2AssetHandle tubeMesh = SAGE2_INVALID_ASSET;
                session.check(session.spline.create_mesh_asset(session.engine, m4Spline, 0x534147454D340002ULL, &tubeDesc, &tubeMesh), "m4 extrude tube");

                Sage2AssetHandle roadMat = SAGE2_INVALID_ASSET, tubeMat = SAGE2_INVALID_ASSET;
                Sage2AssetData matData{sizeof(Sage2MaterialParams), 0x4D340001ULL};
                session.check(session.core.asset_create(session.engine, 0x534147454D340011ULL, SAGE2_ASSET_MATERIAL, &matData, &roadMat), "m4 road mat");
                session.check(session.core.asset_create(session.engine, 0x534147454D340012ULL, SAGE2_ASSET_MATERIAL, &matData, &tubeMat), "m4 tube mat");

                Sage2MaterialParams roadPbr{{0.18f, 0.22f, 0.28f, 1.0f}, {0,0,0,0}, {0.10f, 0.12f, 0.16f, 2.2f}, 0.15f, 0.48f, 1.5f, SAGE2_MAT_FLAG_CHECKERED};
                Sage2MaterialParams tubePbr{{0.94f, 0.72f, 0.28f, 1.0f}, {0,0,0,0}, {0,0,0,0}, 0.94f, 0.12f, 1.5f, SAGE2_MAT_FLAG_DEFAULT};
                session.check(session.lookdev.material_set(session.engine, roadMat, &roadPbr), "m4 set road mat");
                session.check(session.lookdev.material_set(session.engine, tubeMat, &tubePbr), "m4 set tube mat");

                Sage2Entity roadEnt{}, tubeEnt{};
                session.check(session.core.entity_create(session.engine, &roadEnt), "m4 road entity");
                session.check(session.core.entity_create(session.engine, &tubeEnt), "m4 tube entity");
                Sage2Transform xfRoad{{0.0f, 0.0f, 0.0f}, {0,0,0,1}, {1,1,1}};
                Sage2Transform xfTube{{0.0f, 0.34f, 0.0f}, {0,0,0,1}, {1,1,1}};
                session.check(session.core.transform_set(session.engine, roadEnt, &xfRoad), "m4 road xf");
                session.check(session.core.transform_set(session.engine, tubeEnt, &xfTube), "m4 tube xf");
                Sage2Renderable rRoad{roadMesh, roadMat}, rTube{tubeMesh, tubeMat};
                session.check(session.core.renderable_set(session.engine, roadEnt, &rRoad), "m4 road rend");
                session.check(session.core.renderable_set(session.engine, tubeEnt, &rTube), "m4 tube rend");

                // Enable Hillaire Physical Atmosphere LUTs + Triangular-PDF Dithering (midday sun first)
                Sage2AtmosphereSettings atmo{};
                session.check(session.atmosphere.settings_get(session.engine, &atmo), "m4 atmo get");
                atmo.enabled = 1u;
                atmo.dither_enabled = 1u;
                atmo.sun_azimuth_deg = 22.0f;
                atmo.sun_elevation_deg = 28.0f;
                atmo.sun_intensity = 22.0f;
                atmo.aerial_strength = 0.85f;
                session.check(session.atmosphere.settings_set(session.engine, &atmo), "m4 atmo midday");

                Sage2Camera cam{};
                session.check(session.lookdev.camera_get(session.engine, &cam), "m4 cam get");
                cam.position = {0.0f, 2.15f, 5.45f};
                cam.yaw_deg = 0.0f;
                cam.pitch_deg = -14.0f;
                session.check(session.lookdev.camera_set(session.engine, &cam), "m4 cam set");

                Sage2RenderSettings rs{};
                session.check(session.lookdev.settings_get(session.engine, &rs), "m4 rs get");
                rs.render_mode = SAGE2_RENDER_MODE_PATH_TRACE;
                rs.rays_per_pixel = 4;
                rs.bounces_per_ray = 6;
                rs.accumulate = 1;
                rs.exposure_ev = -0.55f;
                rs.sky_intensity = 1.0f;
                session.check(session.lookdev.settings_set(session.engine, &rs), "m4 rs set");

                char detail[128];
                std::snprintf(detail, sizeof(detail), "Hillaire Sky 28 deg  |  RMF Spline %.1fm  |  SebText GPU", m4SplineLength);
                push_m4_hud("SAGE2 M4 · MIDDAY PHYSICAL SKY", detail, false);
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
            sage2::runtime::FixedStep playClock;
            std::uint32_t tappedButtons = 0; // pressed since the last game tick
            // --play-clock-test: the same game at three frame rates.
            struct ClockPhase { int extraMs; sage2::runtime::FixedStep::Clock::time_point begin{}, last{}; unsigned frames{}, ticks{}; double longestMs{}; };
            std::array<ClockPhase, 3> clockPhases{{{0}, {17}, {50}}};
            std::size_t clockPhase = 0;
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
                    // A frame may run no tick, so a short tap waits for the next one.
                    tappedButtons |= inp.buttons;
                    inp.buttons = tappedButtons;
                    (void)session.gameplay.input_set(session.engine, &inp);
                    constexpr float dt = sage2::runtime::FixedStep::dt;
                    const auto now = sage2::runtime::FixedStep::Clock::now();
                    // The self-test steps 2 ticks per frame, so its captures repeat and the marble crosses the course in ~75 frames.
                    const int substeps = playSelfTest ? 2 : playClock.advance(now);
                    if (substeps > 0) tappedButtons = 0;
                    if (playClockTest && clockPhase < clockPhases.size()) {
                        auto& phase = clockPhases[clockPhase];
                        if (!phase.frames++) phase.begin = now; // ticks of this first frame belong to the time before it
                        else phase.ticks += static_cast<unsigned>(substeps);
                        if (phase.frames > 1) {
                            const double ms = std::chrono::duration<double, std::milli>(now - phase.last).count();
                            phase.longestMs = std::max(phase.longestMs, ms);
                            // Such a stall, as while pipelines compile, drops time on purpose: measure again.
                            if (ms >= 1000.0 * sage2::runtime::FixedStep::max_ticks / sage2::runtime::FixedStep::rate) {
                                std::printf("play clock: %.0f ms stall, measuring again\n", ms);
                                phase = {.extraMs = phase.extraMs, .begin = now, .frames = 1};
                            }
                        }
                        phase.last = now;
                        const double seconds = std::chrono::duration<double>(now - phase.begin).count();
                        if (seconds >= 2.0) {
                            const double expected = seconds * static_cast<double>(sage2::runtime::FixedStep::rate);
                            std::printf("play clock: %.1f fps, %u ticks in %.3f s, expected %.1f, longest frame %.0f ms\n",
                                (phase.frames - 1) / seconds, phase.ticks, seconds, expected, phase.longestMs);
                            if (std::abs(phase.ticks - expected) > 1.5) throw std::runtime_error("Play speed depends on the frame rate");
                            if (++clockPhase == clockPhases.size()) {
                                const auto ginfo = session.info();
                                if (ginfo.validation_errors || ginfo.validation_warnings) throw std::runtime_error("Play clock validation errors/warnings");
                                std::puts("PASS SDL3 Play speed is independent of the frame rate");
                                running = false;
                            }
                        }
                    }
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
                if (m4SelfTest) {
                    if (tick == 20) {
                        // Switch to golden-hour sunset with sun in view ahead of camera (-Z -> azimuth 180 deg)
                        Sage2AtmosphereSettings atmo{};
                        session.check(session.atmosphere.settings_get(session.engine, &atmo), "m4 atmo get");
                        atmo.sun_azimuth_deg = 172.0f;
                        atmo.sun_elevation_deg = 4.0f;
                        atmo.sun_intensity = 24.0f;
                        atmo.mie_anisotropy = 0.84f;
                        session.check(session.atmosphere.settings_set(session.engine, &atmo), "m4 atmo sunset");

                        Sage2Camera cam{};
                        session.check(session.lookdev.camera_get(session.engine, &cam), "m4 sunset cam");
                        cam.position = {0.0f, 1.55f, 5.20f};
                        cam.pitch_deg = -4.0f;
                        session.check(session.lookdev.camera_set(session.engine, &cam), "m4 sunset cam set");

                        char detail[128];
                        std::snprintf(detail, sizeof(detail), "Sunset 4 deg  |  Rayleigh + Mie + Ozone  |  RMF %.1fm", m4SplineLength);
                        push_m4_hud("SAGE2 M4 · GOLDEN HOUR SUNSET", detail, true);
                    } else if (tick == 38) {
                        session.check(session.overlay.clear(session.engine), "m4 clear hud");
                    }
                }
                if (m6SelfTest) {
                    // Traverse camera across courtyard & look away/back to exercise Two-Pass Hi-Z disocclusion,
                    // active cold-page eviction ("deleting vertices") and async page re-streaming!
                    Sage2Camera cam{};
                    session.check(session.lookdev.camera_get(session.engine, &cam), "m6 cam get");
                    if (tick >= 16 && tick < 30) {
                        const float t = static_cast<float>(tick - 16) / 14.0f;
                        cam.position = {std::sin(t * 1.2f) * 9.0f, 5.2f + t * 4.5f, 18.5f - t * 8.0f};
                        cam.yaw_deg = -t * 32.0f;
                        cam.pitch_deg = 12.0f - t * 6.0f;
                        session.check(session.lookdev.camera_set(session.engine, &cam), "m6 cam traverse");
                        const Sage2Vec3 foci[2] = {cam.position, {0.0f, 6.0f, -12.0f}};
                        session.check(session.visbuf.set_streaming_foci(session.engine, foci, 2u), "m6 multi-foci");
                    } else if (tick == 30) {
                        // Look away briefly + tighten VRAM pool to 1.5 MiB to force active cold fine-page eviction!
                        Sage2VisBufSettings vbs{};
                        session.check(session.visbuf.settings_get(session.engine, &vbs), "m6 tighten get");
                        vbs.vram_page_budget_bytes = 1536u * 1024u;
                        session.check(session.visbuf.settings_set(session.engine, &vbs), "m6 tighten set");
                        cam.position = {0.0f, 14.0f, 42.0f};
                        cam.yaw_deg = 180.0f;
                        cam.pitch_deg = 15.0f;
                        session.check(session.lookdev.camera_set(session.engine, &cam), "m6 cam away");
                    } else if (tick == 38) {
                        // Snap back to hero courtyard vista (restore 4 MiB pool) -> forces Pass 2 Hi-Z disocclusion + fine page re-stream!
                        Sage2VisBufSettings vbs{};
                        session.check(session.visbuf.settings_get(session.engine, &vbs), "m6 restore get");
                        vbs.vram_page_budget_bytes = 4u * 1024u * 1024u;
                        session.check(session.visbuf.settings_set(session.engine, &vbs), "m6 restore set");
                        cam.position = {0.0f, 5.2f, 18.5f};
                        cam.yaw_deg = 0.0f;
                        cam.pitch_deg = 9.0f;
                        session.check(session.lookdev.camera_set(session.engine, &cam), "m6 cam return");
                    }
                    Sage2VisBufSettings vbs{};
                    session.check(session.visbuf.settings_get(session.engine, &vbs), "m6 dbg get");
                    if (tick == 44) { vbs.debug_mode = SAGE2_VISBUF_DEBUG_CLUSTERS; session.check(session.visbuf.settings_set(session.engine, &vbs), "m6 dbg clusters"); }
                    else if (tick == 47) { vbs.debug_mode = SAGE2_VISBUF_DEBUG_RASTER_PATH; session.check(session.visbuf.settings_set(session.engine, &vbs), "m6 dbg raster"); }
                    else if (tick == 50) { vbs.debug_mode = SAGE2_VISBUF_DEBUG_PAGE_RESIDENCY; session.check(session.visbuf.settings_set(session.engine, &vbs), "m6 dbg residency"); }
                    else if (tick == 53) { vbs.debug_mode = SAGE2_VISBUF_DEBUG_LIT; session.check(session.visbuf.settings_set(session.engine, &vbs), "m6 dbg lit"); }
                }
                if (m7SelfTest) {
                    if (tick == 17) {
                        // Live toggle RT_OFF -> RT_ON (zero GPU reallocations!)
                        session.check(session.lighting.set_rt_enabled(session.engine, 1u), "m7 enable rt");
                    } else if (tick == 33) {
                        Sage2LightingSettings ls{};
                        session.check(session.lighting.settings_get(session.engine, &ls), "m7 ls refl");
                        ls.debug_mode = SAGE2_LIGHTING_DEBUG_REFLECTIONS;
                        session.check(session.lighting.settings_set(session.engine, &ls), "m7 set refl");
                    } else if (tick == 36) {
                        Sage2LightingSettings ls{};
                        session.check(session.lighting.settings_get(session.engine, &ls), "m7 ls gi");
                        ls.debug_mode = SAGE2_LIGHTING_DEBUG_INDIRECT_GI;
                        session.check(session.lighting.settings_set(session.engine, &ls), "m7 set gi");
                    } else if (tick == 39) {
                        Sage2LightingSettings ls{};
                        session.check(session.lighting.settings_get(session.engine, &ls), "m7 ls pbr");
                        ls.debug_mode = SAGE2_LIGHTING_DEBUG_PBR_VALIDATOR;
                        session.check(session.lighting.settings_set(session.engine, &ls), "m7 set pbr");
                    } else if (tick == 42) {
                        // Restore LIT debug and switch live to REFERENCE_PT oracle!
                        Sage2LightingSettings ls{};
                        session.check(session.lighting.settings_get(session.engine, &ls), "m7 ls lit");
                        ls.debug_mode = SAGE2_LIGHTING_DEBUG_LIT;
                        session.check(session.lighting.settings_set(session.engine, &ls), "m7 set lit");
                        Sage2RenderSettings rs{};
                        session.check(session.lookdev.settings_get(session.engine, &rs), "m7 rs refpt");
                        rs.render_mode = SAGE2_RENDER_MODE_REFERENCE_PT;
                        rs.rays_per_pixel = 2u;
                        rs.bounces_per_ray = 5u;
                        rs.accumulate = 1u;
                        rs.exposure_ev = 0.15f;
                        session.check(session.lookdev.settings_set(session.engine, &rs), "m7 set refpt");
                    } else if (tick == 61) {
                        // Live switch REFERENCE_PT -> HYBRID_RT_OFF (zero reallocs!)
                        session.check(session.lighting.set_rt_enabled(session.engine, 0u), "m7 switch to rtoff");
                    } else if (tick == 63) {
                        // Live switch HYBRID_RT_OFF -> HYBRID_RT_ON (zero reallocs!)
                        session.check(session.lighting.set_rt_enabled(session.engine, 1u), "m7 switch back to rton");
                    }
                }
                int width{}, height{};
                SDL_GetWindowSizeInPixels(window, &width, &height);
                if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) || (test && tick >= 60 && tick < 67)) width = height = 0;
                const bool capture = (test && (tick == 25 || tick == 50 || tick == 110)) ||
                                     (lookdevTest && (tick == 18 || tick == 22 || tick == 26 || tick == 38 ||
                                                      tick == 46 || tick == 58 || tick == 70)) ||
                                     (playSelfTest && (tick == 24 || tick == 66)) ||
                                     (m4SelfTest && (tick == 18 || tick == 36 || tick == 42)) ||
                                     (m6SelfTest && (tick == 14 || tick == 45 || tick == 48 || tick == 51)) ||
                                     (m7SelfTest && (tick == 16 || tick == 32 || tick == 35 || tick == 38 || tick == 41 || tick == 60));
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
                    } else if (m4SelfTest) {
                        if (tick == 18) fname = "m4_midday_hud.ppm";
                        else if (tick == 36) fname = "m4_sunset_hud.ppm";
                        else fname = "m4_sunset_clean.ppm";
                    } else if (m6SelfTest) {
                        if (tick == 14) fname = "m6_courtyard_lit.ppm";
                        else if (tick == 45) fname = "m6_courtyard_clusters.ppm";
                        else if (tick == 48) fname = "m6_courtyard_raster.ppm";
                        else fname = "m6_courtyard_residency.ppm";
                    } else if (m7SelfTest) {
                        if (tick == 16) {
                            fname = "m7_rtoff_lit.ppm";
                            capture_rgb_copy(m7RtOffRgb, frame);
                            Sage2FramePacingStats p{};
                            if (session.telemetry.frame_pacing(session.engine, &p) == SAGE2_OK) m7RtOffGpuMs = p.gpu_p50_ms;
                        } else if (tick == 32) {
                            fname = "m7_rton_lit.ppm";
                            capture_rgb_copy(m7RtOnRgb, frame);
                            Sage2FramePacingStats p{};
                            if (session.telemetry.frame_pacing(session.engine, &p) == SAGE2_OK) m7RtOnGpuMs = p.gpu_p50_ms;
                        } else if (tick == 35) fname = "m7_rton_reflections.ppm";
                        else if (tick == 38) fname = "m7_rton_gi.ppm";
                        else if (tick == 41) fname = "m7_pbr_validator.ppm";
                        else {
                            fname = "m7_reference_pt.ppm";
                            capture_rgb_copy(m7RefRgb, frame);
                        }
                    }
                    session.capture(captures / fname, frame);
                }
                if (m7SelfTest && tick >= 66) {
                    const auto ginfo = session.info();
                    Sage2LightingCaps lcaps{};
                    Sage2LightingStats lst{};
                    Sage2RenderGraphStats rg{};
                    Sage2FramePacingStats pacing{};
                    session.check(session.lighting.caps_get(session.engine, &lcaps), "m7 caps");
                    session.check(session.lighting.stats_get(session.engine, &lst), "m7 stats");
                    session.check(session.telemetry.render_graph_stats(session.engine, &rg), "m7 rg");
                    session.check(session.telemetry.frame_pacing(session.engine, &pacing), "m7 pacing");

                    float rtoffRmse = 0.0f, rtoffPsnr = 0.0f, rtoffSsim = 0.0f;
                    float rtonRmse = 0.0f, rtonPsnr = 0.0f, rtonSsim = 0.0f;
                    float deltaRmse = 0.0f, deltaPsnr = 0.0f, deltaSsim = 0.0f;
                    if (!m7RtOffRgb.empty() && !m7RefRgb.empty() && m7RtOffRgb.size() == m7RefRgb.size()) {
                        session.check(session.lighting.compare_images_psnr_ssim(
                            m7RtOffRgb.data(), m7RefRgb.data(), m7CapW, m7CapH, &rtoffRmse, &rtoffPsnr, &rtoffSsim), "m7 psnr rtoff");
                    }
                    if (!m7RtOnRgb.empty() && !m7RefRgb.empty() && m7RtOnRgb.size() == m7RefRgb.size()) {
                        session.check(session.lighting.compare_images_psnr_ssim(
                            m7RtOnRgb.data(), m7RefRgb.data(), m7CapW, m7CapH, &rtonRmse, &rtonPsnr, &rtonSsim), "m7 psnr rton");
                    }
                    if (!m7RtOffRgb.empty() && !m7RtOnRgb.empty() && m7RtOffRgb.size() == m7RtOnRgb.size()) {
                        session.check(session.lighting.compare_images_psnr_ssim(
                            m7RtOffRgb.data(), m7RtOnRgb.data(), m7CapW, m7CapH, &deltaRmse, &deltaPsnr, &deltaSsim), "m7 delta");
                    }

                    std::uint32_t gJsonLen = 0;
                    session.check(session.telemetry.export_graph_json(session.engine, nullptr, 0, &gJsonLen), "m7 gjson len");
                    std::string gJson(gJsonLen, '\0');
                    session.check(session.telemetry.export_graph_json(session.engine, gJson.data(), gJsonLen, &gJsonLen), "m7 gjson");

                    std::uint32_t passCount = 0;
                    session.check(session.telemetry.pass_timings(session.engine, nullptr, 0, &passCount), "m7 pass count");
                    std::vector<Sage2GpuPassTiming> passes(passCount);
                    if (passCount > 0) session.check(session.telemetry.pass_timings(session.engine, passes.data(), passCount, &passCount), "m7 passes");

                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("SDL M7 Hybrid Lighting Vulkan validation errors/warnings");
                    if (lst.rt_switch_reallocs != 0u || lst.rt_mode_switches < 2u ||
                        lst.active_lights < 30u || lst.active_probes == 0u || deltaRmse < 0.005f) {
                        std::fprintf(stderr, "M7 assertions: reallocs=%u switches=%u lights=%u probes=%u delta_rmse=%.5f\n",
                            lst.rt_switch_reallocs, lst.rt_mode_switches, lst.active_lights, lst.active_probes, deltaRmse);
                        throw std::runtime_error("SDL M7 Hybrid Lighting assertions failed");
                    }

                    std::filesystem::create_directories(captures);
                    if (auto* fg = std::fopen((captures / "m7_player_graph.json").string().c_str(), "w")) {
                        std::fwrite(gJson.c_str(), 1, std::strlen(gJson.c_str()), fg);
                        std::fclose(fg);
                    }
                    if (auto* f = std::fopen((captures / "m7_player_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"vk_ray_query\":%u,\"vk_accel_struct\":%u,\"compute_bvh_rt\":%u,\"rt_active\":%u,\"rt_mode_switches\":%u,\"rt_switch_reallocs\":%u,\"active_lights\":%u,\"shadow_lights\":%u,\"probe_count\":%u,\"active_probes\":%u,\"rt_rays_k\":%u,\"rtoff_gpu_ms\":%.3f,\"rton_gpu_ms\":%.3f,\"gbuf_ms\":%.3f,\"light_ms\":%.3f,\"svgf_ms\":%.3f,\"taa_ms\":%.3f,\"psnr_rtoff_vs_ref_db\":%.3f,\"ssim_rtoff_vs_ref\":%.4f,\"psnr_rton_vs_ref_db\":%.3f,\"ssim_rton_vs_ref\":%.4f,\"rt_delta_rmse\":%.5f,\"rt_delta_psnr_db\":%.3f,\"rt_delta_ssim\":%.4f,\"rg_passes\":%u,\"rg_barriers\":%u,\"cpu_p50_ms\":%.3f,\"gpu_p50_ms\":%.3f,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            lcaps.vk_ray_query_supported, lcaps.vk_accel_struct_supported, lcaps.compute_bvh_rt_active,
                            lst.rt_active, lst.rt_mode_switches, lst.rt_switch_reallocs,
                            lst.active_lights, lst.shadow_casting_lights, lst.probe_count, lst.active_probes, lst.rt_rays_traced_k,
                            m7RtOffGpuMs, m7RtOnGpuMs,
                            lst.last_gbuffer_ms, lst.last_lighting_ms, lst.last_svgf_ms, lst.last_taa_ms,
                            rtoffPsnr, rtoffSsim, rtonPsnr, rtonSsim, deltaRmse, deltaPsnr, deltaSsim,
                            rg.pass_count, rg.barrier_count, pacing.cpu_p50_ms, pacing.gpu_p50_ms,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::printf("PASS SDL3 M7 Hybrid Lighting (RT_OFF->RT_ON->REF_PT->RT_ON, reallocs=%u, delta_rmse=%.4f, PSNR_OFF=%.2fdB, PSNR_ON=%.2fdB)\n",
                        lst.rt_switch_reallocs, deltaRmse, rtoffPsnr, rtonPsnr);
                    running = false;
                }
                if (m6SelfTest && tick >= 55) {
                    const auto ginfo = session.info();
                    Sage2VisBufStats vst{};
                    Sage2RenderGraphStats rg{};
                    Sage2FramePacingStats pacing{};
                    session.check(session.visbuf.stats_get(session.engine, &vst), "m6 stats");
                    session.check(session.telemetry.render_graph_stats(session.engine, &rg), "m6 rg stats");
                    session.check(session.telemetry.frame_pacing(session.engine, &pacing), "m6 pacing");

                    std::uint32_t gJsonLen = 0;
                    session.check(session.telemetry.export_graph_json(session.engine, nullptr, 0, &gJsonLen), "m6 gjson len");
                    std::string gJson(gJsonLen, '\0');
                    session.check(session.telemetry.export_graph_json(session.engine, gJson.data(), gJsonLen, &gJsonLen), "m6 gjson");

                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("SDL M6 VisBuf Vulkan validation errors/warnings");
                    if (vst.total_virtual_triangles < 20000000ULL || vst.total_pages < 10u ||
                        vst.pinned_root_pages < 6u || vst.vram_resident_bytes > vst.vram_page_pool_bytes ||
                        vst.pages_streamed_in <= vst.pinned_root_pages || vst.pages_evicted == 0u ||
                        vst.pass1_visible_clusters == 0u || vst.hiz_mip_count < 8u || vst.active_decals < 20u ||
                        rg.load_continuations == 0u) {
                        throw std::runtime_error("SDL M6 VisBuf assertions failed");
                    }
                    std::filesystem::create_directories(captures);
                    if (auto* fg = std::fopen((captures / "m6_player_graph.json").string().c_str(), "w")) {
                        std::fwrite(gJson.c_str(), 1, std::strlen(gJson.c_str()), fg);
                        std::fclose(fg);
                    }
                    if (auto* f = std::fopen((captures / "m6_player_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"virtual_tris\":%llu,\"virtual_clusters\":%llu,\"instances\":%u,\"total_pages\":%u,\"resident_pages\":%u,\"pinned_roots\":%u,\"pool_bytes\":%llu,\"resident_bytes\":%llu,\"streamed_in\":%llu,\"evicted\":%llu,\"pass1_vis\":%u,\"pass2_disocc\":%u,\"frustum_culled\":%u,\"cone_culled\":%u,\"hiz_culled\":%u,\"hw_clusters\":%u,\"sw_clusters\":%u,\"displaced\":%u,\"svt_resident\":%u,\"svt_evicted\":%u,\"decals\":%u,\"hiz_mips\":%u,\"load_continuations\":%u,\"cpu_p50_ms\":%.3f,\"gpu_p50_ms\":%.3f,\"gpu_p95_ms\":%.3f,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            static_cast<unsigned long long>(vst.total_virtual_triangles),
                            static_cast<unsigned long long>(vst.total_virtual_clusters),
                            vst.total_instances, vst.total_pages, vst.resident_pages, vst.pinned_root_pages,
                            static_cast<unsigned long long>(vst.vram_page_pool_bytes),
                            static_cast<unsigned long long>(vst.vram_resident_bytes),
                            static_cast<unsigned long long>(vst.pages_streamed_in),
                            static_cast<unsigned long long>(vst.pages_evicted),
                            vst.pass1_visible_clusters, vst.pass2_disoccluded_clusters,
                            vst.frustum_culled_clusters, vst.cone_culled_clusters, vst.hiz_culled_clusters,
                            vst.hw_raster_clusters, vst.sw_raster_clusters, vst.displaced_clusters,
                            vst.svt_resident_tiles, vst.svt_evicted_tiles, vst.active_decals,
                            vst.hiz_mip_count, rg.load_continuations,
                            pacing.cpu_p50_ms, pacing.gpu_p50_ms, pacing.gpu_p95_ms,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS SDL3 M6 20M-Poly GPU-Driven Visibility Buffer (Two-Pass Hi-Z + HW/SW Raster + Active VRAM Page Eviction + Clustered Decals)");
                    running = false;
                }
                if (m5SelfTest && tick >= 28) {
                    const auto ginfo = session.info();
                    Sage2FramePacingStats pacing{};
                    Sage2RenderGraphStats rg{};
                    Sage2MemoryStats mem{};
                    Sage2QueueCaps qcaps{};
                    Sage2JobStats jst{};
                    session.check(session.telemetry.frame_pacing(session.engine, &pacing), "m5 pacing");
                    session.check(session.telemetry.render_graph_stats(session.engine, &rg), "m5 rg");
                    session.check(session.telemetry.memory_stats(session.engine, &mem), "m5 mem");
                    session.check(session.telemetry.queue_caps(session.engine, &qcaps), "m5 qcaps");
                    session.check(session.telemetry.job_stats(session.engine, &jst), "m5 jobs");
                    std::uint32_t passCount = 0;
                    session.check(session.telemetry.pass_timings(session.engine, nullptr, 0, &passCount), "m5 pass count");
                    std::vector<Sage2GpuPassTiming> passes(passCount);
                    if (passCount > 0) {
                        session.check(session.telemetry.pass_timings(session.engine, passes.data(), passCount, &passCount), "m5 passes");
                    }
                    std::uint32_t gJsonLen = 0, tJsonLen = 0;
                    session.check(session.telemetry.export_graph_json(session.engine, nullptr, 0, &gJsonLen), "m5 gjson len");
                    std::string gJson(gJsonLen, '\0');
                    session.check(session.telemetry.export_graph_json(session.engine, gJson.data(), gJsonLen, &gJsonLen), "m5 gjson");
                    session.check(session.telemetry.export_trace_json(session.engine, nullptr, 0, &tJsonLen), "m5 tjson len");
                    std::string tJson(tJsonLen, '\0');
                    session.check(session.telemetry.export_trace_json(session.engine, tJson.data(), tJsonLen, &tJsonLen), "m5 tjson");

                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("SDL M5 telemetry validation errors/warnings");
                    if (rg.pass_count < 3 || passCount < 3 || pacing.sample_count < 20 ||
                        mem.vma_usage_bytes == 0 || mem.staging_capacity_bytes == 0 || jst.worker_count == 0)
                        throw std::runtime_error("SDL M5 telemetry assertions failed");

                    std::filesystem::create_directories(captures);
                    if (auto* fg = std::fopen((captures / "m5_player_graph.json").string().c_str(), "w")) {
                        std::fwrite(gJson.c_str(), 1, std::strlen(gJson.c_str()), fg);
                        std::fclose(fg);
                    }
                    if (auto* ft = std::fopen((captures / "m5_player_trace.json").string().c_str(), "w")) {
                        std::fwrite(tJson.c_str(), 1, std::strlen(tJson.c_str()), ft);
                        std::fclose(ft);
                    }
                    if (auto* f = std::fopen((captures / "m5_player_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"rg_passes\":%u,\"rg_barriers\":%u,\"pass_timings\":%u,\"cpu_p50_ms\":%.3f,\"cpu_p95_ms\":%.3f,\"gpu_p50_ms\":%.3f,\"gpu_p95_ms\":%.3f,\"vma_bytes\":%llu,\"staging_capacity\":%llu,\"pipeline_cache_bytes\":%llu,\"workers\":%u,\"has_timestamps\":%u,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            rg.pass_count, rg.barrier_count, passCount,
                            pacing.cpu_p50_ms, pacing.cpu_p95_ms, pacing.gpu_p50_ms, pacing.gpu_p95_ms,
                            static_cast<unsigned long long>(mem.vma_usage_bytes),
                            static_cast<unsigned long long>(mem.staging_capacity_bytes),
                            static_cast<unsigned long long>(mem.pipeline_cache_bytes),
                            jst.worker_count, qcaps.has_timestamps,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS SDL3 M5 Live RenderGraph + Hardware Timestamps + Telemetry Export");
                    running = false;
                }
                if (m4SelfTest && tick >= 44) {
                    const auto ginfo = session.info();
                    Sage2LookDevStats st{};
                    session.check(session.lookdev.stats_get(session.engine, &st), "m4 stats");
                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("SDL M4 showcase validation errors/warnings");
                    if (m4HudShapes < 4 || m4HudGlyphs < 20 || m4SplineLength < 10.0f)
                        throw std::runtime_error("SDL M4 showcase telemetry assertions failed");
                    std::filesystem::create_directories(captures);
                    if (auto* f = std::fopen((captures / "m4_player_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"triangles\":%u,\"bvh_nodes\":%u,\"instances\":%u,\"spline_length\":%.3f,\"hud_shapes\":%u,\"hud_glyphs\":%u,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            st.total_triangles, st.total_bvh_nodes, st.active_instances,
                            m4SplineLength, m4HudShapes, m4HudGlyphs,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    if (m4Spline != SAGE2_INVALID_SPLINE) (void)session.spline.destroy(session.engine, m4Spline);
                    if (hudFont != SAGE2_INVALID_FONT) (void)session.overlay.destroy_font(session.engine, hudFont);
                    std::puts("PASS SDL3 M4 Showcase (Hillaire Physical Sky + Dithering + RMF Spline Road/Tube + GPU Vector HUD)");
                    running = false;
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
                if (playClockTest && clockPhase < clockPhases.size())
                    std::this_thread::sleep_for(std::chrono::milliseconds(clockPhases[clockPhase].extraMs));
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
