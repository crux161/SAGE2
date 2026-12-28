// SPDX-License-Identifier: Apache-2.0
// --fx-self-test --capture-dir DIR [--world-file FILE]: ReShade FX on every graph route.
// Each effect must change the picture, and switching it off must restore every byte.
#include "../common/mac_restore.hpp"
#include "../common/window_support.hpp"
#include "../common/fx_support.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <thread>
using sage2::window::Session;
using sage2::window::fx_view;

namespace {
namespace fs = std::filesystem;

void require(bool ok, const std::string& what) { if (!ok) throw std::runtime_error("FX self-test: " + what); }

struct Picture {
    std::uint32_t width{}, height{};
    std::vector<std::uint8_t> rgba;
    [[nodiscard]] const std::uint8_t* at(std::uint32_t x, std::uint32_t y) const { return &rgba[(std::size_t{y} * width + x) * 4]; }
    // Share of pixels that differ by more than one step in any channel
    [[nodiscard]] double changed(const Picture& o) const {
        require(width == o.width && height == o.height, "pictures differ in size");
        std::size_t n = 0;
        for (std::size_t p = 0; p < rgba.size(); p += 4)
            n += std::abs(rgba[p] - o.rgba[p]) > 1 || std::abs(rgba[p + 1] - o.rgba[p + 1]) > 1 || std::abs(rgba[p + 2] - o.rgba[p + 2]) > 1;
        return static_cast<double>(n) / static_cast<double>(rgba.size() / 4);
    }
    // Channel values that differ at all; `worst` receives the largest step.
    [[nodiscard]] std::size_t differing(const Picture& o, int& worst) const {
        require(width == o.width && height == o.height, "pictures differ in size");
        std::size_t n = 0;
        worst = 0;
        for (std::size_t i = 0; i < rgba.size(); ++i) { const int d = std::abs(rgba[i] - o.rgba[i]); n += d != 0; worst = std::max(worst, d); }
        return n;
    }
    // Contours in a smooth gradient: 16x16 block means (which average dither away) against the mean of
    // their neighbours to the left and right, in display steps. Undithered steps survive the averaging.
    [[nodiscard]] double contours() const {
        constexpr std::uint32_t n = 16;
        double worst = 0.0;
        for (std::uint32_t c = 0; c < 3; ++c) {
            double sum = 0.0;
            std::size_t count = 0;
            for (std::uint32_t y = 8; y + n <= height / 2; y += n) {
                std::vector<double> row;
                for (std::uint32_t x = 0; x + n <= width; x += n) {
                    double mean = 0.0;
                    for (std::uint32_t j = 0; j < n; ++j) for (std::uint32_t i = 0; i < n; ++i) mean += at(x + i, y + j)[c];
                    row.push_back(mean / (n * n));
                }
                for (std::size_t i = 1; i + 1 < row.size(); ++i, ++count) sum += (row[i - 1] - 2.0 * row[i] + row[i + 1]) * (row[i - 1] - 2.0 * row[i] + row[i + 1]) / 6.0;
            }
            worst = std::max(worst, std::sqrt(sum / static_cast<double>(count)));
        }
        return worst;
    }
    // Metres from the depth probe effect; infinite at the far plane
    [[nodiscard]] double metres(std::uint32_t x, std::uint32_t y, double far_plane = 1000.0) const {
        const auto* p = at(x, y);
        const int v = p[0] * 256 + p[1];
        return v == 65535 ? INFINITY : v / 65535.0 * far_plane;
    }
};

struct Timing { std::string route, name; std::uint32_t passes; float gpu_ms; double changed; };

struct Stage {
    SDL_Window* window{};
    fs::path captures;
    Session session;
    VkSurfaceKHR surface{};
    std::vector<Timing> timings;

    Stage(SDL_Window* w, fs::path dir) : window{w}, captures{std::move(dir)} {
        Uint32 count{};
        const auto extensions = SDL_Vulkan_GetInstanceExtensions(&count);
        if (!extensions) throw std::runtime_error(SDL_GetError());
        session.create(reinterpret_cast<std::uint64_t>(SDL_Vulkan_GetVkGetInstanceProcAddr()), std::vector<const char*>(extensions, extensions + count), true);
        attach();
    }
    ~Stage() {
        const auto instance = reinterpret_cast<VkInstance>(session.info().instance);
        (void)session.world.close(session.engine);
        (void)session.graphics.detach_surface(session.engine);
        if (surface) SDL_Vulkan_DestroySurface(instance, surface, nullptr);
        (void)session.graphics.destroy(session.engine);
    }
    void attach() {
        if (!SDL_Vulkan_CreateSurface(window, reinterpret_cast<VkInstance>(session.info().instance), nullptr, &surface)) throw std::runtime_error(SDL_GetError());
        session.check(session.graphics.attach_surface(session.engine, reinterpret_cast<std::uint64_t>(surface)), "attach SDL surface");
    }
    void reattach() {
        session.check(session.graphics.detach_surface(session.engine), "detach SDL surface");
        SDL_Vulkan_DestroySurface(reinterpret_cast<VkInstance>(session.info().instance), surface, nullptr);
        attach();
    }
    std::function<void()> before_draw;

