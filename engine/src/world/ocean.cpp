// SPDX-License-Identifier: Apache-2.0
#include "ocean.hpp"
#include "../core/jobs.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>

namespace sage2::world {
namespace {
constexpr float kGravity = 9.81f, kPi = 3.14159265f;
constexpr std::uint32_t N = kSeaSide;
float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }
float smooth(float v) noexcept { v = clamp01(v); return v * v * (3.0f - 2.0f * v); }
float mix(float a, float b, float t) noexcept { return a + (b - a) * t; }
double fraction(double v) noexcept { return v - std::floor(v); }
template<class F> void parallel(core::JobSystem* jobs, std::uint32_t count, F&& f) {
    auto thunk = [](std::uint32_t a, std::uint32_t b, std::uint32_t, void* user) noexcept { for (; a < b; ++a) (*static_cast<std::remove_reference_t<F>*>(user))(a); };
    if (!jobs || jobs->worker_count() == 0 || jobs->parallel_for(count, 1, thunk, &f) != SAGE2_OK)
        for (std::uint32_t i = 0; i < count; ++i) f(i);
}

// ---- Shared with shaders/world_ocean.slangh, line for line ---------------------------
std::uint32_t sea_hash(std::int32_t x, std::int32_t z, std::uint32_t seed) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(z) * 668265263u + seed * 3266489917u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h = (h ^ (h >> 16)) * 2654435769u;
    return h ^ (h >> 15);
}
// Value noise in [0, 1] on a lattice of 256 cells.
float surf_noise(float x, float z, std::uint32_t seed) noexcept {
    const float bx = std::floor(x), bz = std::floor(z), u = smooth(x - bx), v = smooth(z - bz);
    const std::int32_t x0 = static_cast<std::int32_t>(bx), z0 = static_cast<std::int32_t>(bz);
    const auto at = [&](std::int32_t i, std::int32_t j) { return static_cast<float>(sea_hash((x0 + i) & 255, (z0 + j) & 255, seed) & 1023u) * (1.0f / 1023.0f); };
    return mix(mix(at(0, 0), at(1, 0), u), mix(at(0, 1), at(1, 1), u), v);
}
// Energy of the sea at a wave vector, m^4: Pierson and Moskowitz' spectrum with a fetch, and swell from far away.
float sea_density(const SeaModel& m, float kx, float kz, bool sharp) noexcept {
    const float k2 = kx * kx + kz * kz, k = std::sqrt(k2);
    float q = 0.5f + 0.5f * (kx * m.wind[0] + kz * m.wind[1]) / k; // half of the cosine's wave: long waves keep closer to the wind
    q *= q; q *= q;
    const float spread = sharp ? q * q * 0.8104f : q * 0.5821f;
    const float dx = kx - m.swell[0], dz = kz - m.swell[1];
    return m.wind[3] / (k2 * k2) * falling_exp(-m.wind[2] / k2) * spread + m.swell[3] * falling_exp(-(dx * dx + dz * dz) * m.swell[2]);
}
struct Surf { float height, slope, crest; }; // m, change of height per turn, 0 .. 1 where the water has just broken
// One wave of the surf. `turn` counts waves; the front is steep and the back is long.
Surf surf_wave(float turn, float tall, float shallow) noexcept {
    const float f = turn - std::floor(turn), front = mix(0.34f, 0.13f, shallow);
    const bool rising = f < front;
    const float v = rising ? f / front : (1.0f - f) / (1.0f - front);
    const float p = smooth(v), dp = 6.0f * v * (1.0f - v) * (rising ? 1.0f / front : -1.0f / (1.0f - front));
    return {tall * p, tall * dp, rising ? smooth(v * 2.0f - 1.0f) : v};
}
// ---- End of the shared part ----------------------------------------------------------

// How many standard deviations the water must fold to break at 0, 4, 8 ... 32 m/s, so that with the foam that lingers the share
// of white is Monahan and O'Muircheartaigh's 3.84e-6 wind^3.41. tests/ocean_vk_test.cpp measures it.
constexpr float kWhite[9] = {6.0f, 3.10f, 2.32f, 1.99f, 1.75f, 1.53f, 1.33f, 1.12f, 0.90f};
constexpr std::int8_t kHeadings[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};

// Shares of the two directions next to (-x, -z), which is where the waves come from.
void fetch_weights(float x, float z, float (&out)[8]) noexcept {
    float sum = 0.0f;
    for (std::size_t i = 0; i < 8; ++i) {
        const float d = (kHeadings[i][0] && kHeadings[i][1]) ? 0.70710678f : 1.0f;
        const float c = -(x * static_cast<float>(kHeadings[i][0]) + z * static_cast<float>(kHeadings[i][1])) * d;
        out[i] = std::max(c - 0.70710678f, 0.0f);
        sum += out[i];
    }
    for (float& w : out) w = sum > 0.0f ? w / sum : 0.125f;
}

