// SPDX-License-Identifier: Apache-2.0
// M8 streamed world in the SDL3 player.
//   --world            fly the world (WASD, mouse, Q/E, Shift; R = ray tracing, 1-5 = biomes)
//   --m8-self-test     measured 10 km traversal, captures in every biome, RT toggle, multi-focus
//   --m9-self-test     weather and field bus (field_tour.inl)
//   --mist 0..1        ground mist; --plain-haze turns the fog volume off; --sun DEGREES sets the hour
//   --runner           someone runs across every shot, 7 m ahead; --bare leaves the plants out
//   --plain-rock       rock faces without relief; --no-bloom without bloom; --plain-water calm water without its mirrored view (to compare)
//   --world-shots FILE "name x y z yaw pitch [rt]" per line; a y of "+h" is metres above the ground
#include "../common/mac_restore.hpp"
#include "../common/window_support.hpp"
#include "../common/fx_support.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif
using sage2::window::Session;

namespace {
using Clock = std::chrono::steady_clock;
constexpr double kPi = 3.14159265358979323846;
constexpr std::uint32_t kJitterPeriod = 16; // halton_jitter_23 in the engine repeats after this many frames
double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
float percentile(std::vector<float> v, double q) {
    if (v.empty()) return 0.0f;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<std::size_t>(q * static_cast<double>(v.size() - 1) + 0.5))];
}
struct Station { std::string name; double x; double height; double z; float yaw, pitch; bool above{true}, rt{false}; };

struct Tour {
    SDL_Window* window{};
    Session session;
    VkSurfaceKHR surface{};
    bool attached{}, quit{};
    Sage2WorldPosition eye{};
    float yaw{90.0f}, pitch{-6.0f}, fov{62.0f};
    std::map<std::string, std::vector<float>> passes; // GPU ms per pass while sampling

    explicit Tour(SDL_Window* w, bool validation) : window{w} {
        Uint32 count{};
        const auto extensions = SDL_Vulkan_GetInstanceExtensions(&count);
        if (!extensions) throw std::runtime_error(SDL_GetError());
        session.create(reinterpret_cast<std::uint64_t>(SDL_Vulkan_GetVkGetInstanceProcAddr()), std::vector<const char*>(extensions, extensions + count), validation);
        attach();
    }
    ~Tour() {
        const auto instance = reinterpret_cast<VkInstance>(session.info().instance);
        // The world is left open on purpose: destroying the engine has to cope with a drawn one.
        if (attached) (void)session.graphics.detach_surface(session.engine);
        if (surface) SDL_Vulkan_DestroySurface(instance, surface, nullptr);
        (void)session.graphics.destroy(session.engine);
    }
    void attach() {
        if (!SDL_Vulkan_CreateSurface(window, reinterpret_cast<VkInstance>(session.info().instance), nullptr, &surface)) throw std::runtime_error(SDL_GetError());
        session.check(session.graphics.attach_surface(session.engine, reinterpret_cast<std::uint64_t>(surface)), "attach SDL surface");
        attached = true;
    }
    void reattach() {
        session.check(session.graphics.detach_surface(session.engine), "detach SDL surface");
        attached = false;
        SDL_Vulkan_DestroySurface(reinterpret_cast<VkInstance>(session.info().instance), surface, nullptr);
        surface = {};
        attach();
    }
    [[nodiscard]] Sage2WorldStats stats() const { Sage2WorldStats s{}; session.check(session.world.stats_get(session.engine, &s), "world stats"); return s; }
    [[nodiscard]] Sage2WorldSurfaceSample sample(double x, double y, double z) const {
        const Sage2WorldPosition p{x, y, z};
        Sage2WorldSurfaceSample s{};
        session.check(session.world.sample_surface(session.engine, &p, &s), "sample surface");
        return s;
    }
    void rt(bool on) { session.check(session.lighting.set_rt_enabled(session.engine, on ? 1u : 0u), "RT toggle"); }
    void rock_relief(bool on) const {
        Sage2WorldSettings w{};
        session.check(session.world.settings_get(session.engine, &w), "world settings");
        w.terrain_direct = on ? w.terrain_direct & ~2u : w.terrain_direct | 2u;
        session.check(session.world.settings_set(session.engine, &w), "world settings");
    }
    void water_mirror(bool on) const {
        Sage2WorldSettings w{};
        session.check(session.world.settings_get(session.engine, &w), "world settings");
        w.terrain_direct = on ? w.terrain_direct & ~4u : w.terrain_direct | 4u;
        session.check(session.world.settings_set(session.engine, &w), "world settings");
    }
    float bloom(float gain) const { // returns the gain that was set before
        Sage2PostSettings p{};
        session.check(session.lookdev.post_get(session.engine, &p), "post settings");
        const float before = p.bloom_intensity;
        p.bloom_intensity = gain;
        session.check(session.lookdev.post_set(session.engine, &p), "post settings");
        return before;
    }
    void hour(float sun_elevation_deg) const { // an hour of our own instead of the one that each biome keeps
        Sage2WorldSettings w{};
        session.check(session.world.settings_get(session.engine, &w), "world settings");
        w.biome_atmosphere = 0u;
        session.check(session.world.settings_set(session.engine, &w), "world settings");
        Sage2AtmosphereSettings sky{};
        session.check(session.atmosphere.settings_get(session.engine, &sky), "atmosphere");
        sky.sun_elevation_deg = sun_elevation_deg;
        session.check(session.atmosphere.settings_set(session.engine, &sky), "atmosphere");
    }
    void place(const Station& s) {
        eye = {s.x, s.above ? sample(s.x, 5000.0, s.z).height + s.height : s.height, s.z};
        yaw = s.yaw; pitch = s.pitch;
        rt(s.rt);
    }
    Sage2GraphicsFrame draw(bool capture = false) {
        for (SDL_Event e; SDL_PollEvent(&e);) { if (e.type == SDL_EVENT_QUIT) quit = true; if (on_event) on_event(e); }
        if (quit && !on_event) throw std::runtime_error("window closed during the self-test");
        Sage2Camera lens{};
        lens.yaw_deg = yaw; lens.pitch_deg = pitch; lens.fov_y_deg = fov; lens.near_plane = 0.1f; lens.far_plane = 14000.0f;
        lens.aperture_fstop = 16.0f; lens.focus_distance_m = 20.0f;
        session.check(session.world.camera_set(session.engine, &eye, &lens), "world camera");
        int w{}, h{};
        SDL_GetWindowSizeInPixels(window, &w, &h);
        Sage2GraphicsFrame frame{};
        const auto status = session.graphics.draw(session.engine, static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), capture ? 1u : 0u, &frame);
        if (status == SAGE2_GRAPHICS_SURFACE_LOST) { reattach(); return {}; }
        session.check(status, "world draw");
        return frame;
    }
    // Draws until streaming is idle and the sun and haze have eased into the local biome (they
    // approach it exponentially, 1.25 s time constant), then lets the temporal filters converge.
    int settle(double limit_s, int converge, double ease_s = 3.5) {
        const auto t = Clock::now();
        int quiet = 0, frames = 0;
        while ((quiet < 12 || since(t) < ease_s) && since(t) < limit_s) {
            (void)draw();
            ++frames;
            const auto s = stats();
            quiet = s.inflight_nodes == 0 && s.drawn_nodes > 0 ? quiet + 1 : 0;
        }
        unsettled += quiet < 12;
        for (int i = 0; i < converge; ++i) (void)draw();
        return frames;
    }
    float sample_passes() { // returns their sum: the last finished frame's GPU ms
        std::uint32_t n = 0;
        session.check(session.telemetry.pass_timings(session.engine, nullptr, 0, &n), "pass count");
        std::vector<Sage2GpuPassTiming> t(n);
        if (n) session.check(session.telemetry.pass_timings(session.engine, t.data(), n, &n), "passes");
        float total = 0.0f;
        for (const auto& p : t) { passes[p.name].push_back(p.gpu_ms); total += p.gpu_ms; }
        return total;
    }
    std::vector<std::uint8_t> shoot(const std::filesystem::path& path) { // an empty path keeps the pixels in memory
        const auto frame = draw(true);
        if (!frame.captured_bytes) throw std::runtime_error("capture skipped");
        if (!path.empty()) session.capture(path, frame);
        std::uint32_t n{};
        session.check(session.graphics.read_pixels(session.engine, nullptr, 0, &n), "pixels");
        std::vector<std::uint8_t> rgba(n), rgb(std::size_t{n} / 4 * 3);
        session.check(session.graphics.read_pixels(session.engine, rgba.data(), n, &n), "pixels");
        for (std::size_t i = 0; i < n / 4; ++i) std::copy_n(&rgba[i * 4], 3, &rgb[i * 3]);
        width = frame.width; height = frame.height;
        return rgb;
    }
    // Mean of whole TAA jitter periods: every sub-pixel phase weighs the same whenever it starts.
    // seconds: go on for so many periods as it takes, so that flames that flicker weigh the same too.
    std::vector<std::uint8_t> mean(double seconds = 0.0) {
        const auto t = Clock::now();
        std::uint32_t frames = 0;
        std::vector<std::uint32_t> sum;
        std::vector<std::uint8_t> out;
        for (; frames < kJitterPeriod || frames % kJitterPeriod || since(t) < seconds; ++frames) {
            out = shoot({});
            sum.resize(out.size());
            for (std::size_t i = 0; i < out.size(); ++i) sum[i] += out[i];
        }
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<std::uint8_t>((sum[i] + frames / 2) / frames);
        return out;
    }
    [[nodiscard]] float psnr(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, float* rmse = nullptr) const {
        float e{}, p{}, s{};
        if (a.size() != b.size()) throw std::runtime_error("capture sizes differ");
        session.check(session.lighting.compare_images_psnr_ssim(a.data(), b.data(), width, height, &e, &p, &s), "compare");
        if (rmse) *rmse = e;
        return p;
    }
    std::uint32_t width{}, height{}, unsettled{}; // unsettled: settle() calls that ran into their limit
    std::function<void(const SDL_Event&)> on_event;
};

