// SPDX-License-Identifier: Apache-2.0
// M9 world field bus, CPU half: the authoritative weather and the wind function that the CPU and
// shaders/world_fields.slangh both evaluate, plus the queue of cosmetic impulses for the GPU half.
// No Vulkan and no Jolt in here; include/sage2/sage2_fields_abi.h explains the split.
#pragma once
#include "world_types.hpp"
#include <sage2/sage2_fields_abi.h>
#include <array>
#include <span>

namespace sage2::world {

inline constexpr std::size_t kSwimmers = 64;
inline constexpr double kSwimReach = 72.0;    // metres from the camera
inline constexpr double kWindPeriod = 4096.0; // metres after which the gust and eddy lattices repeat

// What the wind function needs besides a position. Offsets are in [0, kWindPeriod).
struct WindParams {
    float mean_x{}, mean_z{}, gustiness{}, turbulence{};
    float offset_x{}, offset_z{}, evolve{};
};
[[nodiscard]] double wrap_wind(double metres) noexcept; // into [0, kWindPeriod)
[[nodiscard]] WindParams wind_params(const Sage2WeatherState& s, double drift_x, double drift_z, double time) noexcept;
// Divergence-free eddies of about unit strength; the position is in metres.
[[nodiscard]] math::Vec3 wind_eddies(math::Vec3 p) noexcept;
// x, y and z may be wrapped by kWindPeriod; height is metres above the ground.
[[nodiscard]] math::Vec3 wind_at(const WindParams& w, math::Vec3 p, float height) noexcept;

[[nodiscard]] bool valid(const Sage2WeatherTarget& t) noexcept;
[[nodiscard]] bool valid(const Sage2WeatherState& s) noexcept;
[[nodiscard]] bool valid(const Sage2FieldImpulse& i) noexcept;
[[nodiscard]] float cloud_cover(const Sage2WeatherState& s) noexcept; // 0 .. 1; it does not rain from a clear sky
[[nodiscard]] float friction_scale(const Sage2WeatherState& s) noexcept; // exactly 1 on dry ground
void tick(Sage2WeatherState& s, float dt) noexcept;

class FieldBus {
public:
    FieldBus() noexcept;

    // ---- Authoritative ----
    [[nodiscard]] const Sage2WeatherState& weather() const noexcept { return state_; }
    void set_target(const Sage2WeatherTarget& t) noexcept;
    void set_state(const Sage2WeatherState& s) noexcept { state_ = s; resync_ = true; }
    void step(float dt) noexcept { tick(state_, dt); ++stats_.ticks; ticked_ = true; }
    void advance(float seconds) noexcept;
    [[nodiscard]] Sage2FieldSample sample(WorldPos p, double ground) const noexcept;

    // ---- Cosmetic: nothing above may read what is below ----
    struct Source { Sage2FieldImpulse impulse{}; float left{}; bool fresh{}; };
    void add(std::span<const Sage2FieldImpulse> impulses) noexcept;
    // Moves the visual clock. It runs on between ticks and is drawn towards the authoritative one
    // whenever that has moved, so the wind neither stops nor jumps at any mix of frame and tick rates.
    void frame(float dt) noexcept;
    void expire(float dt) noexcept; // after the frame has used the sources
    [[nodiscard]] WindParams visual_wind() const noexcept { return wind_params(state_, drift_x_, drift_z_, time_); }
    [[nodiscard]] std::array<double, 2> visual_drift() const noexcept { return {drift_x_, drift_z_}; } // metres, x and z
    [[nodiscard]] double visual_time() const noexcept { return time_; }
    [[nodiscard]] std::span<const Source> sources() const noexcept { return {sources_.data(), count_}; }
    // Bodies in the water around the camera: made anew for every frame, and only as many as one frame can take.
    struct Swimmer { std::uint32_t id{}; WorldPos at{}; float radius{}, sunk{}; math::Vec3 velocity{}; }; // at: middle of its underside; sunk: metres below the surface
    void clear_swimmers() noexcept { swimmer_count_ = 0; }
    void add_swimmer(const Swimmer& s) noexcept { if (swimmer_count_ < swimmers_.size()) swimmers_[swimmer_count_++] = s; }
    [[nodiscard]] std::span<const Swimmer> swimmers() const noexcept { return {swimmers_.data(), swimmer_count_}; }
    // Everything that moves around the camera, wet or dry: cloth gives way to it.
    struct Body { std::uint32_t id{}; WorldPos low{}, high{}; }; // its box
    void clear_bodies() noexcept { body_count_ = 0; }
    void add_body(const Body& b) noexcept { if (body_count_ < bodies_.size()) bodies_[body_count_++] = b; }
    [[nodiscard]] std::span<const Body> bodies() const noexcept { return {bodies_.data(), body_count_}; }
    [[nodiscard]] const Sage2FieldSettings& settings() const noexcept { return settings_; }
    void set_settings(const Sage2FieldSettings& s) noexcept { settings_ = s; }
    [[nodiscard]] Sage2FieldStats stats() const noexcept { auto s = stats_; s.impulses_alive = count_; return s; }
    void set_probe(const Sage2FieldStats& probe) noexcept; // takes the probe fields only
    void lose_probe() noexcept { stats_.probe_valid = 0; }

private:
    Sage2WeatherState state_{};
    Sage2FieldSettings settings_{1u, 0u, 0u, 0u};
    Sage2FieldStats stats_{};
    std::array<Source, SAGE2_FIELDS_MAX_IMPULSES> sources_{};
    std::uint32_t count_{};
    std::array<Swimmer, kSwimmers> swimmers_{};
    std::size_t swimmer_count_{};
    std::array<Body, kSwimmers> bodies_{};
    std::size_t body_count_{};
    double time_{}, drift_x_{}, drift_z_{};
    bool ticked_{}, resync_{};
};

} // namespace sage2::world