// In place over the first index of [N][N], e^(+i): every column is one line.
void transform(float*& re, float*& im, float*& re2, float*& im2) noexcept {
    for (std::uint32_t half = N / 2, s = 1; half >= 1; half /= 2, s *= 2) {
        for (std::uint32_t p = 0; p < half; ++p) {
            const std::uint32_t turn = p * (0x80000000u / half);
            const float c = sine_turn(turn + 0x40000000u), w = sine_turn(turn);
            for (std::uint32_t q = 0; q < s; ++q) {
                const float *ar = re + (q + s * p) * N, *ai = im + (q + s * p) * N, *br = re + (q + s * (p + half)) * N, *bi = im + (q + s * (p + half)) * N;
                float *xr = re2 + (q + s * 2 * p) * N, *xi = im2 + (q + s * 2 * p) * N, *yr = re2 + (q + s * (2 * p + 1)) * N, *yi = im2 + (q + s * (2 * p + 1)) * N;
                for (std::uint32_t i = 0; i < N; ++i) {
                    const float r = ar[i] - br[i], j = ai[i] - bi[i];
                    xr[i] = ar[i] + br[i]; xi[i] = ai[i] + bi[i];
                    yr[i] = r * c - j * w; yi[i] = r * w + j * c;
                }
            }
        }
        std::swap(re, re2); std::swap(im, im2);
    }
}
void turn_over(const float* in, float* out) noexcept {
    for (std::uint32_t a = 0; a < N; a += 16) for (std::uint32_t i = 0; i < N; ++i) for (std::uint32_t j = a; j < a + 16; ++j) out[j * N + i] = in[i * N + j];
}
} // namespace

float sine_turn(std::uint32_t turn) noexcept {
    float x = static_cast<float>(static_cast<std::int32_t>(turn)) * (1.0f / 2147483648.0f); // half turns, -1 .. 1
    if (x > 0.5f) x = 1.0f - x; else if (x < -0.5f) x = -1.0f - x;
    const float a = x * kPi, b = a * a;
    return a * (1.0f + b * (-1.6666667e-1f + b * (8.3333333e-3f + b * (-1.9841270e-4f + b * (2.7557319e-6f - b * 2.5052108e-8f)))));
}
float falling_exp(float x) noexcept {
    if (!(x > -80.0f)) return 0.0f;
    const float n = std::floor(x * 1.44269504f + 0.5f), r = (x - n * 0.693359375f) + n * 2.12194440e-4f;
    const float e = 1.0f + r * (1.0f + r * (0.5f + r * (1.6666667e-1f + r * (4.1666668e-2f + r * (8.3333338e-3f + r * 1.3888889e-3f)))));
    return e * std::bit_cast<float>(static_cast<std::uint32_t>(static_cast<std::int32_t>(n) + 127) << 23);
}
std::uint32_t sea_clock(double seconds) noexcept { return static_cast<std::uint32_t>(static_cast<std::uint64_t>(fraction(seconds / kSeaClock) * 4294967296.0)); }
std::span<const std::uint32_t> sea_rates() noexcept {
    static const auto table = [] {
        std::vector<std::uint32_t> t(kSeaCascades * kSeaRates * kSeaRates);
        for (std::uint32_t c = 0; c < kSeaCascades; ++c) for (std::uint32_t z = 0; z < kSeaRates; ++z) for (std::uint32_t x = 0; x < kSeaRates; ++x) {
            const double k = 6.283185307179586 / kSeaExtent[c] * std::sqrt(static_cast<double>(x * x + z * z));
            t[(c * kSeaRates + z) * kSeaRates + x] = static_cast<std::uint32_t>(std::sqrt(9.81 * k) * (kSeaClock / 6.283185307179586) + 0.5); // deep water
        }
        return t;
    }();
    return table;
}

// ---- Shore map -----------------------------------------------------------------------
float ShoreMap::ground(double x, double z) const noexcept {
    const double u = (x - corner_x_) / kShoreCell, v = (z - corner_z_) / kShoreCell;
    if (cells_.empty() || !(u >= 0.0 && v >= 0.0 && u <= width_ - 1.0 && v <= depth_ - 1.0)) return 1000.0f;
    const auto i = std::min(static_cast<std::uint32_t>(u), width_ - 2), j = std::min(static_cast<std::uint32_t>(v), depth_ - 2);
    const float a = static_cast<float>(u - i), b = static_cast<float>(v - j);
    const auto at = [&](std::uint32_t dx, std::uint32_t dz) { return cells_[std::size_t{j + dz} * width_ + i + dx].ground; };
    return (at(0, 0) * (1.0f - a) + at(1, 0) * a) * (1.0f - b) + (at(0, 1) * (1.0f - a) + at(1, 1) * a) * b;
}