const Station kStations[] = {
    {"coast", 330.0, 11.0, 75.0, 112.0f, -7.0f},
    {"forest", 2780.0, 14.0, -40.0, 75.0f, -5.0f},
    {"mountain", 5200.0, 12.0, 0.0, 75.0f, 3.0f},
    {"city", 7450.0, 30.0, 330.0, 30.0f, 5.0f},
    {"islands", 9080.0, 470.0, -130.0, 92.0f, 3.0f, false},
};

void open_world(Tour& tour, const std::filesystem::path& file, bool force, const std::filesystem::path& biomes, Sage2WorldCookResult& cook) {
    auto& s = tour.session;
    const std::string path = file.string();
    const Sage2StringView view{path.data(), static_cast<std::uint32_t>(path.size()), 0};
    if (force || s.world.open(s.engine, view) != SAGE2_OK) { // missing, damaged or from another generator version
        if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path());
        std::string text;
        if (!biomes.empty()) {
            std::ifstream in(biomes, std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(in), {});
            std::array<char, 512> why{};
            if (!in) throw std::runtime_error("cannot read " + biomes.string());
            if (s.world.biomes_check({text.data(), static_cast<std::uint32_t>(text.size()), 0}, why.data(), static_cast<std::uint32_t>(why.size())) != SAGE2_OK) throw std::runtime_error(biomes.string() + ": " + why.data());
        }
        const Sage2WorldCookDesc desc{UINT64_C(0x5A6E2), 0, 0, {text.data(), static_cast<std::uint32_t>(text.size()), 0}};
        s.check(s.world.cook(s.engine, view, &desc, &cook), "world cook");
        std::printf("COOK nodes=%u chunks=%u tris=%llu raw=%.1fMiB file=%.1fMiB %.2fs\n", cook.nodes, cook.chunks, static_cast<unsigned long long>(cook.triangles),
                    static_cast<double>(cook.raw_bytes) / 1048576.0, static_cast<double>(cook.file_bytes) / 1048576.0, cook.seconds);
        s.check(s.world.open(s.engine, view), "world open");
    }
}

void fly(Tour& tour) {
    tour.place(kStations[0]);
    bool look = false, rt = false;
    tour.on_event = [&](const SDL_Event& e) {
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) { look = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN; SDL_SetWindowRelativeMouseMode(tour.window, look); }
        if (e.type == SDL_EVENT_MOUSE_MOTION && look) { tour.yaw += e.motion.xrel * 0.12f; tour.pitch = std::clamp(tour.pitch - e.motion.yrel * 0.12f, -88.0f, 88.0f); }
        if (e.type != SDL_EVENT_KEY_DOWN || e.key.repeat) return;
        if (e.key.key == SDLK_ESCAPE) tour.quit = true;
        if (e.key.key == SDLK_R) tour.rt(rt = !rt);
        if (e.key.key >= SDLK_1 && e.key.key <= SDLK_5) { tour.place(kStations[e.key.key - SDLK_1]); tour.rt(rt); }
    };
    auto last = Clock::now();
    while (!tour.quit) {
        const double dt = std::min(since(last), 0.1);
        last = Clock::now();
        const bool* k = SDL_GetKeyboardState(nullptr);
        const double speed = (k[SDL_SCANCODE_LSHIFT] ? 180.0 : 24.0) * dt, y = tour.yaw * kPi / 180.0, p = tour.pitch * kPi / 180.0;
        const double f = (k[SDL_SCANCODE_W] ? speed : 0.0) - (k[SDL_SCANCODE_S] ? speed : 0.0), r = (k[SDL_SCANCODE_D] ? speed : 0.0) - (k[SDL_SCANCODE_A] ? speed : 0.0);
        tour.eye.x += std::sin(y) * std::cos(p) * f + std::cos(y) * r;
        tour.eye.z += -std::cos(y) * std::cos(p) * f + std::sin(y) * r;
        tour.eye.y += std::sin(p) * f + (k[SDL_SCANCODE_E] ? speed : 0.0) - (k[SDL_SCANCODE_Q] ? speed : 0.0);
        tour.eye.y = std::max(tour.eye.y, tour.sample(tour.eye.x, tour.eye.y + 2.0, tour.eye.z).height + 1.7);
        (void)tour.draw();
    }
}

