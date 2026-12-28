// SPDX-License-Identifier: Apache-2.0
// M9 water, far field: the sea of a streamed world. One wave model is evaluated twice, here for everything that must be
// the same on every machine (floating bodies, `water_sample`) and in shaders/world_ocean.slang for the picture.
// Nothing in here reads the GPU. The sea is a pure function of the world's seed and the authoritative weather.
//
// Open water is a sum of waves on three periodic squares ("cascades"), each with its own band of wavelengths and each
// solved by one FFT. Bodies feel the first two; ripples below 2 m are for the eye. A shore map made when the world opens
// says how deep the water is, how long a wave still travels to the beach and how far the wind blew over water before.
#pragma once
#include "generator.hpp"
#include <sage2/sage2_fields_abi.h>
#include <array>
#include <span>
#include <vector>

namespace sage2::world {

// ---- Shared with shaders/world_ocean.slangh ------------------------------------------
inline constexpr std::uint32_t kSeaSide = 128, kSeaCascades = 3, kSeaFelt = 2; // waves a side; bodies feel the first two
inline constexpr std::array<double, kSeaCascades> kSeaExtent{512.0, 96.0, 13.0}; // metres after which a cascade repeats
inline constexpr std::array<float, kSeaCascades + 1> kSeaBand{0.0f, 0.392699082f, 3.14159265f, 25.1327412f}; // rad/m: longer than 16, 2 and 0.25 m
inline constexpr double kSeaClock = 1024.0; // seconds after which every wave has made whole turns
inline constexpr std::uint32_t kSurfTurns = 135; // surf waves in that time: one every 7.6 s
inline constexpr std::uint32_t kSeaRates = kSeaSide / 2 + 1; // turns per kSeaClock are kept for wave numbers 0 .. 64 each way
inline constexpr double kSeaNoise = 12288.0; // metres after which the unevenness of the surf repeats
struct SeaModel { // everything but time and place
    float wind[4]{};    // x, z of its heading; 1.25 peak^2; half of Phillips' constant
    float swell[4]{};   // wave vector x, z; 1 / (2 spread^2); height of the bump in the energy density
    float energy[4]{};  // variance of the wind's waves and of the swell (m^2); share of the wind in cascade 0; run-up (m)
    float open_wind[8]{}, open_swell[8]{}; // weights of the eight fetch directions
    float foam[4]{};    // folding below which cascades 0 .. 2 break; what the ripples add to the slope variance
    float reach{};      // no water stands further from the sea level than this
    bool operator==(const SeaModel&) const = default;
};
struct ShoreCell { // one node of the shore map
    float ground{}, travel{};     // m; seconds a wave needs from here to the waterline, below zero on land
    float travel_x{}, travel_z{}; // change of `travel` per metre
    std::uint32_t open[2]{};      // how far the wind blew over water before: fetch / (fetch + 800 m), 8 directions of 8 bits
};
static_assert(sizeof(ShoreCell) == 24);
// ---- End of the shared part ----------------------------------------------------------

inline constexpr double kShoreCell = 8.0; // metres

class ShoreMap {
public:
    // Reads the generated ground, not later edits, so that every machine gets the same sea from the seed.
    static ShoreMap build(const Generator& generator, core::JobSystem* jobs);
    // For tests: heights of a width x depth grid of nodes, row after row along x.
    static ShoreMap build(std::vector<float> heights, std::uint32_t width, std::uint32_t depth, double corner_x, double corner_z);
    [[nodiscard]] bool empty() const noexcept { return cells_.empty(); }
    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t depth() const noexcept { return depth_; }
    [[nodiscard]] double corner_x() const noexcept { return corner_x_; }
    [[nodiscard]] double corner_z() const noexcept { return corner_z_; }
    [[nodiscard]] float ground(double x, double z) const noexcept; // m from the sea level, between the nodes; far above it off the map
    [[nodiscard]] std::span<const ShoreCell> cells() const noexcept { return cells_; }
    [[nodiscard]] std::uint64_t serial() const noexcept { return serial_; } // another number for every map made; 0 = none
    [[nodiscard]] std::array<float, 2> swell_heading() const noexcept { return swell_; } // from the open sea to the land
private:
    std::vector<ShoreCell> cells_;
    std::uint32_t width_{}, depth_{};
    double corner_x_{}, corner_z_{};
    std::uint64_t serial_{};
    std::array<float, 2> swell_{0.0f, -1.0f};
};

[[nodiscard]] SeaModel sea_model(float wind_x, float wind_z, const ShoreMap& shore) noexcept;
[[nodiscard]] std::uint32_t sea_clock(double seconds) noexcept; // the time within kSeaClock as a share of 2^32
// Turns per kSeaClock of the wave (x, z) of every cascade: kSeaCascades * kSeaRates * kSeaRates numbers.
[[nodiscard]] std::span<const std::uint32_t> sea_rates() noexcept;
[[nodiscard]] float sine_turn(std::uint32_t turn) noexcept; // of a share of 2^32; the same bits everywhere
[[nodiscard]] float falling_exp(float x) noexcept;          // e^x for x <= 0; the same bits everywhere

struct SeaPoint {
    double height{};                     // world y of the surface
    float depth{};                       // m of water above the shore map's ground; below zero on dry land
    math::Vec3 normal{0, 1, 0}, velocity{};
    float open{};                        // 0 .. 1, how much of the open sea's waves arrive here
};

class Sea {
public:
    // The surface over (x, z) for this wind of the sea and this time. Solves the waves again only when either has changed.
    [[nodiscard]] SeaPoint sample(const ShoreMap& shore, const Sage2WeatherState& weather, double x, double z);
    [[nodiscard]] double height(const ShoreMap& shore, const Sage2WeatherState& weather, double x, double z);
    [[nodiscard]] const SeaModel& model(const ShoreMap& shore, const Sage2WeatherState& weather);
    [[nodiscard]] std::uint64_t solved() const noexcept { return solved_; }
    void forget() noexcept { ready_ = has_model_ = false; } // the world changed

private:
    struct Local;
    void solve();
    void prepare(const ShoreMap& shore, const Sage2WeatherState& weather);
    [[nodiscard]] Local local(const ShoreMap& shore, double x, double z) const noexcept;
    [[nodiscard]] float node(std::uint32_t cascade, std::int32_t x, std::int32_t z) const noexcept;
    [[nodiscard]] std::array<float, 3> wave(std::uint32_t cascade, double x, double z, bool slopes) const noexcept; // height, slopes
    using Field = std::vector<float>; // [x][z]
    std::array<std::array<Field, 6>, kSeaFelt> fields_; // height, shift x and z, velocity x, y and z of the water at rest
    std::array<Field, kSeaFelt> amplitude_;
    Field work_[4];
    SeaModel model_{};
    float wind_[2]{}; std::array<float, 2> swell_{};
    std::uint32_t clock_{};
    std::uint64_t solved_{};
    bool ready_{}, has_model_{}, has_amplitude_{};
};

} // namespace sage2::world