ShoreMap ShoreMap::build(const Generator& g, core::JobSystem* jobs) {
    // A coarse look finds where there is sea at all; most worlds are mostly land.
    constexpr double coarse = 64.0;
    constexpr auto wide = static_cast<std::uint32_t>((kWorldMaxX - kWorldMinX) / coarse) + 1, deep = static_cast<std::uint32_t>((kWorldMaxZ - kWorldMinZ) / coarse) + 1;
    const OverrideSet none;
    std::vector<float> rough(std::size_t{wide} * deep);
    const auto rows = [&](std::vector<float>& out, std::uint32_t w, std::uint32_t d, double x0, double z0, double cell) {
        parallel(jobs, d, [&](std::uint32_t z) {
            std::vector<double> xs(w), zs(w, z0 + z * cell), h(w);
            for (std::uint32_t x = 0; x < w; ++x) xs[x] = x0 + x * cell;
            g.height_batch(xs, zs, none, h);
            for (std::uint32_t x = 0; x < w; ++x) out[std::size_t{z} * w + x] = static_cast<float>(h[x] - kSeaLevel);
        });
    };
    rows(rough, wide, deep, kWorldMinX, kWorldMinZ, coarse);
    std::uint32_t lo[2] = {wide, deep}, hi[2] = {0, 0};
    for (std::uint32_t z = 0; z < deep; ++z) for (std::uint32_t x = 0; x < wide; ++x) {
        if (!(rough[std::size_t{z} * wide + x] < 0.0f)) continue;
        lo[0] = std::min(lo[0], x); lo[1] = std::min(lo[1], z); hi[0] = std::max(hi[0], x); hi[1] = std::max(hi[1], z);
    }
    if (lo[0] > hi[0]) return {};
    lo[0] -= std::min(lo[0], 2u); lo[1] -= std::min(lo[1], 2u); hi[0] = std::min(hi[0] + 2u, wide - 1); hi[1] = std::min(hi[1] + 2u, deep - 1);
    constexpr auto finer = static_cast<std::uint32_t>(coarse / kShoreCell);
    const std::uint32_t w = (hi[0] - lo[0]) * finer + 1, d = (hi[1] - lo[1]) * finer + 1;
    std::vector<float> h(std::size_t{w} * d);
    const double x0 = kWorldMinX + lo[0] * coarse, z0 = kWorldMinZ + lo[1] * coarse;
    rows(h, w, d, x0, z0, kShoreCell);
    return build(std::move(h), w, d, x0, z0);
}