// ---- Self-test -----------------------------------------------------------------
constexpr double kStep = 4.0, kTraversalEnd = 10200.0; // metres of x between path samples; end of the flight

struct Frame { double x{}, y{}, z{}; float wall{}, cpu{}, gpu{}, main{}; std::uint32_t pages{}, inflight{}; std::uint64_t fallback{}; };
struct Shot { std::string biome; float gpu[2]{}, rmse{}; std::map<std::string, std::vector<float>> passes[2]; std::uint32_t drawn{}, trees{}, cards{}, grass{}; };

struct Json { // flat, ordered writer; keys and values are ASCII from this file or the driver
    std::string text{"{"};
    void raw(const std::string& key, const std::string& value) { if (text.back() != '{') text += ','; text += "\n\"" + key + "\":" + value; }
    void str(const std::string& key, const std::string& value) { raw(key, '"' + value + '"'); }
    void num(const std::string& key, double value) { char b[40]; (void)std::snprintf(b, sizeof b, "%.6g", value); raw(key, b); }
    void count(const std::string& key, std::uint64_t value) { raw(key, std::to_string(value)); }
    void spread(const std::string& key, const std::vector<float>& v) {
        Json j;
        j.num("p50", percentile(v, 0.50)); j.num("p95", percentile(v, 0.95)); j.num("p99", percentile(v, 0.99)); j.num("max", percentile(v, 1.0));
        raw(key, j.done());
    }
    [[nodiscard]] std::string done() const { return text + '}'; }
};
std::string pass_json(const std::map<std::string, std::vector<float>>& passes) {
    Json out;
    for (const auto& [name, v] : passes) { Json p; p.num("p50", percentile(v, 0.50)); p.num("p95", percentile(v, 0.95)); out.raw(name, p.done()); }
    return out.done();
}
double peak_rss_mib() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS c{};
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c) ? static_cast<double>(c.PeakWorkingSetSize) / 1048576.0 : 0.0;
#else
    rusage u{};
    if (getrusage(RUSAGE_SELF, &u) != 0) return 0.0;
#ifdef __APPLE__
    return static_cast<double>(u.ru_maxrss) / 1048576.0; // bytes on Darwin, KiB elsewhere
#else
    return static_cast<double>(u.ru_maxrss) / 1024.0;
#endif
#endif
}
std::vector<Sage2WorldNodeInfo> snapshot(const Tour& tour) {
    std::uint32_t n = 0;
    tour.session.check(tour.session.world.nodes_snapshot(tour.session.engine, nullptr, 0, &n), "node count");
    std::vector<Sage2WorldNodeInfo> nodes(n);
    tour.session.check(tour.session.world.nodes_snapshot(tour.session.engine, nodes.data(), n, &n), "nodes");
    return nodes;
}
double distance(const Sage2WorldNodeInfo& n, const Sage2WorldPosition& p) {
    const double dx = std::max({n.bounds_min.x - p.x, 0.0, p.x - n.bounds_max.x}), dy = std::max({n.bounds_min.y - p.y, 0.0, p.y - n.bounds_max.y});
    const double dz = std::max({n.bounds_min.z - p.z, 0.0, p.z - n.bounds_max.z});
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Low over the road through four biomes, then up over the floating islands and down
// onto the last one. Sampled every kStep metres of x before the flight starts, so the
// measured frames contain no path queries.
std::vector<Sage2WorldPosition> flight_path(const Tour& tour) {
    const auto& s = tour.session;
    Sage2WorldPosition target{};
    double best = 1e18, roof = 0.0;
    for (const auto& n : snapshot(tour)) {
        if (n.kind != 1 || n.level != 1 || n.bounds_max.y < 300.0) continue;
        roof = std::max(roof, n.bounds_max.y);
        const double x = 0.5 * (n.bounds_min.x + n.bounds_max.x);
        if (std::abs(x - kTraversalEnd) < best) { best = std::abs(x - kTraversalEnd); target = {x, n.bounds_max.y, 0.5 * (n.bounds_min.z + n.bounds_max.z)}; }
    }
    if (best > 1e17) throw std::runtime_error("no floating island to land on");
    target.x -= 30.0; // beside the tower on its centre
    const auto count = static_cast<std::size_t>(target.x / kStep) + 1u;
    std::vector<Sage2WorldPosition> path(count);
    std::vector<double> top(count);
    const auto ease = [](double a, double b, double x) { const double t = std::clamp((x - a) / (b - a), 0.0, 1.0); return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); };
    for (std::size_t i = 0; i < count; ++i) {
        const double x = target.x - static_cast<double>(count - 1 - i) * kStep;
        s.check(s.world.route_point(s.engine, x, &path[i]), "route");
        const double ground = std::max(path[i].y, tour.sample(x, 5000.0, path[i].z).height); // the deck where the road is a bridge
        top[i] = std::max(ground, tour.sample(x, ground + 30.0, path[i].z).standing_height);  // and any overhang across it
    }
    // The maximum over a window at least as wide as the blur keeps the smoothed line above every obstacle.
    constexpr std::ptrdiff_t reach = 9;
    const auto n = static_cast<std::ptrdiff_t>(count);
    const auto at = [&](const std::vector<double>& v, std::ptrdiff_t i) { return v[static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(i, 0, n - 1))]; };
    std::vector<double> high(count);
    for (std::ptrdiff_t i = 0; i < n; ++i) { double h = -1e9; for (auto k = -2 * reach; k <= 2 * reach; ++k) h = std::max(h, at(top, i + k)); high[static_cast<std::size_t>(i)] = h; }
    for (int round = 0; round < 2; ++round) {
        auto blurred = high;
        for (std::ptrdiff_t i = 0; i < n; ++i) { double h = 0; for (auto k = -reach; k <= reach; ++k) h += at(high, i + k); blurred[static_cast<std::size_t>(i)] = h / (2 * reach + 1); }
        high = std::move(blurred);
    }
    const double cruise = roof + 65.0; // clears the towers standing on the islands
    const double stand = tour.sample(target.x, target.y + 60.0, target.z).standing_height + 9.0;
    for (std::size_t i = 0; i < count; ++i) {
        auto& p = path[i];
        const double land = ease(target.x - 620.0, target.x, p.x);
        p.y = std::lerp(std::lerp(high[i] + 6.0, cruise, ease(8100.0, 9000.0, p.x)), stand, land);
        p.z = std::lerp(p.z, target.z, ease(target.x - 900.0, target.x - 60.0, p.x));
    }
    return path;
}