    Sage2GraphicsFrame draw(bool capture = false) {
        for (SDL_Event e; SDL_PollEvent(&e);) if (e.type == SDL_EVENT_QUIT) throw std::runtime_error("window closed during the self-test");
        if (before_draw) before_draw();
        int w{}, h{};
        SDL_GetWindowSizeInPixels(window, &w, &h);
        for (int attempt = 0; attempt < 20; ++attempt) {
            Sage2GraphicsFrame frame{};
            session.check(session.graphics.draw(session.engine, static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), capture ? 1u : 0u, &frame), "draw");
            if (!frame.skipped) return frame;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        throw std::runtime_error("the window never became drawable");
    }
    Picture shoot(const std::string& name = {}) {
        const auto frame = draw(true);
        Picture out{frame.width, frame.height, {}};
        std::uint32_t n{};
        session.check(session.graphics.read_pixels(session.engine, nullptr, 0, &n), "pixels");
        out.rgba.resize(n);
        session.check(session.graphics.read_pixels(session.engine, out.rgba.data(), n, &n), "pixels");
        if (!name.empty()) session.capture(captures / (name + ".ppm"), frame);
        return out;
    }
    // The visibility buffer resolves coplanar triangles in scheduling order, so a handful of its
    // edge pixels vary by a step between identical frames, with or without effects. Comparisons
    // on such a route allow a ten-thousandth of all values to be a few steps off; `exact` allows none.
    bool exact{true};
    [[nodiscard]] bool same(const Picture& a, const Picture& b) const {
        int worst = 0;
        const auto n = a.differing(b, worst);
        return exact ? n == 0 : n <= a.rgba.size() / 10000 && worst <= 4;
    }
    // Draws until streaming and lookup tables have settled: several equal frames in a row.
    Picture steady(const std::string& name) {
        auto last = shoot();
        for (int i = 0, equal = 0; equal < 6; ++i) {
            require(i < 200, name + " never became steady");
            auto next = shoot();
            equal = same(next, last) ? equal + 1 : 0;
            last = std::move(next);
        }
        return shoot(name);
    }
    Sage2FxStats stats() const { Sage2FxStats s{}; session.check(session.fx.stats(session.engine, &s), "fx stats"); return s; }
    std::vector<Sage2GpuPassTiming> passes() const {
        std::uint32_t n = 0;
        session.check(session.telemetry.pass_timings(session.engine, nullptr, 0, &n), "pass count");
        std::vector<Sage2GpuPassTiming> t(n);
        if (n) session.check(session.telemetry.pass_timings(session.engine, t.data(), n, &n), "passes");
        return t;
    }
    std::size_t effect_passes() const {
        const auto list = passes();
        return static_cast<std::size_t>(std::count_if(list.begin(), list.end(), [](const auto& p) { return std::strncmp(p.name, "Fx ", 3) == 0 || std::strcmp(p.name, "PresentTonemap") == 0; }));
    }
    Sage2FxEffect load(const fs::path& file) {
        Sage2FxEffect id{};
        const auto status = session.fx.load(session.engine, fx_view(file.string()), &id);
        require(status == SAGE2_OK, file.filename().string() + " did not load (" + std::to_string(status) + "):\n" + sage2::window::fx_log(session));
        return id;
    }
    void enable(const Sage2FxTechniqueInfo& t, bool on) { session.check(session.fx.technique_enable(session.engine, t.effect, fx_view(t.name), on ? 1u : 0u), "technique enable"); }
    static bool bundled(const Sage2FxTechniqueInfo& t) { return std::strncmp(t.name, "SAGE_", 5) == 0; }
    void enable_all(bool on) { for (const auto& t : sage2::window::fx_techniques(session)) enable(t, on && bundled(t)); }
    std::uint32_t uniform(Sage2FxEffect id, const char* name) {
        std::uint32_t index{};
        session.check(session.fx.uniform_find(session.engine, id, fx_view(name), &index), name);
        return index;
    }
    float get(Sage2FxEffect id, const char* name) { Sage2FxValue v{}; session.check(session.fx.uniform_get(session.engine, id, uniform(id, name), 0, 1, &v), name); return v.as_float[0]; }
    void set(Sage2FxEffect id, const char* name, float x) { Sage2FxValue v{}; v.as_float[0] = x; session.check(session.fx.uniform_set(session.engine, id, uniform(id, name), 0, 1, &v), name); }
    float median_gpu(int frames) {
        std::vector<float> ms;
        for (int i = 0; i < frames; ++i) { (void)draw(); ms.push_back(stats().gpu_ms); }
        std::sort(ms.begin(), ms.end());
        return ms[ms.size() / 2];
    }
    // Warnings the streamed world raises on its own, counted while no effect was enabled.
    std::uint64_t world_warnings{};
    void clean(const char* when) const {
        const auto i = session.info();
        require(!i.validation_errors && i.validation_warnings == world_warnings, std::string{"Vulkan validation messages after "} + when + ": " + i.diagnostic);
    }
};

const char* const kBundled[] = {"SAGE_Sharpen", "SAGE_Clarity", "SAGE_Bloom", "SAGE_DepthOfField", "SAGE_Grade", "SAGE_FilmGrain"};

void check_metadata(Stage& s, Sage2FxEffect grade) {
    std::uint32_t n = 0;
    s.session.check(s.session.fx.uniforms(s.session.engine, grade, nullptr, 0, &n), "uniform count");
    std::vector<Sage2FxUniformInfo> list(n);
    s.session.check(s.session.fx.uniforms(s.session.engine, grade, list.data(), n, &n), "uniforms");
    const auto find = [&](const char* name) { return *std::find_if(list.begin(), list.end(), [&](const auto& u) { return std::strcmp(u.name, name) == 0; }); };
    const auto contrast = find("Contrast"), lift = find("Lift");
    require(contrast.type == SAGE2_FX_TYPE_FLOAT && contrast.rows == 1 && contrast.max_value > contrast.min_value && std::strcmp(contrast.type_hint, "slider") == 0 &&
            std::strcmp(contrast.category, "Tone") == 0 && std::abs(contrast.default_value.as_float[0] - 1.10f) < 1e-6f, "slider metadata");
    require(lift.rows == 3 && lift.components == 3 && std::strcmp(lift.type_hint, "color") == 0 && lift.tooltip[0], "colour metadata");
    require(s.session.fx.uniforms(s.session.engine, grade, list.data(), 1, &n) == SAGE2_ERROR_BUFFER_SIZE, "a short uniform snapshot is refused");
}

void check_refusals(Stage& s, const fs::path& cases) {
    const auto refused = [&](const char* file, const char* expected) {
        Sage2FxEffect id{77};
        const auto status = s.session.fx.load(s.session.engine, fx_view((cases / file).string()), &id);
        const auto log = sage2::window::fx_log(s.session);
        std::printf("REFUSED %s: %s", file, log.c_str());
        require(status == SAGE2_ERROR_ARGUMENT && id == SAGE2_FX_INVALID_EFFECT, std::string{file} + " was accepted");
        require(log.find(expected) != std::string::npos, std::string{file} + ": the log does not explain the problem");
    };
    refused("broken.fx", "undeclared_value");
    refused("escape.fx", "outside the configured");
    refused("escape_absolute.fx", "outside the configured");
    refused("oversized.fx", "the limit is 8192");
    refused("dispatch.fx", "dispatches");
    Sage2FxEffect id{};
    require(s.session.fx.load(s.session.engine, fx_view("/no/such/file.fx"), &id) == SAGE2_ERROR_NOT_FOUND, "a missing file is reported");
}

// Every effect on its own, then all of them.
void sweep(Stage& s, const std::string& route, const Picture& baseline) {
    for (const auto& t : sage2::window::fx_techniques(s.session)) {
        if (!Stage::bundled(t)) continue;
        s.enable(t, true);
        const float gpu = s.median_gpu(25);
        const auto on = s.shoot("fx_" + route + "_" + t.name);
        const auto live = s.stats();
        const double changed = on.changed(baseline);
        require(live.enabled_techniques == 1 && live.passes == t.passes, std::string{t.name} + " recorded the wrong passes");
        // The normal view is flat shapes, where a sharpener only has edges to work on.
        require(changed > (s.exact ? 0.001 : 0.02), std::string{t.name} + " did not change the " + route + " picture");
        s.timings.push_back({route, t.name, t.passes, gpu, changed});
        s.enable(t, false);
        (void)s.draw();
        require(s.same(s.shoot(), baseline), std::string{t.name} + " left traces after it was switched off");
        require(s.effect_passes() == 0 && s.stats().passes == 0, "passes remain with every effect off");
        s.clean(t.name);
    }
    s.enable_all(true);
    const float gpu = s.median_gpu(25);
    const auto all = s.shoot("fx_" + route + "_all");
    const auto live = s.stats();
    s.timings.push_back({route, "all", live.passes, gpu, all.changed(baseline)});
    s.enable_all(false);
    (void)s.draw();
    require(s.same(s.shoot(), baseline), "the full chain left traces in the " + route + " picture");
}

void check_controls(Stage& s, const std::map<std::string, Sage2FxEffect>& ids, const Picture& baseline) {
    const auto& api = s.session.fx;
    const auto engine = s.session.engine;
    const auto grade = ids.at("SAGE_Grade"), grain = ids.at("SAGE_FilmGrain");
    const auto worst_chroma = [](const Picture& p) {
        int worst = 0;
        for (std::size_t i = 0; i < p.rgba.size(); i += 4) worst = std::max({worst, std::abs(p.rgba[i] - p.rgba[i + 1]), std::abs(p.rgba[i] - p.rgba[i + 2])});
        return worst;
    };
    // Uniforms reach the shader.
    s.session.check(api.technique_enable(engine, grade, fx_view("SAGE_Grade"), 1u), "enable grade");
    s.set(grade, "Saturation", 0.0f); s.set(grade, "Vibrance", 0.0f);
    (void)s.draw();
    const auto grey = s.shoot("fx_uniform_greyscale");
    require(worst_chroma(baseline) > 40 && worst_chroma(grey) <= 1, "Saturation = 0 must give a grey picture");
    Sage2FxValue bad{}; bad.as_float[0] = NAN;
    require(api.uniform_set(engine, grade, s.uniform(grade, "Saturation"), 0, 1, &bad) == SAGE2_ERROR_ARGUMENT, "NaN is refused");
    require(api.uniform_set(engine, grade, s.uniform(grade, "Saturation"), 0, 2, &bad) == SAGE2_ERROR_ARGUMENT, "too many components are refused");

    // The HUD is drawn after the effects, so it keeps its colour over the grey picture.
    Sage2OverlayShape square{};
    square.type = SAGE2_OVERLAY_RECT;
    square.a[0] = square.a[1] = 200.0f; square.b[0] = 60.0f; square.b[1] = 40.0f;
    square.color[0] = square.color[3] = 1.0f;
    s.session.check(s.session.overlay.push_shape(engine, &square), "overlay");
    (void)s.draw();
    const auto hud = s.shoot("fx_hud_over_effects");
    const auto* p = hud.at(200, 200);
    require(p[0] > 200 && p[1] < 60 && p[2] < 60, "the overlay must be drawn on top of the effects");
    s.session.check(s.session.overlay.clear(engine), "overlay clear");

    // Presets carry values, enabled techniques and order.
    s.session.check(api.technique_enable(engine, grain, fx_view("SAGE_FilmGrain"), 1u), "enable grain");
    s.session.check(api.technique_move(engine, grain, fx_view("SAGE_FilmGrain"), 0u), "move grain");
    const auto preset = (s.captures / "fx_preset.ini").string();
    s.session.check(api.preset_save(engine, fx_view(preset)), "preset save");
    s.set(grade, "Saturation", 1.7f);
    s.session.check(api.uniform_reset(engine, grade, s.uniform(grade, "Vibrance")), "reset");
    require(std::abs(s.get(grade, "Vibrance") - 0.14f) < 1e-6f, "reset restores the default");
    s.session.check(api.technique_move(engine, grain, fx_view("SAGE_FilmGrain"), 99u), "move grain back");
    s.enable_all(false);
    s.session.check(api.preset_load(engine, fx_view(preset)), "preset load");
    const auto order = sage2::window::fx_techniques(s.session);
    require(s.get(grade, "Saturation") == 0.0f && s.get(grade, "Vibrance") == 0.0f, "the preset restores uniforms");
    require(std::strcmp(order[0].name, "SAGE_FilmGrain") == 0 && order[0].enabled, "the preset restores order and state");
    require(std::count_if(order.begin(), order.end(), [](const auto& t) { return t.enabled != 0; }) == 2, "the preset enables exactly its techniques");
    std::ifstream in(preset);
    const std::string text{std::istreambuf_iterator<char>{in}, {}};
    require(text.find("Techniques=SAGE_FilmGrain@SAGE_FilmGrain.fx") != std::string::npos && text.find("[SAGE_Grade.fx]") != std::string::npos, "the preset uses the ReShade layout");

    // The master switch.
    Sage2FxSettings settings{};
    s.session.check(api.settings_get(engine, &settings), "settings");
    settings.enabled = 0;
    s.session.check(api.settings_set(engine, &settings), "settings");
    (void)s.draw();
    require(s.same(s.shoot(), baseline), "the master switch must bypass everything");
    settings.enabled = 1;
    s.session.check(api.settings_set(engine, &settings), "settings");
    s.enable_all(false);
    for (std::uint32_t i = 0; i < std::size(kBundled); ++i) s.session.check(api.technique_move(engine, ids.at(kBundled[i]), fx_view(kBundled[i]), i), "restore order");
    for (const char* name : {"Saturation", "Vibrance"}) s.session.check(api.uniform_reset(engine, grade, s.uniform(grade, name)), "reset");
    s.clean("uniforms, overlay and presets");
}

void check_reload(Stage& s, const Picture& baseline) {
    const auto file = s.captures / "hot.fx";
    int stamp = 0;
    const auto write = [&](const std::string& body) {
        std::ofstream{file, std::ios::binary | std::ios::trunc}
            << "#include \"ReShade.fxh\"\nfloat3 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { " << body
            << " }\ntechnique Hot < enabled = true; > { pass { VertexShader = PostProcessVS; PixelShader = Main; } }\n";
        fs::last_write_time(file, fs::file_time_type::clock::now() + std::chrono::seconds(++stamp));
    };
    const auto wait = [&](auto&& done) {
        for (int i = 0; i < 200; ++i) { if (done()) return true; (void)s.draw(); std::this_thread::sleep_for(std::chrono::milliseconds(15)); }
        return false;
    };
    write("return 1.0 - tex2D(ReShade::BackBuffer, uv).rgb;");
    const auto id = s.load(file);
    (void)s.draw();
    const auto inverted = s.shoot("fx_hot_before");
    const auto *a = inverted.at(100, 100), *b = baseline.at(100, 100);
    require(std::abs(a[0] + b[0] - 255) <= 1 && std::abs(a[1] + b[1] - 255) <= 1, "BackBuffer holds display values, and an inverted copy is exact");
    write("return float3(uv, 0.25);");
    require(wait([&] { return s.stats().reloads >= 1; }), "an edit on disk is picked up");
    (void)s.draw();
    const auto edited = s.shoot("fx_hot_after");
    const auto* corner = edited.at(edited.width - 1, 0);
    require(corner[0] > 250 && corner[1] < 4, "the edited effect runs, with the texture origin at the top left");
    write("return nonsense;");
    require(wait([&] { return s.stats().failed_effects == 1; }), "a broken edit is reported");
    require(sage2::window::fx_log(s.session, id).find("nonsense") != std::string::npos, "the log names the mistake");
    (void)s.draw();
    require(s.same(s.shoot(), edited), "the last good version keeps running");
    s.session.check(s.session.fx.unload(s.session.engine, id), "unload");
    (void)s.draw();
    require(s.same(s.shoot(), baseline), "unloading restores the picture");
    require(s.session.fx.unload(s.session.engine, id) == SAGE2_ERROR_HANDLE, "a stale effect id is refused");
    s.clean("hot reload");
}

// Median relative difference of two depth probes where both see geometry
double depth_error(const Picture& a, const Picture& b, double& covered) {
    std::vector<double> errors;
    std::size_t total = 0;
    for (std::uint32_t y = 4; y < a.height; y += 9)
        for (std::uint32_t x = 4; x < a.width; x += 9) {
            ++total;
            const double u = a.metres(x, y), v = b.metres(x, y);
            if (std::isfinite(u) && std::isfinite(v)) errors.push_back(std::abs(u - v) / std::max(u, 0.05));
        }
    covered = static_cast<double>(errors.size()) / static_cast<double>(total);
    require(!errors.empty(), "the depth probe sees nothing");
    std::sort(errors.begin(), errors.end());
    return errors[errors.size() / 2];
}

struct Test {
    Stage& s;
    fs::path cases, world_file;
    std::map<std::string, Sage2FxEffect> ids;
    Sage2FxEffect probe{};
    std::string compile;
    double picked{}, routes{};

