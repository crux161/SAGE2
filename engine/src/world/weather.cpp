// SPDX-License-Identifier: Apache-2.0
#include "weather.hpp"

namespace sage2::world {
namespace {
constexpr float kTick = 1.0f / 60.0f;
float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }
// Sine and cosine by series in plain arithmetic, because library versions differ in the last bit.
std::array<float, 2> heading_vector(float degrees) noexcept {
    const double a = (double{degrees} - 360.0 * std::round(double{degrees} / 360.0)) * 0.017453292519943295, a2 = a * a;
    double s = a, c = 1.0, ts = a, tc = 1.0;
    for (int n = 1; n <= 14; ++n) {
        tc *= -a2 / ((2.0 * n - 1.0) * (2.0 * n)); ts *= -a2 / ((2.0 * n) * (2.0 * n + 1.0));
        c += tc; s += ts;
    }
    return {static_cast<float>(c), static_cast<float>(s)};
}
bool within(float v, float lo, float hi) noexcept { return v >= lo && v <= hi; } // false for NaN

// ---- Shared with shaders/world_fields.slangh, line for line --------------------------
std::uint32_t lattice_hash(std::int32_t x, std::int32_t y, std::int32_t z, std::uint32_t seed) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + static_cast<std::uint32_t>(z) * 2246822519u + seed * 3266489917u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h = (h ^ (h >> 16)) * 2654435769u;
    return h ^ (h >> 15);
}
float signed_unit(std::uint32_t h) noexcept { return static_cast<float>(h & 1023u) * (2.0f / 1023.0f) - 1.0f; }
float fade(float t) noexcept { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
float fade_slope(float t) noexcept { return 30.0f * t * t * (t * (t - 2.0f) + 1.0f); }
// Value noise in [-1, 1] on a lattice that repeats after `cells` (a power of two).
float noise2(float x, float z, std::int32_t cells, std::uint32_t seed) noexcept {
    const float bx = std::floor(x), bz = std::floor(z), u = fade(x - bx), v = fade(z - bz);
    const std::int32_t m = cells - 1, x0 = static_cast<std::int32_t>(bx) & m, z0 = static_cast<std::int32_t>(bz) & m, x1 = (x0 + 1) & m, z1 = (z0 + 1) & m;
    const float a = signed_unit(lattice_hash(x0, 0, z0, seed)), b = signed_unit(lattice_hash(x1, 0, z0, seed));
    const float c = signed_unit(lattice_hash(x0, 0, z1, seed)), d = signed_unit(lattice_hash(x1, 0, z1, seed));
    const float low = a + (b - a) * u, high = c + (d - c) * u;
    return low + (high - low) * v;
}
// Curl of a vector potential, so what comes out has no divergence.
math::Vec3 curl3(math::Vec3 p, std::int32_t cells, std::uint32_t seed) noexcept {
    const float bx = std::floor(p.x), by = std::floor(p.y), bz = std::floor(p.z);
    const float fx = p.x - bx, fy = p.y - by, fz = p.z - bz;
    const float ux = fade(fx), uy = fade(fy), uz = fade(fz), dx = fade_slope(fx), dy = fade_slope(fy), dz = fade_slope(fz);
    const std::int32_t m = cells - 1, x0 = static_cast<std::int32_t>(bx), y0 = static_cast<std::int32_t>(by), z0 = static_cast<std::int32_t>(bz);
    math::Vec3 gx{}, gy{}, gz{}; // the potential's derivatives along x, y and z
    for (std::int32_t k = 0; k < 8; ++k) {
        const std::int32_t i = k & 1, j = (k >> 1) & 1, l = k >> 2;
        const std::uint32_t h = lattice_hash((x0 + i) & m, (y0 + j) & m, (z0 + l) & m, seed);
        const math::Vec3 a{signed_unit(h), signed_unit(h >> 10), signed_unit(h >> 20)};
        const float wx = i ? ux : 1.0f - ux, wy = j ? uy : 1.0f - uy, wz = l ? uz : 1.0f - uz;
        gx = gx + a * ((i ? dx : -dx) * wy * wz);
        gy = gy + a * (wx * (j ? dy : -dy) * wz);
        gz = gz + a * (wx * wy * (l ? dz : -dz));
    }
    return {gy.z - gz.y, gz.x - gx.z, gx.y - gy.x};
}
} // namespace