struct Traversal { std::vector<Frame> frames; double metres{}, seconds{}, min_clearance{1e9}; Sage2WorldPosition end{}; std::uint64_t fallback_frames{}; std::uint32_t peak_pages{}, peak_inflight{}, over_1ms{}, hitches{}; };
Traversal traverse(Tour& tour, double speed) {
    const auto path = flight_path(tour);
    const auto look = [&](double x) { // interpolated position on the sampled path
        const double u = std::clamp((x - path.front().x) / kStep, 0.0, static_cast<double>(path.size() - 1) - 1e-6);
        const auto i = static_cast<std::size_t>(u);
        const double t = u - static_cast<double>(i);
        return Sage2WorldPosition{std::lerp(path[i].x, path[i + 1].x, t), std::lerp(path[i].y, path[i + 1].y, t), std::lerp(path[i].z, path[i + 1].z, t)};
    };
    Traversal out;
    const double step = speed / 60.0;
    out.frames.reserve(static_cast<std::size_t>(path.back().x / step * 1.2));
    const auto aim = [&](double ease) {
        const auto ahead = look(tour.eye.x + 70.0);
        const double dx = ahead.x - tour.eye.x, dz = ahead.z - tour.eye.z, flat = std::max(std::hypot(dx, dz), 1e-3);
        if (flat < 20.0) return; // arriving: keep the last heading
        const double yaw = std::atan2(dx, -dz) * 180.0 / kPi, pitch = std::clamp(std::atan2(ahead.y - tour.eye.y, flat) * 180.0 / kPi * 0.7 - 2.0, -30.0, 25.0);
        tour.yaw += static_cast<float>((yaw - tour.yaw) * ease); tour.pitch += static_cast<float>((pitch - tour.pitch) * ease);
    };
    tour.rt(false);
    tour.eye = path.front();
    aim(1.0);
    (void)tour.settle(20.0, 30);
    tour.passes.clear();
    auto before = tour.stats();
    const auto start = Clock::now();
    bool flying = true;
    double x = path.front().x;
    while (true) { // one frame past the end: pass timings and streaming cost are reported a frame late
        const auto from = tour.eye;
        if (flying) {
            const auto probe = look(x + 0.5 * step); // constant arc speed: scale the x step by the local slope
            const auto next = look(x + 0.5 * step + 1.0);
            x += step / std::sqrt((next.x - probe.x) * (next.x - probe.x) + (next.y - probe.y) * (next.y - probe.y) + (next.z - probe.z) * (next.z - probe.z));
            x = std::min(x, path.back().x);
            tour.eye = look(x);
            aim(0.08);
            out.metres += std::sqrt((tour.eye.x - from.x) * (tour.eye.x - from.x) + (tour.eye.y - from.y) * (tour.eye.y - from.y) + (tour.eye.z - from.z) * (tour.eye.z - from.z));
        }
        const auto t = Clock::now();
        (void)tour.draw();
        const auto wall = static_cast<float>(since(t) * 1000.0);
        const auto s = tour.stats();
        if (!out.frames.empty()) { out.frames.back().main = s.main_ms_last; out.frames.back().gpu = tour.sample_passes(); }
        if (!flying) break;
        Sage2FramePacingStats pacing{};
        tour.session.check(tour.session.telemetry.frame_pacing(tour.session.engine, &pacing), "pacing");
        out.frames.push_back({tour.eye.x, tour.eye.y, tour.eye.z, wall, pacing.last_cpu_ms, 0.0f, 0.0f, s.resident_pages, s.inflight_nodes, s.coarse_fallback_frames - before.coarse_fallback_frames});
        out.fallback_frames += out.frames.back().fallback;
        before.coarse_fallback_frames = s.coarse_fallback_frames;
        out.peak_pages = std::max(out.peak_pages, s.resident_pages); out.peak_inflight = std::max(out.peak_inflight, s.inflight_nodes);
        flying = x < path.back().x;
    }
    out.seconds = since(start);
    out.end = tour.eye;
    for (const auto& f : out.frames) { out.over_1ms += f.main > 1.0f; out.hitches += f.wall > 33.3f; }
    for (std::size_t i = 0; i < path.size(); i += 5) out.min_clearance = std::min(out.min_clearance, path[i].y - tour.sample(path[i].x, path[i].y, path[i].z).standing_height);
    return out;
}

struct Foci { std::uint32_t parked{}, parked_resident{}, camera{}, camera_resident{}, mixed{}, still_resident{}, pages{}; bool idle{}; };
// Bit 0 of foci_mask is the camera, bit 1 + i the i-th position given to set_foci.
Foci multi_focus(Tour& tour) {
    const auto& s = tour.session;
    tour.place(kStations[0]);
    (void)tour.settle(20.0, 0, 0.0);
    Sage2WorldPosition parked{};
    s.check(s.world.route_point(s.engine, 7600.0, &parked), "route");
    parked.y += 2.0;
    constexpr double near = 128.0; // well inside the 1.55 * 256 m refinement distance of a level-1 tile
    const auto is_fine = [&](const Sage2WorldNodeInfo& n, const Sage2WorldPosition& p) { return n.level == 0 && n.kind == 0 && distance(n, p) < near; };
    Foci out;
    for (const auto& n : snapshot(tour)) if (is_fine(n, parked) && n.state >= 2) throw std::runtime_error("parked focus was resident before it existed");
    s.check(s.world.set_foci(s.engine, &parked, 1), "park focus");
    (void)tour.settle(25.0, 0, 0.0);
    out.idle = tour.stats().inflight_nodes == 0;
    for (const auto& n : snapshot(tour)) {
        if (n.state >= 2) out.pages += n.pages;
        if (is_fine(n, parked)) { ++out.parked; out.parked_resident += n.state >= 2 && n.foci_mask == 2u; }
        if (is_fine(n, tour.eye)) { ++out.camera; out.camera_resident += n.state >= 2 && n.foci_mask == 1u; }
        out.mixed += n.level == 0 && (n.foci_mask & 3u) == 3u; // kilometres apart: no fine node may serve both
    }
    s.check(s.world.set_foci(s.engine, nullptr, 0), "release focus");
    const auto fine_left = [&] { std::uint32_t c = 0; for (const auto& n : snapshot(tour)) c += is_fine(n, parked) && n.state >= 2; return c; };
    out.still_resident = out.parked;
    for (int i = 0; i < 400 && out.still_resident; ++i) { (void)tour.draw(); if (i % 20 == 19) out.still_resident = fine_left(); }
    return out;
}