    void still_air(bool dither = false) const { // no dither noise
        Sage2AtmosphereSettings air{};
        s.session.check(s.session.atmosphere.settings_get(s.session.engine, &air), "atmosphere");
        air.dither_enabled = dither ? 1u : 0u;
        s.session.check(s.session.atmosphere.settings_set(s.session.engine, &air), "atmosphere");
    }
    void look(std::uint32_t mode, std::uint32_t debug) const {
        Sage2RenderSettings r{};
        s.session.check(s.session.lookdev.settings_get(s.session.engine, &r), "look-dev");
        r.render_mode = mode; r.debug_mode = debug;
        s.session.check(s.session.lookdev.settings_set(s.session.engine, &r), "look-dev");
    }
    Picture depth(const std::string& name) const {
        const auto set = [&](std::uint32_t on) { s.session.check(s.session.fx.technique_enable(s.session.engine, probe, fx_view("DepthProbe"), on), "probe"); };
        set(1u);
        (void)s.draw();
        auto out = s.shoot(name);
        set(0u);
        return out;
    }

    void load() {
        const auto& ses = s.session;
        ses.check(ses.fx.add_search_path(ses.engine, fx_view(SAGE2_FX_DIR)), "search path");
        require(ses.fx.add_search_path(ses.engine, fx_view("/no/such/directory")) == SAGE2_ERROR_NOT_FOUND, "a missing search path is refused");
        for (const char* name : kBundled) {
            ids[name] = s.load(fs::path{SAGE2_FX_DIR} / (std::string{name} + ".fx"));
            const float ms = s.stats().compile_ms;
            compile += (compile.empty() ? "\"" : ",\"") + std::string{name} + "\":" + std::to_string(ms);
            std::printf("COMPILED %s %.2f ms\n", name, static_cast<double>(ms));
        }
        s.enable_all(false);
        probe = s.load(cases / "depth_probe.fx");
        check_metadata(s, ids.at("SAGE_Grade"));
        check_refusals(s, cases);
    }

