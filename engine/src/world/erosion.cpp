// SPDX-License-Identifier: Apache-2.0
#include "erosion.hpp"
#include "world_types.hpp"
#include <array>
#include <limits>
#include <type_traits>

namespace sage2::world {
namespace {
constexpr std::int32_t kW = kMapWidth, kD = kMapDepth;
constexpr float kCell = static_cast<float>(kMapCell);
constexpr std::array<std::int32_t, 8> kStep{-1, 1, -kW, kW, -kW - 1, -kW + 1, kW - 1, kW + 1};
constexpr float kDiagonal = kCell * 1.41421356f;
constexpr std::array<float, 8> kDistance{kCell, kCell, kCell, kCell, kDiagonal, kDiagonal, kDiagonal, kDiagonal};

constexpr int kCarveSteps = 12, kGrownSteps = 8; // before and after plants take hold
constexpr float kIncision = 0.075f;     // stream power per step: slope times root of the upstream area in cells
constexpr float kChannelArea = 6.0f;    // cells of catchment before water cuts: spaces the gullies, spares crests
constexpr float kSoilSoftness = 2.2f;   // loose ground gives way this much faster than rock
constexpr float kDepthLimit = 24.0f;    // metres of change at which the ground resists half as hard
constexpr float kCarry = 1.0f;          // load a stream holds, per area^1.25 and slope: lower builds more fans
constexpr float kBuild = 0.6f;          // metres a bed may rise above its banks per step; the stream then finds a new way
constexpr float kFill = 3.0f;           // the same in standing water
constexpr float kRepose = 0.70f;        // tan 35 degrees
constexpr float kWall = 1.43f;          // tan 55 degrees: steeper rock sheds scree
constexpr float kShedding = 0.50f;      // metres of rock per step and unit of slope beyond that
constexpr float kCreep = 0.020f;        // soil diffusion per step, share of the height difference
constexpr float kWeathering = 0.12f;    // metres of rock turned to soil per step where it lies bare and not too steep
constexpr float kHumus = 0.02f;         // metres per step under a closed stand
constexpr float kLevels = 256.0f;       // flood levels per metre
constexpr float kDeepBasin = 5.0f;      // metres: a hollow this deep holds no lake, its water seeps away at the bottom

float ramp(float a, float b, float x) noexcept {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct Eroder {
    core::JobSystem* jobs;
    std::vector<float> start, rock, soil, height, strength, cover;
    std::vector<float> area, load, slide, moved; // the last three also hold passing results
    std::vector<float> water;                    // depth over the ground at the last flood, metres
    std::vector<std::array<float, 8>> share;   // of a cell's water that each neighbour receives
    std::vector<std::int32_t> level;           // flooded surface in 1 / kLevels m
    std::vector<std::uint8_t> outlet, seen;
    std::vector<std::uint32_t> seeds, sinks, order, bucket, next;

    template<class F> void rows(F&& each) {
        const auto run = [](std::uint32_t begin, std::uint32_t end, std::uint32_t, void* user) noexcept {
            for (std::uint32_t j = begin; j < end; ++j) (*static_cast<std::remove_reference_t<F>*>(user))(std::size_t{j} * kMapWidth);
        };
        if (!jobs || jobs->parallel_for(kMapDepth, 16, run, &each) != SAGE2_OK) run(0, kMapDepth, 0, &each);
    }
    template<class F> void land(F&& each) {
        rows([&](std::size_t row) { for (std::size_t k = row; k < row + kMapWidth; ++k) if (!outlet[k]) each(k); });
    }
    static std::size_t beside(std::size_t k, std::size_t n) noexcept { return k + static_cast<std::size_t>(static_cast<std::ptrdiff_t>(kStep[n])); }

    explicit Eroder(const ErosionInput& in, core::JobSystem* pool) : jobs{pool} {
        for (auto* v : {&start, &rock, &soil, &height, &strength, &cover, &area, &load, &slide, &moved, &water}) v->resize(kMapCells);
        share.resize(kMapCells); level.resize(kMapCells); outlet.resize(kMapCells); seen.resize(kMapCells); next.resize(kMapCells);
        order.reserve(kMapCells);
        rows([&](std::size_t row) {
            const auto j = static_cast<std::int32_t>(row / kMapWidth);
            for (std::int32_t i = 0; i < kW; ++i) {
                const std::size_t k = row + static_cast<std::size_t>(i);
                const std::int32_t rim = std::min({i, j, kW - 1 - i, kD - 1 - j});
                height[k] = std::clamp(in.height[k], -4096.0f, 4096.0f);
                outlet[k] = rim == 0 || height[k] < 0.0f;
                // The border stands still, so the change has to fade out before it.
                strength[k] = outlet[k] ? 0.0f : std::clamp(in.strength[k], 0.0f, 1.0f) * ramp(0.0f, 24.0f, static_cast<float>(rim));
            }
        });
        // Roughness finer than two cells is only half seen by this grid. It stays in the landform untouched.
        blur(start);
        height = start;
        rows([&](std::size_t row) {
            for (std::size_t k = row; k < row + kMapWidth; ++k) {
                const std::size_t i = k - row, w = i ? k - 1 : k, e = i + 1 < kMapWidth ? k + 1 : k;
                const std::size_t n = row ? k - kMapWidth : k, s = row + kMapWidth < kMapCells ? k + kMapWidth : k;
                const float slope = std::hypot(start[e] - start[w], start[s] - start[n]) / (2.0f * kCell);
                soil[k] = 1.3f * ramp(1.0f, 0.15f, slope);
                rock[k] = start[k] - soil[k];
            }
        });
        for (std::size_t k = 0; k < kMapCells; ++k) {
            if (!outlet[k]) continue;
            const auto i = static_cast<std::int32_t>(k % kMapWidth), j = static_cast<std::int32_t>(k / kMapWidth);
            bool shore = false;
            for (std::int32_t b = std::max(j - 1, 0); b <= std::min(j + 1, kD - 1); ++b)
                for (std::int32_t a = std::max(i - 1, 0); a <= std::min(i + 1, kW - 1); ++a)
                    shore |= !outlet[static_cast<std::size_t>(b) * kMapWidth + static_cast<std::size_t>(a)];
            if (shore) seeds.push_back(static_cast<std::uint32_t>(k));
        }
    }

    // Water stands at sea level, whatever the depth of the bed.
    [[nodiscard]] float base(std::size_t k) const noexcept { return std::max(height[k], 0.0f); }

    // Priority flood from the outlets inwards. Every cell gets a level above that of the neighbour it was reached
    // from, so water always finds a way out and `order` runs from the outlets upstream. The rise per cell is
    // random, which makes streams wind across flats and filled lakes.
    void flood() {
        constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
        std::int32_t top = 0;
        for (const float h : height) top = std::max(top, static_cast<std::int32_t>(h * kLevels));
        const std::int32_t last = top + 8192;
        bucket.assign(static_cast<std::size_t>(last) + 1, none);
        seen = outlet;
        order.clear();
        const auto push = [&](std::uint32_t k, std::int32_t at) {
            level[k] = std::min(at, last);
            next[k] = bucket[static_cast<std::size_t>(level[k])];
            bucket[static_cast<std::size_t>(level[k])] = k;
        };
        for (const auto k : seeds) push(k, static_cast<std::int32_t>(base(k) * kLevels));
        for (const auto k : sinks) { seen[k] = 1; push(k, static_cast<std::int32_t>(height[k] * kLevels)); }
        for (auto& head : bucket) while (head != none) {
            const std::uint32_t k = head;
            head = next[k];
            const bool open = !outlet[k];
            if (open) order.push_back(k);
            const std::uint32_t i = k % kMapWidth, j = k / kMapWidth;
            for (std::size_t n = 0; n < 8; ++n) {
                if (!open && ((i == 0 && (n == 0 || n == 4 || n == 6)) || (i + 1 == kMapWidth && (n == 1 || n == 5 || n == 7)) ||
                              (j == 0 && (n == 2 || n == 4 || n == 5)) || (j + 1 == kMapDepth && (n == 3 || n == 6 || n == 7)))) continue;
                const std::size_t m = beside(k, n);
                if (seen[m]) continue;
                seen[m] = 1;
                const auto rise = static_cast<std::int32_t>(1u + (mix(static_cast<std::uint32_t>(m)) & 3u));
                push(static_cast<std::uint32_t>(m), std::max(static_cast<std::int32_t>(height[m] * kLevels), level[k] + rise));
            }
        }
    }

    // The world draws no lakes, so a stream that filled a deep basin and ran on over its rim would be seen to climb.
    // Gives every such basin a sink at its lowest point. That can leave smaller deep hollows inside, hence the rounds.
    void drain() {
        std::vector<std::uint32_t> stack;
        for (int round = 0; round < 8; ++round) {
            flood();
            const auto depth = [&](std::size_t k) { return static_cast<float>(level[k]) / kLevels - height[k]; };
            const std::size_t before = sinks.size();
            std::ranges::fill(seen, std::uint8_t{0});
            for (const auto first : order) {
                if (seen[first] || depth(first) < 1.0f) continue;
                std::uint32_t lowest = first;
                seen[first] = 1;
                for (stack.assign(1, first); !stack.empty();) {
                    const std::uint32_t k = stack.back();
                    stack.pop_back();
                    if (height[k] < height[lowest] || (height[k] == height[lowest] && k < lowest)) lowest = k;
                    for (std::size_t n = 0; n < 8; ++n) {
                        const std::size_t m = beside(k, n);
                        if (seen[m] || outlet[m] || depth(m) < 1.0f) continue;
                        seen[m] = 1;
                        stack.push_back(static_cast<std::uint32_t>(m));
                    }
                }
                if (depth(lowest) > kDeepBasin) sinks.push_back(lowest);
            }
            if (sinks.size() == before) return;
        }
    }

    // Splits each cell's water among all lower neighbours. A single receiver would draw every stream along the
    // grid's eight directions. `spread` favours the steepest way less, for the soft final picture.
    void route(bool spread) {
        flood();
        land([&](std::size_t k) {
            float sum = 0.0f;
            auto& out = share[k];
            for (std::size_t n = 0; n < 8; ++n) {
                const float s = static_cast<float>(std::max(level[k] - level[beside(k, n)], 0)) / kDistance[n];
                out[n] = spread ? s * std::sqrt(std::sqrt(s)) : s * s;
                sum += out[n];
            }
            if (sum > 0.0f) for (float& v : out) v /= sum;
            water[k] = static_cast<float>(level[k]) / kLevels - height[k];
        });
        std::fill(area.begin(), area.end(), 1.0f);
        for (std::size_t o = order.size(); o-- > 0;) {
            const std::size_t k = order[o];
            for (std::size_t n = 0; n < 8; ++n) if (share[k][n] > 0.0f) area[beside(k, n)] += area[k] * share[k][n];
        }
    }

    [[nodiscard]] float resistance(std::size_t k) const noexcept {
        const float d = (height[k] - start[k]) / (kDepthLimit * strength[k] + 0.01f);
        return 1.0f / (1.0f + d * d * d * d);
    }

    // Implicit stream power, from the outlets upstream (Braun and Willett 2013, with several receivers).
    void incise() {
        for (const auto k : order) {
            const float s = strength[k];
            load[k] = 0.0f;
            if (s <= 0.0f || area[k] <= kChannelArea) continue;
            const float soft = 1.0f + (kSoilSoftness - 1.0f) * std::min(soil[k], 1.0f);
            const float power = kIncision * kCell * soft * (1.0f - 0.65f * cover[k]) * resistance(k) * std::sqrt(area[k] - kChannelArea);
            float pull = 0.0f, target = height[k];
            for (std::size_t n = 0; n < 8; ++n) {
                const float to = base(beside(k, n));
                if (share[k][n] <= 0.0f || to >= height[k]) continue;
                const float w = power * share[k][n] / kDistance[n];
                pull += w; target += w * to;
            }
            load[k] = s * (height[k] - target / (1.0f + pull));
            height[k] -= load[k];
        }
    }

    // Carries the load downstream. What a stream cannot carry at its size and slope settles, and all of it in
    // lakes up to the water level. A bed may grow a little above the lowest ground that drains into it: that
    // turns the stream aside, and a fan builds up where it leaves the mountains.
    void settle() {
        for (std::size_t o = order.size(); o-- > 0;) {
            const std::size_t k = order[o];
            if (load[k] <= 0.0f) continue;
            float room = std::numeric_limits<float>::max(), slope = 0.0f;
            for (std::size_t n = 0; n < 8; ++n) {
                const std::size_t m = beside(k, n);
                if (level[m] > level[k]) room = std::min(room, height[m] - height[k]);
                slope += share[k][n] * std::max(height[k] - base(m), 0.0f) / kDistance[n];
            }
            const float carried = kCarry * area[k] * std::sqrt(std::sqrt(area[k])) * slope;
            const bool lake = water[k] > 0.1f;
            const float limit = lake ? std::clamp(static_cast<float>(level[k]) / kLevels - height[k], 0.0f, kFill) : kBuild + 0.5f * std::max(room, 0.0f);
            const float drop = strength[k] * resistance(k) * std::min(lake ? load[k] : std::max(load[k] - carried, 0.0f), limit);
            if (area[k] > 1.5f) { height[k] += drop; load[k] -= drop; }
            for (std::size_t n = 0; n < 8; ++n) if (share[k][n] > 0.0f) load[beside(k, n)] += load[k] * share[k][n];
        }
    }

    // Applies this step's change of `height` to the two layers, softened over the neighbours: banks give way with
    // the bed, so channels are wider than one cell and do not follow the grid. At the end it softens the whole
    // change once more, bedrock only, so that no crease is left that a coarser mesh would step over.
    void soften(bool whole) {
        const auto from = [&](std::size_t k) { return whole ? start[k] : rock[k] + soil[k]; };
        land([&](std::size_t k) { load[k] = height[k] - from(k); });
        for (const auto k : seeds) load[k] = 0.0f;
        land([&](std::size_t k) {
            float change = load[k];
            for (std::size_t n = 0; n < 8; ++n) {
                const std::size_t m = beside(k, n);
                change += (n < 4 ? 0.125f : 0.0625f) * std::min(strength[k], strength[m]) * (load[m] - load[k]);
            }
            const float move = std::max(from(k) + change, 0.0f) - rock[k] - soil[k], loose = whole ? 0.0f : std::max(move, -soil[k]);
            soil[k] += loose; rock[k] += move - loose;
        });
        land([&](std::size_t k) { height[k] = rock[k] + soil[k]; });
    }

    // One Jacobi step: soil beyond its angle of repose slides, the rest creeps.
    void slump() {
        land([&](std::size_t k) {
            float excess = 0.0f, fall = 0.0f;
            for (std::size_t n = 0; n < 8; ++n) {
                const float d = height[k] - height[beside(k, n)];
                excess += std::max(d - kRepose * kDistance[n], 0.0f);
                fall += std::max(d, 0.0f);
            }
            const float creep = kCreep * (1.0f - 0.7f * cover[k]) * std::min(soil[k], 1.0f), wants = 0.12f * excess + creep * fall;
            const float limit = wants > soil[k] ? soil[k] / wants : 1.0f;
            slide[k] = 0.12f * limit; moved[k] = creep * limit;
        });
        const auto flux = [&](std::size_t from, std::size_t to, std::size_t n) {
            const float d = height[from] - height[to];
            return d > 0.0f ? slide[from] * std::max(d - kRepose * kDistance[n], 0.0f) + moved[from] * d : 0.0f;
        };
        land([&](std::size_t k) {
            float sum = 0.0f;
            for (std::size_t n = 0; n < 8; ++n) {
                const std::size_t m = beside(k, n);
                sum += std::min(strength[k], strength[m]) * (flux(m, k, n) - flux(k, m, n));
            }
            load[k] = sum;
        });
        land([&](std::size_t k) { soil[k] = std::max(soil[k] + load[k], 0.0f); height[k] = rock[k] + soil[k]; });
    }

    // Rock breaks from walls and weathers under thin soil; plants add humus.
    void weather() {
        land([&](std::size_t k) {
            float slope = 0.0f;
            for (std::size_t n = 0; n < 8; ++n) slope = std::max(slope, (height[k] - height[beside(k, n)]) / kDistance[n]);
            load[k] = strength[k] * (kWeathering * std::exp(-1.5f * soil[k]) * ramp(1.2f, 0.5f, slope) + kShedding * std::clamp(slope - kWall, 0.0f, 1.0f));
        });
        land([&](std::size_t k) {
            rock[k] -= load[k];
            soil[k] += load[k] + strength[k] * kHumus * cover[k];
            height[k] = rock[k] + soil[k];
        });
    }

    static std::size_t near(std::size_t row, std::int32_t i, std::int32_t dj, std::int32_t di) noexcept { // clamped to the map
        const std::int32_t j = std::clamp(static_cast<std::int32_t>(row / kMapWidth) + dj, 0, kD - 1);
        return static_cast<std::size_t>(j) * kMapWidth + static_cast<std::size_t>(std::clamp(i + di, 0, kW - 1));
    }
    template<class V> static float binomial(V&& h, std::int32_t d) noexcept {
        return 0.25f * h(0, 0) + 0.125f * (h(0, -d) + h(0, d) + h(-d, 0) + h(d, 0)) + 0.0625f * (h(-d, -d) + h(-d, d) + h(d, -d) + h(d, d));
    }
    void blur(std::vector<float>& out) {
        rows([&](std::size_t row) {
            for (std::int32_t i = 0; i < kW; ++i) out[near(row, i, 0, 0)] = binomial([&](std::int32_t dj, std::int32_t di) { return base(near(row, i, dj, di)); }, 1);
        });
    }
    // Water in a filled hollow has no path of its own, so there the flow evens out over ever smaller rings.
    // The last one softens streams to their banks.
    void pool() {
        land([&](std::size_t k) { load[k] = ramp(0.1f, 1.5f, water[k]); });
        rows([&](std::size_t row) { for (std::size_t k = row; k < row + kMapWidth; ++k) area[k] = outlet[k] ? 1.0f : std::sqrt(area[k]); });
        for (std::int32_t d = 16; d > 0; d /= 2) {
            rows([&](std::size_t row) {
                for (std::int32_t i = 0; i < kW; ++i) {
                    const std::size_t k = near(row, i, 0, 0);
                    const float even = binomial([&](std::int32_t dj, std::int32_t di) { return area[near(row, i, dj, di)]; }, d);
                    slide[k] = outlet[k] ? 1.0f : area[k] + (even - area[k]) * (d == 1 ? 1.0f : load[k]);
                }
            });
            area.swap(slide);
        }
        rows([&](std::size_t row) { for (std::size_t k = row; k < row + kMapWidth; ++k) area[k] *= area[k]; });
    }
    // Leaves the Laplacian of the slightly blurred height over 16 m, in 1/m, in `moved`.
    void bend() {
        blur(slide);
        rows([&](std::size_t row) {
            for (std::int32_t i = 0; i < kW; ++i) {
                const auto h = [&](std::int32_t dj, std::int32_t di) { return slide[near(row, i, dj, di)]; };
                const float sides = h(0, -2) + h(0, 2) + h(-2, 0) + h(2, 0), corners = h(-2, -2) + h(-2, 2) + h(2, -2) + h(2, 2);
                moved[near(row, i, 0, 0)] = (4.0f * sides + corners - 20.0f * h(0, 0)) / (6.0f * 4.0f * kCell * kCell);
            }
        });
    }

    void run(int steps) {
        for (int i = 0; i < steps; ++i) {
            if (i % 2 == 0) route(false); // the flood is the dearest part, and streams move slowly
            incise();
            settle();
            soften(false);
            weather();
            for (int k = 0; k < 3; ++k) slump();
        }
    }
};
} // namespace

TerrainMaps erode(const ErosionInput& input, core::JobSystem* jobs) {
    if (input.height.size() != kMapCells || input.strength.size() != kMapCells || input.fertility.size() != kMapCells) return {};
    Eroder e{input, jobs};
    e.run(kCarveSteps);
    // Plants take hold once, on the ground as carved so far.
    e.bend();
    e.land([&](std::size_t k) {
        const double wet = ground_moisture(std::log2(e.area[k]), e.moved[k]);
        e.cover[k] = static_cast<float>(stand_cover(std::clamp(input.fertility[k], 0.0f, 1.0f), e.soil[k], wet));
    });
    e.run(kGrownSteps);
    e.soften(true);
    e.drain();
    e.route(true);
    e.pool();
    e.bend();

    TerrainMaps out;
    out.height_delta.resize(kMapCells); out.flow.resize(kMapCells); out.soil.resize(kMapCells); out.curvature.resize(kMapCells);
    e.rows([&](std::size_t row) {
        for (std::size_t k = row; k < row + kMapWidth; ++k) {
            out.height_delta[k] = static_cast<std::int16_t>(std::clamp(std::round((e.height[k] - e.start[k]) * 64.0f), -32767.0f, 32767.0f));
            out.flow[k] = static_cast<std::uint8_t>(e.outlet[k] ? 0.0f : std::min(std::round(12.0f * std::log2(e.area[k])), 255.0f));
            out.soil[k] = static_cast<std::uint8_t>(std::clamp(std::round(e.soil[k] * 32.0f), 0.0f, 255.0f));
            out.curvature[k] = static_cast<std::int8_t>(std::clamp(std::round(e.moved[k] * 1024.0f), -127.0f, 127.0f));
        }
    });
    return out;
}
} // namespace sage2::world