struct Jitter { Sage2WorldPosition origin[2]{}; float origin_psnr{}, origin_rmse{}, mean_psnr{}, origin_mean_psnr{}, still_psnr{}, still_rmse{}, windy_psnr{}; double entity_error_mm{}; };
Jitter zero_jitter(Tour& tour, const std::filesystem::path& captures) {
    const auto& s = tour.session;
    Jitter out;
    Sage2WorldSettings normal{}, calm{};
    s.check(s.world.settings_get(s.engine, &normal), "world settings");
    calm = normal;
    calm.foliage_density = 0.0f;   // wind sway is animation, not jitter,
    calm.biome_atmosphere = 0;     // and so is the sun easing between biomes
    s.check(s.world.settings_set(s.engine, &calm), "calm world");
    // The view sits half-way between two 256 m origin lattice points. Arriving from a point
    // nearer to either one, after a jump long enough to force a rebase, selects that one.
    const Station view{"origin", 39.5 * 256.0, 26.0, 0.0, 285.0f, 3.0f};
    // Clouds stay in the picture, but drift: each picture is taken at the same moment of the weather.
    Sage2WeatherState moment{};
    s.check(s.fields.weather_state_get(s.engine, &moment), "weather");
    const auto same_moment = [&] { s.check(s.fields.weather_state_set(s.engine, &moment), "weather"); for (int i = 0; i < 64; ++i) (void)tour.draw(); };
    std::vector<std::uint8_t> image[2], mean[2];
    for (int side = 0; side < 2; ++side) {
        const double dir = side ? 1.0 : -1.0;
        for (const double offset : {900.0 * dir, 100.0 * dir, 0.0}) {
            tour.place(view);
            tour.eye.x += offset;
            (void)tour.draw();
        }
        (void)tour.settle(20.0, 64, 1.0);
        Sage2WorldPosition eye{};
        s.check(s.world.camera_get(s.engine, &eye, &out.origin[side]), "camera");
        if (eye.x != view.x) throw std::runtime_error("the 64-bit camera was rounded");
        same_moment();
        image[side] = tour.shoot(captures / (side ? "m8_origin_b.ppm" : "m8_origin_a.ppm"));
        mean[side] = tour.mean();
    }
    out.origin_psnr = tour.psnr(image[0], image[1], &out.origin_rmse);
    out.origin_mean_psnr = tour.psnr(mean[0], mean[1]);
    same_moment();
    (void)tour.shoot({});
    out.mean_psnr = tour.psnr(mean[1], tour.mean()); // the control: same origin, later frames
    const auto now = tour.shoot({});
    out.still_psnr = tour.psnr(now, tour.shoot(captures / "m8_static_next.ppm"), &out.still_rmse);
    s.check(s.world.settings_set(s.engine, &normal), "restore world");
    (void)tour.settle(20.0, 64, 0.0);
    const auto windy = tour.shoot(captures / "m8_static_wind.ppm");
    out.windy_psnr = tour.psnr(windy, tour.shoot(captures / "m8_static_wind_next.ppm"));

    Sage2Entity entity{};
    s.check(s.core.entity_create(s.engine, &entity), "entity");
    for (int i = 0; i < 64; ++i) {
        Sage2WorldTransform set{}, get{};
        set.position = {10000.0 + i * 0.0001234567, 41.0 - i * 0.0000765, -3.0 + i * 0.00031};
        set.rotation.w = 1.0f; set.scale = {1.0f, 1.0f, 1.0f};
        s.check(s.world.entity_transform_set(s.engine, entity, &set), "entity set");
        s.check(s.world.entity_transform_get(s.engine, entity, &get), "entity get");
        out.entity_error_mm = std::max({out.entity_error_mm, 1000.0 * std::abs(set.position.x - get.position.x), 1000.0 * std::abs(set.position.y - get.position.y), 1000.0 * std::abs(set.position.z - get.position.z)});
    }
    s.check(s.core.entity_destroy(s.engine, entity), "entity destroy");
    return out;
}