    // M1 path tracer. Its normal view has no sampling noise: equal frames are equal byte for byte.
    void path_tracer() {
        const auto& ses = s.session;
        ses.check(ses.lookdev.load_showcase(ses.engine, {}, {}), "showcase");
        still_air();
        look(SAGE2_RENDER_MODE_PATH_TRACE, SAGE2_DEBUG_NORMALS);
        const auto baseline = s.steady("fx_trace_off");
        require(s.stats().texture_bytes == 0 && s.effect_passes() == 0, "loaded but disabled effects must cost nothing");
        sweep(s, "trace", baseline);
        check_controls(s, ids, baseline);
        check_reload(s, baseline);

        // States the bundled effects do not use
        const auto features = s.load(cases / "features.fx");
        ses.check(ses.fx.technique_enable(ses.engine, features, fx_view("Features"), 1u), "features");
        for (int i = 0; i < 4; ++i) (void)s.draw();
        require(s.shoot("fx_features").changed(baseline) > 0.2, "the feature effect changes the picture");
        require(sage2::window::fx_log(ses, features).empty(), "unexpected log: " + sage2::window::fx_log(ses, features));
        ses.check(ses.fx.unload(ses.engine, features), "unload");
        s.clean("feature coverage");

        resize(baseline);
        pick_depth(depth("fx_trace_depth"));

        look(SAGE2_RENDER_MODE_PATH_TRACE, SAGE2_DEBUG_LIT);
        for (int i = 0; i < 40; ++i) (void)s.draw();
        const auto lit = s.shoot("fx_trace_lit_off");
        s.enable_all(true);
        const float gpu = s.median_gpu(15);
        const auto on = s.shoot("fx_trace_lit_all");
        s.timings.push_back({"trace-lit", "all", s.stats().passes, gpu, on.changed(lit)});
        s.enable_all(false);
        s.clean("path tracing");
    }
    // Everything that depends on the size is rebuilt; a new surface must not disturb effects.
    void resize(const Picture& baseline) const {
        s.enable_all(true);
        for (const auto size : {std::pair{640, 360}, std::pair{901, 507}, std::pair{960, 540}}) {
            SDL_SetWindowSize(s.window, size.first, size.second);
            SDL_SyncWindow(s.window);
            for (int i = 0; i < 6; ++i) (void)s.draw();
            const auto p = s.shoot("fx_resize_" + std::to_string(size.first));
            require(p.width == static_cast<std::uint32_t>(size.first) && p.height == static_cast<std::uint32_t>(size.second), "the window did not resize");
            require(s.stats().enabled_techniques == std::size(kBundled) && !s.stats().failed_effects, "effects survive a resize");
        }
        s.reattach();
        (void)s.draw();
        require(s.stats().enabled_techniques == std::size(kBundled), "effects survive a new surface");
        s.enable_all(false);
        require(s.same(s.steady("fx_trace_restored"), baseline), "the original size gives the original picture");
        s.clean("resizing");
    }
    void pick_depth(const Picture& traced) {
        const auto& ses = s.session;
        Sage2Camera camera{};
        ses.check(ses.lookdev.camera_get(ses.engine, &camera), "camera");
        std::vector<double> errors;
        const float w = static_cast<float>(traced.width), h = static_cast<float>(traced.height);
        const double focal = static_cast<double>(camera.focal_length_mm);
        const double tan_half = focal > 1e-3 ? 12.0 / focal : std::tan(static_cast<double>(camera.fov_y_deg) * 3.14159265358979 / 360.0);
        for (std::uint32_t y = 10; y < traced.height; y += 24)
            for (std::uint32_t x = 10; x < traced.width; x += 24) {
                Sage2PickResult hit{};
                const float nx = (static_cast<float>(x) + 0.5f) / w, ny = (static_cast<float>(y) + 0.5f) / h;
                if (ses.viewport.pick_ray(ses.engine, nx, ny, w / h, &hit) != SAGE2_OK || hit.entity == SAGE2_INVALID_ENTITY) continue;
                const double dx = (static_cast<double>(nx) * 2.0 - 1.0) * tan_half * static_cast<double>(w / h), dy = (static_cast<double>(ny) * 2.0 - 1.0) * tan_half;
                const double expected = static_cast<double>(hit.distance) / std::sqrt(1.0 + dx * dx + dy * dy), got = traced.metres(x, y);
                errors.push_back(std::isfinite(got) ? std::abs(got - expected) / expected : 1.0);
            }
        require(errors.size() > 40, "picking hits the showcase");
        std::sort(errors.begin(), errors.end());
        picked = errors[errors.size() / 2];
        std::printf("DEPTH path tracer/pick median error %.5f over %zu rays\n", picked, errors.size());
        require(picked < 0.02, "path-traced distances match picking");
    }