ShoreMap ShoreMap::build(std::vector<float> h, std::uint32_t w, std::uint32_t d, double corner_x, double corner_z) {
    ShoreMap out;
    if (w < 3 || d < 3 || h.size() != std::size_t{w} * d) return out;
    constexpr float cell = static_cast<float>(kShoreCell), never = 1e9f, slowest = 1.6f; // m/s, also of the swash on land
    const std::size_t count = h.size();
    // The sea is the water that hangs together with some that is deep; pits inland stay calm.
    std::vector<std::uint8_t> sea(count);
    std::vector<std::uint32_t> open;
    for (std::size_t i = 0; i < count; ++i) if (h[i] < -10.0f) { sea[i] = 1; open.push_back(static_cast<std::uint32_t>(i)); }
    if (open.empty()) return out;
    const auto around = [&](std::size_t i, auto&& f) {
        const auto x = i % w, z = i / w;
        if (x > 0) f(i - 1);
        if (x + 1 < w) f(i + 1);
        if (z > 0) f(i - w);
        if (z + 1 < d) f(i + w);
    };
    while (!open.empty()) {
        const std::size_t i = open.back(); open.pop_back();
        around(i, [&](std::size_t n) { if (!sea[n] && h[n] < 0.0f) { sea[n] = 1; open.push_back(static_cast<std::uint32_t>(n)); } });
    }
    // Seconds to the waterline: |grad t| = 1 / speed with the speed of shallow water, solved by sweeping. Its level lines
    // are the crests of waves that bend towards the beach, whichever way they came in.
    std::vector<float> t(count, never), slow(count);
    double shore[2]{}, middle[2]{}; std::size_t shores = 0, middles = 0;
    for (std::size_t i = 0; i < count; ++i) {
        slow[i] = cell / (sea[i] ? std::max(std::sqrt(kGravity * -h[i]), slowest) : slowest);
        around(i, [&](std::size_t n) {
            if (sea[n] == sea[i]) return;
            const float a = std::abs(h[i]), b = std::abs(h[n]);
            t[i] = std::min(t[i], slow[i] * (a / std::max(a + b, 1e-3f)));
        });
        if (!sea[i]) continue;
        const bool edge = t[i] < never;
        (edge ? shore : middle)[0] += static_cast<double>(i % w); (edge ? shore : middle)[1] += static_cast<double>(i / w); ++(edge ? shores : middles);
    }
    const auto relax = [&](std::uint32_t x, std::uint32_t z) {
        const std::size_t i = std::size_t{z} * w + x;
        const auto best = [&](bool low, bool high, std::size_t step) {
            float v = never;
            if (low && sea[i - step] == sea[i]) v = t[i - step];
            if (high && sea[i + step] == sea[i]) v = std::min(v, t[i + step]);
            return v;
        };
        const float a = best(x > 0, x + 1 < w, 1), b = best(z > 0, z + 1 < d, w), f = slow[i];
        if (a >= never && b >= never) return;
        const float to = std::abs(a - b) < f ? 0.5f * (a + b + std::sqrt(2.0f * f * f - (a - b) * (a - b))) : std::min(a, b) + f;
        t[i] = std::min(t[i], to);
    };
    for (int round = 0; round < 2; ++round) for (int way = 0; way < 4; ++way)
        for (std::uint32_t j = 0; j < d; ++j) for (std::uint32_t i = 0; i < w; ++i) relax(way & 1 ? w - 1 - i : i, way & 2 ? d - 1 - j : j);
    out.cells_.resize(count);
    for (std::size_t i = 0; i < count; ++i) { out.cells_[i].ground = h[i]; out.cells_[i].travel = t[i] >= never ? 0.0f : sea[i] ? t[i] : -t[i]; }
    for (std::uint32_t z = 0; z < d; ++z) for (std::uint32_t x = 0; x < w; ++x) {
        const auto at = [&](std::uint32_t i, std::uint32_t j) { return out.cells_[std::size_t{j} * w + i].travel; };
        const std::uint32_t xa = x > 0 ? x - 1 : x, xb = std::min(x + 1, w - 1), za = z > 0 ? z - 1 : z, zb = std::min(z + 1, d - 1);
        auto& c = out.cells_[std::size_t{z} * w + x];
        c.travel_x = (at(xb, z) - at(xa, z)) / (cell * static_cast<float>(xb - xa)); c.travel_z = (at(x, zb) - at(x, za)) / (cell * static_cast<float>(zb - za));
    }
    // Fetch: metres of water upwind. Land takes half of it every node, so a wave still runs up the beach that it meets,
    // a sand bar only weakens it, and the lee of a headland is calm. The sea goes on beyond the edge of the map.
    std::vector<float> fetch(count);
    for (std::size_t way = 0; way < 8; ++way) {
        const int sx = kHeadings[way][0], sz = kHeadings[way][1];
        const float step = cell * (sx && sz ? 1.41421356f : 1.0f);
        for (std::uint32_t j = 0; j < d; ++j) for (std::uint32_t i = 0; i < w; ++i) {
            const std::int64_t x = sx > 0 ? w - 1 - i : i, z = sz > 0 ? d - 1 - j : j, nx = x + sx, nz = z + sz;
            const auto at = static_cast<std::size_t>(z * w + x);
            const bool inside = nx >= 0 && nz >= 0 && nx < w && nz < d;
            const float before = inside ? fetch[static_cast<std::size_t>(nz * w + nx)] : sea[at] ? 10000.0f : 0.0f;
            fetch[at] = sea[at] ? std::min(before + step, 10000.0f) : before * 0.5f;
            const auto share = static_cast<std::uint32_t>(fetch[at] / (fetch[at] + 800.0f) * 255.0f + 0.5f);
            out.cells_[at].open[way >> 2] |= share << (8 * (way & 3));
        }
    }
    static std::atomic<std::uint64_t> made{0};
    out.serial_ = ++made;
    out.width_ = w; out.depth_ = d; out.corner_x_ = corner_x; out.corner_z_ = corner_z;
    if (shores && middles) {
        const double x = shore[0] / static_cast<double>(shores) - middle[0] / static_cast<double>(middles), z = shore[1] / static_cast<double>(shores) - middle[1] / static_cast<double>(middles), l = std::sqrt(x * x + z * z);
        if (l > 1e-6) out.swell_ = {static_cast<float>(x / l), static_cast<float>(z / l)};
    }
    return out;
}