void self_test(Tour& tour, const std::filesystem::path& captures, const Sage2WorldCookResult& cooked, double speed) {
    const auto& s = tour.session;
    const auto start = Clock::now();
    std::filesystem::create_directories(captures);
    const auto memory = [&] { Sage2MemoryStats m{}; s.check(s.telemetry.memory_stats(s.engine, &m), "memory"); return m; };
    const auto lit = [&] { Sage2LightingStats l{}; s.check(s.lighting.stats_get(s.engine, &l), "lighting"); return l; };

    // 1. Every biome in both lighting modes, from the same resident world.
    std::vector<Shot> shots;
    std::int64_t switch_allocations = 0, switch_bytes = 0;
    std::uint32_t switches = 0, rays = 0;
    for (const auto& station : kStations) {
        Shot shot; shot.biome = station.name;
        tour.place(station);
        (void)tour.settle(25.0, 0);
        std::vector<std::uint8_t> image[2];
        auto held = memory();
        for (int rt = 0; rt < 2; ++rt) {
            tour.rt(rt != 0);
            for (int i = 0; i < 40; ++i) (void)tour.draw();
            const auto now = memory();
            if (rt) {
                switch_allocations = std::max(switch_allocations, std::abs(static_cast<std::int64_t>(now.vma_allocation_count) - static_cast<std::int64_t>(held.vma_allocation_count)));
                switch_bytes = std::max(switch_bytes, std::abs(static_cast<std::int64_t>(now.vma_usage_bytes) - static_cast<std::int64_t>(held.vma_usage_bytes)));
                ++switches;
                rays = std::max(rays, lit().rt_rays_traced_k);
            }
            held = now;
            tour.passes.clear();
            std::vector<float> total;
            for (int i = 0; i < 24; ++i) { (void)tour.draw(); total.push_back(tour.sample_passes()); }
            shot.gpu[rt] = percentile(total, 0.5);
            shot.passes[rt] = tour.passes;
            image[rt] = tour.shoot(captures / ("m8_" + station.name + (rt ? "_rt.ppm" : ".ppm")));
        }
        (void)tour.psnr(image[0], image[1], &shot.rmse);
        const auto w = tour.stats();
        shot.drawn = w.drawn_nodes; shot.trees = w.foliage_meshes_drawn; shot.cards = w.impostors_drawn; shot.grass = w.grass_drawn;
        std::printf("BIOME %s gpu off=%.2f on=%.2f ms rmse=%.4f\n", station.name.c_str(), static_cast<double>(shot.gpu[0]), static_cast<double>(shot.gpu[1]), static_cast<double>(shot.rmse));
        shots.push_back(std::move(shot));
    }
    tour.rt(false);

    // 2. The flight, then a look around from the last island.
    const auto flight = traverse(tour, speed);
    const auto flight_passes = tour.passes;
    std::vector<float> main_ms, cpu, wall, gpu;
    for (const auto& f : flight.frames) { main_ms.push_back(f.main); cpu.push_back(f.cpu); wall.push_back(f.wall); gpu.push_back(f.gpu); }
    const double end_clearance = flight.end.y - tour.sample(flight.end.x, flight.end.y, flight.end.z).standing_height;
    (void)tour.settle(20.0, 40);
    (void)tour.shoot(captures / "m8_traversal_end.ppm");
    std::printf("TRAVERSAL %.0f m, %zu frames in %.1f s, streaming p99=%.3f max=%.3f ms over1ms=%u hitches=%u\n", flight.metres, flight.frames.size(), flight.seconds,
                static_cast<double>(percentile(main_ms, 0.99)), static_cast<double>(percentile(main_ms, 1.0)), flight.over_1ms, flight.hitches);

    // 3. and 4.
    const auto jitter = zero_jitter(tour, captures);
    const auto foci = multi_focus(tour);

    const auto world = tour.stats();
    const auto info = s.info();
    Json j;
    j.str("device", info.device_name);
#ifdef NDEBUG
    j.str("build_type", "optimised (NDEBUG)");
#else
    j.str("build_type", "Debug (assertions on; CPU figures are inflated)");
#endif
    const char* unlocked = std::getenv("SAGE2_PRESENT_IMMEDIATE");
    j.raw("validation_enabled", info.validation_enabled ? "true" : "false");
    j.raw("present_immediate_requested", unlocked && *unlocked == '1' ? "true" : "false");
    j.count("width", tour.width); j.count("height", tour.height);
    j.count("validation_errors", info.validation_errors); j.count("validation_warnings", info.validation_warnings);
    { Json c; c.count("nodes", cooked.nodes); c.count("volume_nodes", cooked.volume_nodes); c.count("chunks", cooked.chunks); c.count("triangles", cooked.triangles);
      c.count("raw_bytes", cooked.raw_bytes); c.count("file_bytes", cooked.file_bytes); c.num("seconds", cooked.seconds); j.raw("cook", c.done()); }
    { Json t; t.num("metres", flight.metres); t.num("speed_mps", speed); t.num("simulated_dt_s", 1.0 / 60.0); t.count("frames", flight.frames.size()); t.num("wall_seconds", flight.seconds);
      t.num("min_clearance_m", flight.min_clearance); t.num("end_x", flight.end.x); t.num("end_y", flight.end.y); t.num("end_z", flight.end.z); t.num("end_clearance_m", end_clearance);
      t.spread("streaming_main_ms", main_ms); t.count("streaming_frames_over_1ms", flight.over_1ms);
      t.spread("cpu_frame_ms", cpu); t.spread("wall_frame_ms", wall); t.spread("gpu_frame_ms", gpu); t.count("hitches_over_33ms", flight.hitches);
      t.count("peak_pages", flight.peak_pages); t.count("peak_inflight", flight.peak_inflight); t.count("coarse_fallback_frames", flight.fallback_frames);
      t.raw("gpu_passes", pass_json(flight_passes)); j.raw("traversal", t.done()); }
    { Json w; w.count("total_nodes", world.total_nodes); w.count("nodes_streamed_in", world.nodes_streamed_in); w.count("nodes_evicted", world.nodes_evicted);
      w.count("bytes_read", world.bytes_read); w.count("pages_decoded_in_place", world.pages_decoded_in_place); w.count("pages_copied", world.pages_copied); w.count("ground_pages_composed", world.ground_pages_composed); w.num("io_p50_ms", world.io_p50_ms); w.num("io_p95_ms", world.io_p95_ms); w.num("io_max_ms", world.io_max_ms);
      w.count("io_deadline_missed", world.io_deadline_missed); w.count("budget_stalls", world.budget_stalls); w.count("decode_failures", world.decode_failures);
      w.count("peak_resident_pages", world.peak_resident_pages); w.count("page_budget", world.page_budget); w.count("origin_rebases", world.origin_rebases);
      w.count("surface_tiles_uploaded", world.surface_tiles_uploaded); w.num("main_ms_p99_run", world.main_ms_p99); w.num("main_ms_max_run", world.main_ms_max); j.raw("world", w.done()); }
    { Json all;
      for (const auto& b : shots) { Json o; o.num("gpu_ms_rt_off", b.gpu[0]); o.num("gpu_ms_rt_on", b.gpu[1]); o.num("rt_delta_rmse", b.rmse); o.count("drawn_nodes", b.drawn);
        o.count("tree_meshes", b.trees); o.count("impostors", b.cards); o.count("grass", b.grass); o.raw("passes_rt_off", pass_json(b.passes[0])); o.raw("passes_rt_on", pass_json(b.passes[1])); all.raw(b.biome, o.done()); }
      j.raw("biomes", all.done()); }
    { Json r; r.count("switches_measured", switches); r.count("mode_switches", lit().rt_mode_switches); r.count("allocation_delta", static_cast<std::uint64_t>(switch_allocations));
      r.count("bytes_delta", static_cast<std::uint64_t>(switch_bytes)); r.count("rays_k", rays); j.raw("rt_toggle", r.done()); }
    { Json f; f.raw("idle", foci.idle ? "true" : "false"); f.count("parked_level0", foci.parked); f.count("parked_level0_resident_own_bit", foci.parked_resident); f.count("camera_level0", foci.camera);
      f.count("camera_level0_resident_bit0", foci.camera_resident); f.count("level0_shared", foci.mixed); f.count("resident_pages", foci.pages); f.count("parked_level0_after_removal", foci.still_resident); j.raw("multi_focus", f.done()); }
    { Json z; z.num("origin_a_x", jitter.origin[0].x); z.num("origin_b_x", jitter.origin[1].x); z.num("origin_psnr_db", jitter.origin_psnr); z.num("origin_rmse", jitter.origin_rmse); z.num("origin_mean_psnr_db", jitter.origin_mean_psnr); z.num("control_mean_psnr_db", jitter.mean_psnr);
      z.num("static_psnr_db", jitter.still_psnr); z.num("static_rmse", jitter.still_rmse); z.num("static_wind_psnr_db", jitter.windy_psnr); z.num("entity_error_mm", jitter.entity_error_mm); j.raw("zero_jitter", z.done()); }
    j.count("settle_timeouts", tour.unsettled);
    j.num("peak_rss_mib", peak_rss_mib()); j.num("vma_usage_mib", static_cast<double>(memory().vma_usage_bytes) / 1048576.0);
    j.num("test_seconds", since(start) + cooked.seconds);
    std::ofstream(captures / "m8_player_result.json") << j.done() << '\n';
    std::ofstream csv(captures / "m8_timeline.csv");
    csv << "frame,x,y,z,wall_ms,cpu_ms,gpu_ms,streaming_main_ms,resident_pages,inflight_nodes,coarse_fallback\n";
    for (std::size_t i = 0; i < flight.frames.size(); ++i) {
        const auto& f = flight.frames[i];
        char row[224];
        (void)std::snprintf(row, sizeof row, "%zu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.4f,%u,%u,%llu\n", i, f.x, f.y, f.z, static_cast<double>(f.wall), static_cast<double>(f.cpu),
                            static_cast<double>(f.gpu), static_cast<double>(f.main), f.pages, f.inflight, static_cast<unsigned long long>(f.fallback));
        csv << row;
    }
    if (!csv) throw std::runtime_error("cannot write the timeline");
    std::printf("DONE m8 self-test in %.1f s; tools/check_m8_player.py judges %s\n", since(start) + cooked.seconds, (captures / "m8_player_result.json").string().c_str());
}
#include "field_tour.inl"