    // M6 visibility buffer (depth from the raster image and the software buffer), then M7 hybrid
    // lighting of the same scene (depth from the G-buffer).
    void raster() {
        const auto& ses = s.session;
        s.exact = false;
        ses.check(ses.visbuf.build_courtyard_showcase(ses.engine, 2u), "courtyard");
        still_air();
        sweep(s, "visbuf", s.steady("fx_visbuf_off"));
        const auto first = depth("fx_visbuf_depth");
        Sage2LightingSettings light{};
        ses.check(ses.lighting.settings_get(ses.engine, &light), "lighting");
        light.enable_taa = light.enable_taau = light.enable_svgf = light.enable_motion_blur = light.enable_dof = 0;
        light.enable_ssgi = light.enable_ssr = light.enable_gtao = 0; // noise that changes every frame
        ses.check(ses.lighting.settings_set(ses.engine, &light), "lighting");
        sweep(s, "hybrid", s.steady("fx_hybrid_off"));
        double covered = 0.0;
        routes = depth_error(first, depth("fx_hybrid_depth"), covered);
        std::printf("DEPTH visbuf/hybrid median difference %.5f over %.0f%%\n", routes, covered * 100.0);
        require(routes < 0.01 && covered > 0.3, "both raster routes give the same distances");
        s.clean("hybrid lighting");
    }