math::Vec3 wind_eddies(math::Vec3 p) noexcept {
    return curl3(p * (1.0f / 16.0f), 256, 7u) * 0.457f + curl3(p * (1.0f / 4.0f), 1024, 11u) * 0.280f;
}
math::Vec3 wind_at(const WindParams& w, math::Vec3 p, float height) noexcept {
    const float x = p.x + w.offset_x, z = p.z + w.offset_z;
    const float speed = std::sqrt(w.mean_x * w.mean_x + w.mean_z * w.mean_z);
    const float gust = noise2(x * (1.0f / 32.0f), z * (1.0f / 32.0f), 128, 3u) * 0.68f + noise2(x * (1.0f / 8.0f), z * (1.0f / 8.0f), 512, 5u) * 0.32f;
    const float veer = noise2(x * (1.0f / 64.0f), z * (1.0f / 64.0f), 64, 13u) * 0.45f * w.gustiness;
    const float c = 1.0f - 0.5f * veer * veer;
    const float profile = std::pow(std::clamp(height, 0.25f, 300.0f) * 0.1f, 0.16f); // power law over open country
    const float strength = std::max(1.0f + 0.85f * w.gustiness * gust, 0.0f) * profile;
    const math::Vec3 e = wind_eddies({x, p.y + w.evolve, z}) * (w.turbulence * speed * 0.40f);
    return {(w.mean_x * c - w.mean_z * veer) * strength + e.x,
            e.y * std::clamp(height * 0.25f, 0.0f, 1.0f), // no draught through the ground
            (w.mean_x * veer + w.mean_z * c) * strength + e.z};
}
// ---- End of the shared part ----------------------------------------------------------

double wrap_wind(double metres) noexcept {
    const double r = std::fmod(metres, kWindPeriod);
    return r < 0.0 ? r + kWindPeriod : r;
}
WindParams wind_params(const Sage2WeatherState& s, double drift_x, double drift_z, double time) noexcept {
    return {s.wind_x, s.wind_z, s.gustiness, s.turbulence, static_cast<float>(wrap_wind(-drift_x)), static_cast<float>(wrap_wind(-drift_z)),
            static_cast<float>(wrap_wind(time * 0.6))};
}

bool valid(const Sage2WeatherTarget& t) noexcept {
    return within(t.wind_speed_mps, 0, 60) && within(t.wind_heading_deg, -720, 720) && within(t.gustiness, 0, 1) && within(t.turbulence, 0, 1) &&
           within(t.rain, 0, 1) && within(t.temperature_c, -60, 60) && within(t.transition_s, 0, 86400) && within(t.mist, 0, 1) && within(t.clouds, 0, 1) && t.reserved == 0;
}
bool valid(const Sage2WeatherState& s) noexcept {
    return s.time_s >= 0.0 && s.time_s < 1e12 && std::abs(s.drift_x) < 1e14 && std::abs(s.drift_z) < 1e14 && within(s.wind_x, -60, 60) && within(s.wind_z, -60, 60) &&
           within(s.gustiness, 0, 1) && within(s.turbulence, 0, 1) && within(s.rain, 0, 1) && within(s.temperature_c, -60, 60) && within(s.wetness, 0, 1) &&
           within(s.standing_water, 0, 1) && within(s.snow_depth_m, 0, 10) && within(s.ice, 0, 1) && within(s.transition_left_s, 0, 86400) && within(s.mist, 0, 1) && within(s.clouds, 0, 1) && s.reserved == 0 && within(s.sea_wind_x, -60, 60) && within(s.sea_wind_z, -60, 60) && valid(s.target);
}
bool valid(const Sage2FieldImpulse& i) noexcept {
    const auto near = [](double v) { return std::abs(v) < 1e9; }; // false for NaN
    return near(i.position.x) && near(i.position.y) && near(i.position.z) && within(i.velocity.x, -500, 500) && within(i.velocity.y, -500, 500) && within(i.velocity.z, -500, 500) &&
           within(i.outward_mps, -500, 500) && within(i.lift_mps, -500, 500) && within(i.radius_m, 0.1f, 200) && within(i.duration_s, 0, 60) &&
           within(i.heat, 0, 1) && within(i.press, 0, 1) && within(i.water_mps, 0, 10);
}