void run_shots(Tour& tour, const std::string& list, const std::filesystem::path& dir, bool runner, int timed) {
    std::ifstream in(list);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream row(line);
        Station s; std::string y, rt;
        if (line.empty() || line[0] == '#' || !(row >> s.name >> s.x >> y >> s.z >> s.yaw >> s.pitch)) continue;
        row >> rt;
        s.above = y[0] == '+'; s.height = std::strtod(y.c_str(), nullptr); s.rt = rt == "rt" || std::strtol(rt.c_str(), nullptr, 10) != 0;
        tour.place(s);
        const auto t = Clock::now();
        const int frames = tour.settle(20.0, 40);
        tour.passes.clear();
        for (int i = 0; i < 6; ++i) { (void)tour.draw(); (void)tour.sample_passes(); }
        if (runner) { // NAME_alone is the same moment without the runner
            const FieldTour f{tour, tour.session, dir};
            const auto before = f.weather();
            for (const bool runs : {false, true}) {
                tour.session.check(tour.session.fields.weather_state_set(tour.session.engine, &before), "state"); // also sets the drift of the mist
                f.cross(runs);
                if (!runs) (void)tour.shoot(dir / (s.name + "_alone.ppm"));
            }
        }
        (void)tour.shoot(dir / (s.name + ".ppm"));
        const auto w = tour.stats();
        std::printf("SHOT %s eye=%.1f,%.1f,%.1f settle=%d/%.1fs drawn=%u pages=%u trees=%u cards=%u grass=%u ground=%u+%u errors=%llu\n", s.name.c_str(), tour.eye.x, tour.eye.y, tour.eye.z,
                    frames, since(t), w.drawn_nodes, w.resident_pages, w.foliage_meshes_drawn, w.impostors_drawn, w.grass_drawn, w.ground_pages_resident, w.ground_pages_waiting,
                    static_cast<unsigned long long>(tour.session.info().validation_errors));
        float total = 0;
        for (const auto& [name, ms] : tour.passes) { const float p = percentile(ms, 0.5); total += p; if (p > 0.3f || name.find("Fog") != std::string::npos || name.find("Air") != std::string::npos || name.find("Bloom") != std::string::npos) std::printf("  %s %.2f", name.c_str(), static_cast<double>(p)); }
        std::printf("  GPU %.2f ms\n", static_cast<double>(total));
        if (timed > 0) { // whole frames one after another: what a player waits for, without trusting the stamps of single passes
            std::vector<float> wall;
            for (int i = -timed / 2; i < timed; ++i) { // the first ones bring the GPU up to its clock
                const auto begin = Clock::now();
                (void)tour.draw();
                if (i >= 0) wall.push_back(static_cast<float>(since(begin) * 1000.0));
            }
            std::printf("  FRAMES %s %ux%u median %.2f fastest tenth %.2f slowest tenth %.2f ms\n", s.name.c_str(), tour.width, tour.height, static_cast<double>(percentile(wall, 0.5)), static_cast<double>(percentile(wall, 0.1)), static_cast<double>(percentile(wall, 0.9)));
        }
    }
}
// Walks along a river and looks from side to side, so that water comes into view and leaves it, and times every frame:
// with mirrored water and without in turn. NAME x z yaw height of the bank.
void run_pace(Tour& tour, const Station& bank) {
    constexpr int kFrames = 240;
    for (int lap = 0; lap < 4; ++lap) {
        const bool mirrored = lap % 2 == 0;
        tour.water_mirror(mirrored);
        std::vector<float> wall, gpu;
        std::vector<int> mirror;
        const auto at = [&](int i) {
            const double t = i / 60.0, yaw = bank.yaw * kPi / 180.0;
            tour.eye = {bank.x + std::sin(yaw + 1.2) * t * 2.0, bank.height, bank.z - std::cos(yaw + 1.2) * t * 2.0};
            tour.yaw = bank.yaw + static_cast<float>(std::sin(t * 1.8) * 25.0); tour.pitch = 8.0f - static_cast<float>(std::cos(t * 1.8) * 22.0);
        };
        at(0); tour.rt(false);
        const auto arrived = Clock::now();
        const int waited = tour.settle(lap ? 4.0 : 20.0, lap ? 20 : 60, lap ? 0.0 : 3.5);
        std::printf("PACE %s lap %d settled after %d frames, %.1f s\n", bank.name.c_str(), lap, waited, since(arrived)); (void)std::fflush(stdout);
        for (int i = 0; i < kFrames; ++i) {
            at(i);
            const auto begin = Clock::now();
            (void)tour.draw();
            wall.push_back(static_cast<float>(since(begin) * 1000.0));
            tour.passes.clear(); gpu.push_back(tour.sample_passes()); // of the frame before
            mirror.push_back(tour.passes.contains("WorldMirrorRaster"));
        }
        int over = 0, hitches = 0, turns = 0;
        for (std::size_t i = 0; i < wall.size(); ++i) { over += wall[i] > 16.7f; hitches += wall[i] > 33.3f; turns += i && mirror[i] != mirror[i - 1]; }
        std::printf("PACE %s lap %d mirror %s: wall median %.2f p95 %.2f p99 %.2f worst %.2f ms, over 16.7: %d, over 33.3: %d of %d; gpu median %.2f p99 %.2f; mirrored frames %d, turned on or off %d times\n", bank.name.c_str(), lap, mirrored ? "on " : "off",
            static_cast<double>(percentile(wall, 0.5)), static_cast<double>(percentile(wall, 0.95)), static_cast<double>(percentile(wall, 0.99)), static_cast<double>(percentile(wall, 1.0)), over, hitches, kFrames,
            static_cast<double>(percentile(gpu, 0.5)), static_cast<double>(percentile(gpu, 0.99)), static_cast<int>(std::ranges::count(mirror, 1)), turns);
        std::vector<int> order(wall.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
        std::ranges::sort(order, [&](int a, int b) { return wall[static_cast<std::size_t>(a)] > wall[static_cast<std::size_t>(b)]; });
        for (int k = 0; k < 6; ++k) { const auto i = static_cast<std::size_t>(order[static_cast<std::size_t>(k)]); std::printf("  slow frame %zu: wall %.2f gpu %.2f mirrored %d\n", i, static_cast<double>(wall[i]), static_cast<double>(i + 1 < gpu.size() ? gpu[i + 1] : 0.0f), i + 1 < mirror.size() ? mirror[i + 1] : -1); }
        (void)std::fflush(stdout);
    }
    tour.water_mirror(true);
}
} // namespace