    // M8 streamed world with its temporal filters on, as it ships.
    void world() {
        const auto& ses = s.session;
        const auto engine = ses.engine;
        const auto name = world_file.string();
        if (ses.world.open(engine, fx_view(name)) != SAGE2_OK) {
            const Sage2WorldCookDesc desc{UINT64_C(0x5A6E2), 0, 0, {}};
            Sage2WorldCookResult cook{};
            ses.check(ses.world.cook(engine, fx_view(name), &desc, &cook), "world cook");
            ses.check(ses.world.open(engine, fx_view(name)), "world open");
        }
        Sage2LightingSettings light{};
        ses.check(ses.lighting.settings_get(engine, &light), "lighting");
        light.enable_taa = light.enable_svgf = light.enable_ssgi = light.enable_ssr = light.enable_gtao = 1;
        ses.check(ses.lighting.settings_set(engine, &light), "lighting");
        ses.check(ses.lighting.set_rt_enabled(engine, 0u), "RT off");
        struct View { const char* name; double x, above; float yaw, pitch; } view{};
        Sage2WorldPosition eye{};
        float lens_deg = 62.0f;
        s.before_draw = [&] {
            Sage2Camera lens{};
            lens.yaw_deg = view.yaw; lens.pitch_deg = view.pitch; lens.fov_y_deg = lens_deg; lens.near_plane = 0.1f; lens.far_plane = 14000.0f;
            lens.aperture_fstop = 16.0f; lens.focus_distance_m = 20.0f;
            ses.check(ses.world.camera_set(engine, &eye, &lens), "world camera");
        };
        for (const auto& next : {View{"forest", 3000.0, 2.2, 80.0f, 2.0f}, View{"mountain", 5600.0, 3.0, 60.0f, 4.0f}, View{"coast", 620.0, 5.0, 200.0f, -5.0f}}) {
            view = next;
            const Sage2WorldPosition high{view.x, 5000.0, 0.0};
            Sage2WorldSurfaceSample ground{};
            ses.check(ses.world.sample_surface(engine, &high, &ground), "sample surface");
            eye = {view.x, ground.height + view.above, 0.0};
            for (int i = 0, quiet = 0; i < 600 && quiet < 12; ++i) {
                (void)s.draw();
                Sage2WorldStats w{};
                ses.check(ses.world.stats_get(engine, &w), "world stats");
                quiet = w.inflight_nodes == 0 && w.drawn_nodes ? quiet + 1 : 0;
            }
            for (int i = 0; i < 40; ++i) (void)s.draw();
            const std::string base = std::string{"fx_world_"} + view.name;
            const auto off = s.shoot(base + "_off");
            if (!s.world_warnings) s.world_warnings = ses.info().validation_warnings;
            s.enable_all(true);
            const float gpu = s.median_gpu(40);
            const auto on = s.shoot(base + "_all");
            s.timings.push_back({std::string{"world-"} + view.name, "all", s.stats().passes, gpu, on.changed(off)});
            require(on.changed(off) > 0.2, "effects change the world picture");
            s.enable_all(false);
            const auto d = depth(base + "_depth");
            std::size_t far = 0, near = 0;
            for (std::uint32_t y = 2; y < d.height; y += 7)
                for (std::uint32_t x = 2; x < d.width; x += 7) { const double z = d.metres(x, y); far += !std::isfinite(z); near += z < 60.0; }
            std::printf("DEPTH world %s: %zu samples nearer than 60 m, %zu at the far plane\n", view.name, near, far);
            require(near > 200, "the world depth has nearby ground");
        }
        view = {"sky", 330.0, 200.0, 100.0f, 38.0f};
        eye = {330.0, 220.0, 75.0};
        lens_deg = 14.0f; // a slow gradient, where steps are wide enough to see
        const Sage2FieldSettings no_clouds{1u, 0u, 1u, 0u};
        ses.check(ses.fields.settings_set(engine, &no_clouds), "clear sky");
        for (int i = 0; i < 60; ++i) (void)s.draw();
        const double undithered = s.shoot("fx_world_sky_undithered").contours();
        still_air(true);
        (void)s.draw();
        const double plain = s.shoot("fx_world_sky_off").contours();
        const auto grade = [&](std::uint32_t on) {
            for (const char* name : {"SAGE_Bloom", "SAGE_Grade"}) ses.check(ses.fx.technique_enable(engine, ids.at(name), fx_view(name), on), name);
            for (int i = 0; i < 4; ++i) (void)s.draw();
        };
        grade(1u);
        const auto deep = s.shoot("fx_world_sky_graded");
        // An effect that insists on sRGB views takes the whole chain back to 8 bits; the colours must agree.
        const auto shallow = s.load(cases / "srgb_views.fx");
        ses.check(ses.fx.technique_enable(engine, shallow, fx_view("SrgbViews"), 1u), "sRGB views");
        for (int i = 0; i < 4; ++i) (void)s.draw();
        const auto fallback = s.shoot("fx_world_sky_graded_8bit");
        require(sage2::window::fx_log(ses, shallow).empty(), "unexpected log: " + sage2::window::fx_log(ses, shallow));
        ses.check(ses.fx.unload(engine, shallow), "unload");
        (void)s.draw();
        const double again = s.shoot("fx_world_sky_graded_again").contours();
        grade(0u);
        still_air();
        double shift = 0.0;
        for (std::size_t i = 0; i < deep.rgba.size(); ++i) shift += deep.rgba[i] - fallback.rgba[i];
        shift = std::abs(shift) / static_cast<double>(deep.rgba.size());
        std::printf("SKY contours in display steps: undithered %.3f, dithered %.3f, with effects %.3f, with an 8-bit effect %.3f; colour shift %.3f\n",
                    undithered, plain, deep.contours(), fallback.contours(), shift);
        require(undithered > 0.10, "the contour measurement sees undithered steps");
        require(plain < 0.03, "the sky has no contours");
        require(deep.contours() < 0.05 && again < 0.05, "effects leave the sky without contours");
        require(shift < 0.25, "8-bit and 10-bit effect chains agree");
        s.before_draw = {};
        s.clean("streamed world");
    }