SeaModel sea_model(float wind_x, float wind_z, const ShoreMap& shore) noexcept {
    SeaModel m;
    const float speed = std::sqrt(wind_x * wind_x + wind_z * wind_z), u = std::max(speed, 0.5f); // 0.5 m/s raises nothing anyone can see
    m.wind[0] = speed > 1e-3f ? wind_x / speed : 1.0f; m.wind[1] = speed > 1e-3f ? wind_z / speed : 0.0f;
    // Peak of a sea that 100 km of water have raised (JONSWAP: 22 (g^2 / (wind fetch))^(1/3)), but no longer than full grown.
    const double cube = 9.81 * 9.81 / (double{u} * 1.0e5);
    double root = 0.1;
    for (int i = 0; i < 24; ++i) root = (2.0 * root + cube / (root * root)) * (1.0 / 3.0);
    const float peak = std::max(static_cast<float>(22.0 * root), 0.877f * kGravity / u), k = peak * peak / kGravity;
    const float phillips = std::max(0.0081f, 0.0074f + 0.0003f * speed) * smooth(speed * 0.5f);
    m.wind[2] = 1.25f * k * k; m.wind[3] = 0.5f * phillips;
    const float swell_k = 6.28318531f / 90.0f, spread = 0.25f * swell_k;
    const auto heading = shore.swell_heading();
    m.swell[0] = heading[0] * swell_k; m.swell[1] = heading[1] * swell_k;
    m.swell[2] = 1.0f / (2.0f * spread * spread);
    m.energy[1] = 0.0064f; // 32 cm from trough to crest
    m.swell[3] = m.energy[1] / (6.28318531f * spread * spread);
    m.energy[0] = phillips / (5.0f * k * k);
    const float longer = m.energy[0] * falling_exp(-m.wind[2] / (kSeaBand[1] * kSeaBand[1])); // what of it is in cascade 0
    m.energy[2] = longer / std::max(longer + m.energy[1], 1e-9f);
    const float tall = 4.0f * std::sqrt(m.energy[0] + m.energy[1]);
    m.energy[3] = 0.30f + tall;
    fetch_weights(m.wind[0], m.wind[1], m.open_wind); fetch_weights(m.swell[0] / swell_k, m.swell[1] / swell_k, m.open_swell);
    const float at = std::min(speed * 0.25f, 7.999f), white = mix(kWhite[static_cast<std::size_t>(at)], kWhite[static_cast<std::size_t>(at) + 1], at - std::floor(at));
    for (std::uint32_t c = 0; c < kSeaCascades; ++c) {
        const float from = std::max(kSeaBand[c], k * 1.2f), octaves = std::max(kSeaBand[c + 1] / from, 1.0f);
        if (c == 2 || octaves < 1.2f) { m.foam[c] = -9.0f; continue; } // ripples and the swell do not break in the open
        float log2 = 0.0f; // of octaves, to a hundredth; library logarithms differ between machines
        for (float v = octaves; v > 1.0f; v *= 0.99309249f) log2 += 0.01f;
        m.foam[c] = 1.0f - white * std::sqrt(std::max(0.5f * phillips * 0.69314718f * log2, 1e-6f));
    }
    m.foam[3] = 0.0015f + 0.0010f * speed; // Cox and Munk's slopes that are finer than the last cascade
    m.reach = 0.85f * tall + 0.5f;
    return m;
}

// ---- The sea that bodies feel --------------------------------------------------------
struct Sea::Local { float ground{}, travel{}, travel_x{}, travel_z{}, weight[kSeaFelt]{}, tall{}, open{}; };

void Sea::prepare(const ShoreMap& shore, const Sage2WeatherState& w) {
    if (!has_model_ || wind_[0] != w.sea_wind_x || wind_[1] != w.sea_wind_z || swell_ != shore.swell_heading()) {
        wind_[0] = w.sea_wind_x; wind_[1] = w.sea_wind_z; swell_ = shore.swell_heading();
        model_ = sea_model(wind_[0], wind_[1], shore);
        has_model_ = true; has_amplitude_ = ready_ = false;
    }
    const auto clock = sea_clock(w.time_s);
    if (clock != clock_) ready_ = false;
    clock_ = clock;
}
const SeaModel& Sea::model(const ShoreMap& shore, const Sage2WeatherState& weather) { prepare(shore, weather); return model_; }