float friction_scale(const Sage2WeatherState& s) noexcept {
    float f = 1.0f - 0.30f * s.wetness - 0.10f * s.standing_water;
    f += (0.45f - f) * clamp01(s.snow_depth_m * (1.0f / 0.03f));
    return f + (0.12f - f) * s.ice;
}

float cloud_cover(const Sage2WeatherState& s) noexcept { return std::max(s.clouds, clamp01(s.rain * 2.5f) * 0.97f); }

// Explicit steps of plain arithmetic: every host that sees the same ticks gets the same bits.
void tick(Sage2WeatherState& s, float dt) noexcept {
    const auto& t = s.target;
    const float k = s.transition_left_s > dt ? dt / s.transition_left_s : 1.0f; // a straight line that needs no memory of where it began
    const auto to_wind = heading_vector(t.wind_heading_deg);
    const auto ease = [k](float& v, float to) { v = k >= 1.0f ? to : v + (to - v) * k; };
    ease(s.wind_x, to_wind[0] * t.wind_speed_mps); ease(s.wind_z, to_wind[1] * t.wind_speed_mps);
    ease(s.gustiness, t.gustiness); ease(s.turbulence, t.turbulence); ease(s.rain, t.rain); ease(s.temperature_c, t.temperature_c); ease(s.mist, t.mist); ease(s.clouds, t.clouds);
    const float follow = std::min(dt * (1.0f / 120.0f), 1.0f); // waves grow and die down slowly
    s.sea_wind_x += (s.wind_x - s.sea_wind_x) * follow; s.sea_wind_z += (s.wind_z - s.sea_wind_z) * follow;
    s.transition_left_s = std::max(s.transition_left_s - dt, 0.0f);
    s.time_s += double{dt};
    s.drift_x += double{s.wind_x} * double{dt}; s.drift_z += double{s.wind_z} * double{dt};

    const float warm = std::max(s.temperature_c, 0.0f), speed = std::sqrt(s.wind_x * s.wind_x + s.wind_z * s.wind_z);
    const float frozen = clamp01(-s.temperature_c * 0.5f);
    const bool snows = s.temperature_c < 1.0f;
    const float falls = snows ? 0.0f : s.rain;
    if (snows) s.snow_depth_m = std::min(s.snow_depth_m + s.rain * 2.0e-4f * dt, 2.0f); // 1.2 cm a minute in a blizzard
    const float melt = std::min(s.snow_depth_m, warm * (1.0f + 2.0f * falls) * 6.0e-6f * dt);
    s.snow_depth_m -= melt;
    const float thaw = std::min(s.ice, warm * 0.002f * dt), freeze = std::min(s.wetness, s.wetness * frozen * dt * (1.0f / 60.0f));
    s.ice = clamp01(s.ice - thaw + freeze);
    // Rain wets open ground within half a minute; air dries it over some ten minutes, faster when warm or windy.
    const float drying = falls > 0.0f ? 0.0f : (0.25f + 0.05f * speed) * (0.3f + 0.05f * warm) * (1.0f / 300.0f);
    s.wetness = clamp01(s.wetness + (falls * (1.0f - s.wetness) * 0.12f - drying * (0.1f + s.wetness)) * dt + melt * 40.0f + thaw - freeze);
    s.standing_water = clamp01(s.standing_water + (std::max(falls - 0.2f, 0.0f) * s.wetness * (1.0f - s.standing_water) * 0.02f - (s.standing_water > 0.0f ? 0.0012f + drying * 0.2f : 0.0f)) * dt);
}