    std::string finish() {
        const auto& ses = s.session;
        for (const auto& [name, id] : ids) ses.check(ses.fx.unload(ses.engine, id), name.c_str());
        ses.check(ses.fx.unload(ses.engine, probe), "unload");
        (void)s.draw();
        const auto last = s.stats();
        require(!last.effects && !last.textures && !last.texture_bytes, "unloading frees every texture");
        s.clean("unloading");
        const auto info = ses.info();
        std::string json = "{\"device\":\"" + std::string{info.device_name} + "\",\"frames\":" + std::to_string(info.frames) + ",\"compile_ms\":{" + compile + "},\"timings\":[";
        for (std::size_t i = 0; i < s.timings.size(); ++i) {
            const auto& t = s.timings[i];
            json += (i ? "," : "") + std::string{"{\"route\":\""} + t.route + "\",\"technique\":\"" + t.name + "\",\"passes\":" + std::to_string(t.passes) +
                    ",\"gpu_ms\":" + std::to_string(t.gpu_ms) + ",\"changed\":" + std::to_string(t.changed) + "}";
            std::printf("TIMING %-14s %-18s passes=%2u gpu=%.3f ms changed=%.1f%%\n", t.route.c_str(), t.name.c_str(), t.passes, static_cast<double>(t.gpu_ms), t.changed * 100.0);
        }
        return json + "],\"depth_error_visbuf_hybrid\":" + std::to_string(routes) + ",\"depth_error_pathtrace_pick\":" + std::to_string(picked) +
               ",\"validation_errors\":" + std::to_string(info.validation_errors) + ",\"validation_warnings\":" + std::to_string(info.validation_warnings - s.world_warnings) +
               ",\"world_route_warnings_without_effects\":" + std::to_string(s.world_warnings) + "}\n";
    }
};
} // namespace