void Sea::solve() {
    if (ready_) return;
    ++solved_;
    for (auto& w : work_) w.resize(std::size_t{N} * N);
    const auto rates = sea_rates();
    std::vector<float> wave_re(std::size_t{N} * N), wave_im(std::size_t{N} * N);
    for (std::uint32_t c = 0; c < kSeaFelt; ++c) {
        const float unit = static_cast<float>(6.283185307179586 / kSeaExtent[c]);
        const auto signed_index = [](std::uint32_t i) { return i < N / 2 ? static_cast<std::int32_t>(i) : static_cast<std::int32_t>(i) - static_cast<std::int32_t>(N); };
        auto& amplitude = amplitude_[c];
        if (!has_amplitude_) {
            amplitude.assign(std::size_t{N} * N, 0.0f);
            for (std::uint32_t z = 0; z < N; ++z) for (std::uint32_t x = 0; x < N; ++x) {
                const std::int32_t mx = signed_index(x), mz = signed_index(z);
                const float kx = static_cast<float>(mx) * unit, kz = static_cast<float>(mz) * unit, k = std::sqrt(kx * kx + kz * kz);
                if ((mx | mz) == 0 || x == N / 2 || z == N / 2 || k < kSeaBand[c] || k >= kSeaBand[c + 1]) continue;
                amplitude[z * N + x] = 0.5f * std::sqrt(2.0f * sea_density(model_, kx, kz, c == 0) * unit * unit);
            }
        }
        for (std::uint32_t z = 0; z < N; ++z) for (std::uint32_t x = 0; x < N; ++x) {
            const std::size_t i = z * N + x;
            wave_re[i] = wave_im[i] = 0.0f;
            if (amplitude[i] == 0.0f) continue;
            const std::int32_t mx = signed_index(x), mz = signed_index(z);
            const std::uint32_t rate = rates[(c * kSeaRates + static_cast<std::uint32_t>(std::abs(mz))) * kSeaRates + static_cast<std::uint32_t>(std::abs(mx))];
            const std::uint32_t turn = sea_hash(mx, mz, c) - rate * clock_;
            wave_re[i] = amplitude[i] * sine_turn(turn + 0x40000000u); wave_im[i] = amplitude[i] * sine_turn(turn);
        }
        for (std::uint32_t pair = 0; pair < 3; ++pair) { // two real fields ride on each complex transform
            float *re = work_[0].data(), *im = work_[1].data(), *re2 = work_[2].data(), *im2 = work_[3].data();
            for (std::uint32_t z = 0; z < N; ++z) for (std::uint32_t x = 0; x < N; ++x) {
                const std::size_t i = z * N + x, j = ((N - z) % N) * N + (N - x) % N;
                re[i] = im[i] = 0.0f;
                if (amplitude[i] == 0.0f && amplitude[j] == 0.0f) continue;
                const std::int32_t mx = signed_index(x), mz = signed_index(z);
                const float l = std::sqrt(static_cast<float>(mx * mx + mz * mz)), ex = static_cast<float>(mx) / l, ez = static_cast<float>(mz) / l;
                const float hr = wave_re[i] + wave_re[j], hi = wave_im[i] - wave_im[j];
                const float rate = static_cast<float>(rates[(c * kSeaRates + static_cast<std::uint32_t>(std::abs(mz))) * kSeaRates + static_cast<std::uint32_t>(std::abs(mx))]) * static_cast<float>(6.283185307179586 / kSeaClock);
                const float gr = (wave_re[i] - wave_re[j]) * rate, gi = (wave_im[i] + wave_im[j]) * rate;
                if (pair == 0) { re[i] = hr * (1.0f - ex); im[i] = hi * (1.0f - ex); }                          // height, shift x
                else if (pair == 1) { re[i] = -hi * ez - gi * ex; im[i] = hr * ez + gr * ex; }                  // shift z, velocity x
                else { re[i] = -gi * (ez - 1.0f); im[i] = gr * (ez - 1.0f); }                                   // velocity y, velocity z
            }
            transform(re, im, re2, im2);          // [z][x] along z
            turn_over(re, re2); turn_over(im, im2);
            std::swap(re, re2); std::swap(im, im2);
            transform(re, im, re2, im2);          // [x][z] along x
            constexpr std::uint32_t to[3][2] = {{0, 1}, {2, 3}, {4, 5}};
            fields_[c][to[pair][0]].assign(re, re + std::size_t{N} * N); fields_[c][to[pair][1]].assign(im, im + std::size_t{N} * N);
        }
    }
    has_amplitude_ = ready_ = true;
}

namespace {
float bilinear(const std::vector<float>& f, float x, float z) noexcept { // in nodes, repeating; [x][z]
    const float bx = std::floor(x), bz = std::floor(z), u = x - bx, v = z - bz;
    const auto x0 = static_cast<std::uint32_t>(static_cast<std::int32_t>(bx)) & (N - 1), z0 = static_cast<std::uint32_t>(static_cast<std::int32_t>(bz)) & (N - 1), x1 = (x0 + 1) & (N - 1), z1 = (z0 + 1) & (N - 1);
    return mix(mix(f[x0 * N + z0], f[x1 * N + z0], u), mix(f[x0 * N + z1], f[x1 * N + z1], u), v);
}
} // namespace