int run_world_tour(int argc, char** argv) {
    bool test = false, field_test = false, only_streams = false, only_splashes = false, only_banners = false, only_mirrors = false, cook = false, validation = false;
    int width = 1280, height = 720;
    double speed = 120.0;
    std::string shots, fx;
    double mist = 0.0, sun = 1000.0;
    double wind = -1.0, heading = 30.0, clouds = -1.0, rain = 0.0; // below zero: the weather the engine starts with
    bool plain_haze = false, clear_sky = false, runner = false, bare = false, plain_rock = false, plain_water = false, no_bloom = false, pace = false;
    int timed = 0, first = 0;
    std::filesystem::path captures = "captures/m8", file, biomes;
    bool direct_ground = false; // no virtual texture: every pixel works out the ground
    for (int i = 1; i < argc; ++i) {
        const std::string arg{argv[i]};
        const bool more = i + 1 < argc;
        if (arg == "--m8-self-test") test = validation = true;
        else if (arg == "--m9-self-test") field_test = validation = true;
        else if (arg == "--only-splashes") only_splashes = true; // water thrown up, alone
        else if (arg == "--only-banners") only_banners = true;   // cloth, alone
        else if (arg == "--only-mirrors") only_mirrors = true;   // calm water, alone
        else if (arg == "--only-streams") only_streams = true; // the river and the poured water of --m9-self-test alone
        else if (arg == "--cook") cook = true;
        else if (arg == "--biomes" && more) { biomes = argv[++i]; cook = true; }
        else if (arg == "--validation") validation = true;
        else if (arg == "--no-validation") validation = false;
        else if (arg == "--world-shots" && more) shots = argv[++i];
        else if (arg == "--direct-ground") direct_ground = true;
        else if (arg == "--fx" && more) fx = argv[++i];
        else if (arg == "--mist" && more) mist = std::clamp(std::strtod(argv[++i], nullptr), 0.0, 1.0);
        else if (arg == "--plain-haze") plain_haze = true;
        else if (arg == "--clouds" && more) clouds = std::clamp(std::strtod(argv[++i], nullptr), 0.0, 1.0);
        else if (arg == "--wind" && more) wind = std::clamp(std::strtod(argv[++i], nullptr), 0.0, 40.0);
        else if (arg == "--wind-heading" && more) heading = std::clamp(std::strtod(argv[++i], nullptr), -720.0, 720.0);
        else if (arg == "--rain" && more) rain = std::clamp(std::strtod(argv[++i], nullptr), 0.0, 1.0);
        else if (arg == "--clear-sky") clear_sky = true;
        else if (arg == "--runner") runner = true;
        else if (arg == "--timed" && more) timed = std::clamp(static_cast<int>(std::strtol(argv[++i], nullptr, 10)), 0, 2000); // frames to time in each shot
        else if (arg == "--bare") bare = true;
        else if (arg == "--plain-rock") plain_rock = true;
        else if (arg == "--plain-water") plain_water = true;
        else if (arg == "--no-bloom") no_bloom = true;
        else if (arg == "--first-frames" && more) first = std::clamp(static_cast<int>(std::strtol(argv[++i], nullptr, 10)), 1, 10000); // draws so many and leaves
        else if (arg == "--pace") pace = true; // frame times beside a river, with mirrored water and without
        else if (arg == "--sun" && more) sun = std::clamp(std::strtod(argv[++i], nullptr), -20.0, 90.0);
        else if (arg == "--world-file" && more) file = argv[++i];
        else if (arg == "--capture-dir" && more) captures = argv[++i];
        else if (arg == "--speed" && more) speed = std::clamp(std::strtod(argv[++i], nullptr), 5.0, 400.0);
        else if (arg == "--size" && more) (void)std::sscanf(argv[++i], "%dx%d", &width, &height);
    }
    if (file.empty()) file = captures / "world.sage2world";
    if (test || field_test) { // vsync lowers the GPU clock, which would make the timings meaningless; an explicit setting wins
#ifdef _WIN32
        if (!std::getenv("SAGE2_PRESENT_IMMEDIATE")) (void)_putenv_s("SAGE2_PRESENT_IMMEDIATE", "1");
#else
        (void)setenv("SAGE2_PRESENT_IMMEDIATE", "1", 0);
#endif
    }
    sage2::window::ignore_saved_windows();
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    if (!SDL_Vulkan_LoadLibrary(SAGE2_VULKAN_LIBRARY)) throw std::runtime_error(SDL_GetError());
    // One drawable pixel per window pixel, so evidence sizes do not depend on the display.
    auto* window = SDL_CreateWindow("SAGE2 · M8 streamed world (SDL3)", width, height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!window) throw std::runtime_error(SDL_GetError());
    if (int w = 0, h = 0; SDL_SyncWindow(window) && SDL_GetWindowSizeInPixels(window, &w, &h) && (w != width || h != height))
        std::fprintf(stderr, "world tour: the display has room for %dx%d, not for %dx%d; every picture and time is for the smaller size\n", w, h, width, height);
    int result = 0;
    try {
        Tour tour{window, validation};
        Sage2WorldCookResult cooked{};
        open_world(tour, file, cook || test, biomes, cooked);
        if (direct_ground || bare) {
            Sage2WorldSettings look{};
            tour.session.check(tour.session.world.settings_get(tour.session.engine, &look), "world settings");
            if (direct_ground) look.terrain_direct = 1u;
            if (bare) look.foliage_density = 0.0f;
            tour.session.check(tour.session.world.settings_set(tour.session.engine, &look), "world settings");
        }
        if (!fx.empty()) sage2::window::enable_fx(tour.session, fx);
        if (mist > 0.0 || clouds >= 0.0 || rain > 0.0 || wind >= 0.0) {
            FieldTour field{tour, tour.session, captures};
            field.heading = static_cast<float>(heading);
            field.target(static_cast<float>(wind >= 0.0 ? wind : 4.0), static_cast<float>(rain), 14.0f, static_cast<float>(mist), static_cast<float>(clouds >= 0.0 ? clouds : 0.35));
            field.advance(rain > 0.0 ? 60.0f : 0.1f);
        }
        if (plain_rock) tour.rock_relief(false);
        if (plain_water) tour.water_mirror(false);
        if (no_bloom) (void)tour.bloom(0.0f);
        if (plain_haze || clear_sky) { const Sage2FieldSettings f{1u, plain_haze ? 1u : 0u, clear_sky ? 1u : 0u, 0u}; tour.session.check(tour.session.fields.settings_set(tour.session.engine, &f), "field settings"); }
        if (sun <= 90.0) tour.hour(static_cast<float>(sun));
        if (test) self_test(tour, captures, cooked, speed);
        else if (field_test) field_self_test(tour, captures, only_streams, only_splashes, only_banners, only_mirrors);
        else if (first > 0) { tour.place({"start", 3176.0, 11.6, 250.0, 60.0f, 0.0f, false}); for (int i = 0; i < first; ++i) (void)tour.draw(); std::printf("FIRST %d frames\n", first); }
        else if (pace) run_pace(tour, {"bank", 3176.0, 11.6, 250.0, 60.0f, 0.0f, false});
        else if (!shots.empty()) run_shots(tour, shots, captures, runner, timed);
        else fly(tour);
    } catch (const std::exception& e) { std::fprintf(stderr, "world tour: %s\n", e.what()); result = 1; }
    SDL_DestroyWindow(window);
    SDL_Vulkan_UnloadLibrary();
    SDL_Quit();
    return result;
}