FieldBus::FieldBus() noexcept {
    set_target({4.0f, 30.0f, 0.55f, 0.4f, 0.0f, 14.0f, 0.0f, 0.0f, 0.35f, 0u}); // a light breeze on a dry day with fair-weather clouds
    tick(state_, 0.0f); // takes the target over at once; no time passes
}
void FieldBus::set_target(const Sage2WeatherTarget& t) noexcept {
    state_.target = t; state_.transition_left_s = t.transition_s;
    if (t.transition_s > 0.0f) return;
    const auto to_wind = heading_vector(t.wind_heading_deg); // a cut, not a change: the sea has always been like this
    state_.sea_wind_x = to_wind[0] * t.wind_speed_mps; state_.sea_wind_z = to_wind[1] * t.wind_speed_mps;
}
void FieldBus::advance(float seconds) noexcept {
    for (auto n = static_cast<std::uint32_t>(std::lround(double{seconds} * 60.0)); n-- > 0;) { tick(state_, kTick); ++stats_.ticks; }
    resync_ = true;
}
Sage2FieldSample FieldBus::sample(WorldPos p, double ground) const noexcept {
    const auto params = wind_params(state_, state_.drift_x, state_.drift_z, state_.time_s);
    const auto w = wind_at(params, {static_cast<float>(wrap_wind(p.x)), static_cast<float>(wrap_wind(p.y)), static_cast<float>(wrap_wind(p.z))}, static_cast<float>(p.y - ground));
    return {{w.x, w.y, w.z}, state_.wetness, state_.standing_water, state_.snow_depth_m, state_.ice, friction_scale(state_)};
}

void FieldBus::add(std::span<const Sage2FieldImpulse> impulses) noexcept {
    for (const auto& i : impulses) {
        std::uint32_t slot = count_;
        if (count_ < sources_.size()) ++count_;
        else { // the one with the least left to do makes room
            slot = static_cast<std::uint32_t>(std::min_element(sources_.begin(), sources_.end(), [](const Source& a, const Source& b) { return a.left < b.left; }) - sources_.begin());
            ++stats_.impulses_dropped;
        }
        sources_[slot] = {i, i.duration_s, true};
        ++stats_.impulses;
    }
}
void FieldBus::frame(float dt) noexcept {
    time_ += double{dt};
    drift_x_ += double{state_.wind_x} * double{dt}; drift_z_ += double{state_.wind_z} * double{dt};
    if (resync_) { time_ = state_.time_s; drift_x_ = state_.drift_x; drift_z_ = state_.drift_z; }
    else if (ticked_) {
        const double k = std::min(double{dt} * 3.0, 1.0);
        time_ += (state_.time_s - time_) * k; drift_x_ += (state_.drift_x - drift_x_) * k; drift_z_ += (state_.drift_z - drift_z_) * k;
    }
    ticked_ = resync_ = false;
}
void FieldBus::expire(float dt) noexcept {
    std::uint32_t kept = 0;
    for (std::uint32_t i = 0; i < count_; ++i) {
        auto& s = sources_[i];
        s.left -= dt; s.fresh = false;
        if (s.left > 0.0f) sources_[kept++] = s;
    }
    count_ = kept;
}
void FieldBus::set_probe(const Sage2FieldStats& p) noexcept {
    const auto old = stats_;
    stats_ = p;
    stats_.ticks = old.ticks; stats_.impulses = old.impulses; stats_.impulses_dropped = old.impulses_dropped; stats_.gpu_updates = old.gpu_updates + 1u;
    stats_.probe_valid = 1u;
}

} // namespace sage2::world