// Height of the surface above a node: the water there came from a little to the side.
float Sea::node(std::uint32_t c, std::int32_t x, std::int32_t z) const noexcept {
    const float scale = static_cast<float>(static_cast<double>(N) / kSeaExtent[c]), px = static_cast<float>(x), pz = static_cast<float>(z);
    float qx = px, qz = pz;
    for (int i = 0; i < 3; ++i) { const float sx = bilinear(fields_[c][1], qx, qz) * scale, sz = bilinear(fields_[c][2], qx, qz) * scale; qx = px - sx; qz = pz - sz; }
    return bilinear(fields_[c][0], qx, qz);
}
std::array<float, 3> Sea::wave(std::uint32_t c, double x, double z, bool slopes) const noexcept {
    const auto fx = static_cast<float>(fraction(x / kSeaExtent[c]) * N), fz = static_cast<float>(fraction(z / kSeaExtent[c]) * N);
    const float bx = std::floor(fx), bz = std::floor(fz), u = fx - bx, v = fz - bz;
    const auto x0 = static_cast<std::int32_t>(bx), z0 = static_cast<std::int32_t>(bz);
    float h[4][4]{};
    for (std::int32_t i = 0; i < 4; ++i) for (std::int32_t j = 0; j < 4; ++j) {
        const bool inner = (i == 1 || i == 2) && (j == 1 || j == 2), corner = (i == 0 || i == 3) && (j == 0 || j == 3);
        if (inner || (slopes && !corner)) h[i][j] = node(c, x0 + i - 1, z0 + j - 1);
    }
    std::array<float, 3> out{mix(mix(h[1][1], h[2][1], u), mix(h[1][2], h[2][2], u), v), 0.0f, 0.0f};
    if (slopes) {
        const float per = static_cast<float>(static_cast<double>(N) / kSeaExtent[c] * 0.5);
        out[1] = mix(mix(h[2][1] - h[0][1], h[3][1] - h[1][1], u), mix(h[2][2] - h[0][2], h[3][2] - h[1][2], u), v) * per;
        out[2] = mix(mix(h[1][2] - h[1][0], h[2][2] - h[2][0], u), mix(h[1][3] - h[1][1], h[2][3] - h[2][1], u), v) * per;
    }
    return out;
}

Sea::Local Sea::local(const ShoreMap& shore, double x, double z) const noexcept {
    Local l;
    const auto w = static_cast<float>(shore.width() - 1), d = static_cast<float>(shore.depth() - 1);
    const float fx = std::clamp(static_cast<float>((x - shore.corner_x()) / kShoreCell), 0.0f, w - 0.001f), fz = std::clamp(static_cast<float>((z - shore.corner_z()) / kShoreCell), 0.0f, d - 0.001f);
    const float bx = std::floor(fx), bz = std::floor(fz), u = fx - bx, v = fz - bz;
    const std::size_t at = static_cast<std::size_t>(bz) * shore.width() + static_cast<std::size_t>(bx);
    const ShoreCell* c[4] = {&shore.cells()[at], &shore.cells()[at + 1], &shore.cells()[at + shore.width()], &shore.cells()[at + shore.width() + 1]};
    const float part[4] = {(1.0f - u) * (1.0f - v), u * (1.0f - v), (1.0f - u) * v, u * v};
    float wind = 0.0f, swell = 0.0f;
    for (std::size_t i = 0; i < 4; ++i) {
        l.ground += c[i]->ground * part[i]; l.travel += c[i]->travel * part[i]; l.travel_x += c[i]->travel_x * part[i]; l.travel_z += c[i]->travel_z * part[i];
        for (std::size_t k = 0; k < 8; ++k) {
            const float open = static_cast<float>((c[i]->open[k >> 2] >> (8 * (k & 3))) & 255u) * (1.0f / 255.0f) * part[i];
            wind += open * model_.open_wind[k]; swell += open * model_.open_swell[k];
        }
    }
    const float depth = -l.ground;
    l.weight[0] = smooth((depth - 0.5f) / 13.5f) * mix(swell, wind, model_.energy[2]);
    l.weight[1] = smooth((depth - 0.1f) / 2.4f) * wind / (wind + (1.0f - wind) * 0.25f + 1e-6f);
    const float height = 4.0f * std::sqrt(model_.energy[0] * wind * wind + model_.energy[1] * swell * swell);
    // A wave breaks at some 0.78 of the depth; what is left of it at the waterline runs up the beach.
    const float left = 0.35f * smooth(height * 8.0f) * (0.30f + height);
    l.tall = std::min(depth > 0.0f ? left + 0.78f * depth : left * std::max(1.0f + depth / model_.energy[3], 0.0f), 1.2f * height) * (1.0f - smooth((depth - 2.0f) / 10.0f));
    l.open = std::max(wind, swell);
    return l;
}