int run_fx_self_test(int argc, char** argv) {
    fs::path captures = "captures/fx", cases = fs::path{SAGE2_FX_DIR} / "../../tests/fx/effects", world;
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string arg{argv[i]};
        if (arg == "--capture-dir") captures = argv[++i];
        else if (arg == "--cases") cases = argv[++i];
        else if (arg == "--world-file") world = argv[++i];
    }
    fs::create_directories(captures);
    sage2::window::ignore_saved_windows();
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    if (!SDL_Vulkan_LoadLibrary(SAGE2_VULKAN_LIBRARY)) throw std::runtime_error(SDL_GetError());
    auto* window = SDL_CreateWindow("SAGE2 · ReShade FX self-test (SDL3)", 960, 540, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!window) throw std::runtime_error(SDL_GetError());
    int result = 0;
    try {
        std::string json;
        {
            Stage stage{window, captures};
            Test test{stage, cases, world.empty() ? captures / "fx.sage2world" : world, {}, {}, {}, {}, {}};
            test.load();
            test.path_tracer();
            test.raster();
            test.world();
            json = test.finish();
        }
        std::ofstream{captures / "fx_result.json", std::ios::binary} << json;
        std::puts("PASS ReShade FX: every bundled effect on four render routes, exact restore, presets, hot reload, limits");
    } catch (const std::exception& e) { std::fprintf(stderr, "fx: %s\n", e.what()); result = 1; }
    SDL_DestroyWindow(window);
    SDL_Vulkan_UnloadLibrary();
    SDL_Quit();
    return result;
}