namespace {
Surf surf_at(const ShoreMap&, double x, double z, float travel, float depth, float tall, std::uint32_t clock) noexcept {
    const auto nx = static_cast<float>((x / kSeaNoise - std::floor(x / kSeaNoise)) * 256.0), nz = static_cast<float>((z / kSeaNoise - std::floor(z / kSeaNoise)) * 256.0);
    const std::uint64_t turns = std::uint64_t{clock} * kSurfTurns;
    const auto begun = static_cast<std::uint32_t>(turns >> 32);
    const float turn = static_cast<float>(static_cast<std::uint32_t>(turns)) * (1.0f / 4294967296.0f) + travel * static_cast<float>(kSurfTurns / kSeaClock) + 0.7f * surf_noise(nx, nz, 21u);
    const auto which = static_cast<std::uint32_t>(static_cast<std::int32_t>(begun + kSurfTurns * 8u) + static_cast<std::int32_t>(std::floor(turn))) % kSurfTurns;
    auto s = surf_wave(turn, tall * (0.45f + 0.75f * surf_noise(nx * 2.0f, nz * 2.0f, 64u + which)), 1.0f - smooth(depth * 0.25f));
    s.height -= 0.30f * tall;
    return s;
}
} // namespace

double Sea::height(const ShoreMap& shore, const Sage2WeatherState& weather, double x, double z) {
    if (shore.empty()) return kSeaLevel;
    prepare(shore, weather);
    const auto l = local(shore, x, z);
    float h = 0.0f;
    if (l.weight[0] > 0.0f || l.weight[1] > 0.0f) solve();
    for (std::uint32_t c = 0; c < kSeaFelt; ++c) if (l.weight[c] > 0.0f) h += wave(c, x, z, false)[0] * l.weight[c];
    if (l.tall > 0.0f) h += surf_at(shore, x, z, l.travel, -l.ground, l.tall, clock_).height;
    return kSeaLevel + double{h};
}

SeaPoint Sea::sample(const ShoreMap& shore, const Sage2WeatherState& weather, double x, double z) {
    SeaPoint out;
    out.height = kSeaLevel;
    if (shore.empty()) return out;
    prepare(shore, weather);
    const auto l = local(shore, x, z);
    float h = 0.0f, sx = 0.0f, sz = 0.0f;
    if (l.weight[0] > 0.0f || l.weight[1] > 0.0f) solve();
    for (std::uint32_t c = 0; c < kSeaFelt; ++c) {
        if (!(l.weight[c] > 0.0f)) continue;
        const auto w = wave(c, x, z, true);
        h += w[0] * l.weight[c]; sx += w[1] * l.weight[c]; sz += w[2] * l.weight[c];
        const auto px = static_cast<float>(fraction(x / kSeaExtent[c]) * N), pz = static_cast<float>(fraction(z / kSeaExtent[c]) * N), scale = static_cast<float>(static_cast<double>(N) / kSeaExtent[c]);
        float qx = px, qz = pz;
        for (int i = 0; i < 3; ++i) { const float ax = bilinear(fields_[c][1], qx, qz) * scale, az = bilinear(fields_[c][2], qx, qz) * scale; qx = px - ax; qz = pz - az; }
        out.velocity = out.velocity + math::Vec3{bilinear(fields_[c][3], qx, qz), bilinear(fields_[c][4], qx, qz), bilinear(fields_[c][5], qx, qz)} * l.weight[c];
    }
    if (l.tall > 0.0f) {
        const auto s = surf_at(shore, x, z, l.travel, -l.ground, l.tall, clock_);
        const float per_second = static_cast<float>(kSurfTurns / kSeaClock);
        h += s.height; sx += s.slope * per_second * l.travel_x; sz += s.slope * per_second * l.travel_z;
        // Under a crest the water runs with the wave, in the trough it runs back.
        const float deep = std::max(-l.ground + s.height, 0.15f), speed = std::sqrt(kGravity * std::max(deep, 0.15f)), run = std::clamp(s.height / deep, -0.7f, 0.9f) * speed;
        const float steep = std::sqrt(l.travel_x * l.travel_x + l.travel_z * l.travel_z);
        if (steep > 1e-6f) { out.velocity.x -= l.travel_x / steep * run; out.velocity.z -= l.travel_z / steep * run; }
        out.velocity.y += s.slope * per_second;
    }
    out.height = kSeaLevel + double{h};
    out.depth = h - l.ground;
    out.normal = math::normalize(math::Vec3{-sx, 1.0f, -sz});
    out.open = l.open;
    return out;
}

} // namespace sage2::world
