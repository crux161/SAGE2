// SPDX-License-Identifier: Apache-2.0
#include "hangings.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace sage2::render {
namespace {
using math::Vec3;
constexpr float kHalfTurn = std::numbers::pi_v<float>;
struct Dye { float r, g, b; };
constexpr Dye kDyes[6] = {{0.030f, 0.055f, 0.150f}, {0.330f, 0.035f, 0.025f}, {0.035f, 0.090f, 0.060f}, {0.300f, 0.130f, 0.025f}, {0.120f, 0.035f, 0.090f}, {0.085f, 0.060f, 0.045f}};
constexpr Dye kStraw{0.42f, 0.33f, 0.17f};

std::uint64_t mix(std::uint64_t h, std::uint64_t v) noexcept {
    h = (h ^ v) * 0x9e3779b97f4a7c15ull;
    return h ^ (h >> 29);
}

struct Holder {
    const world::PropInstance& p;
    const world::WorldPos& origin;
    std::vector<ClothItem>& out;
    std::uint64_t name;
    std::uint32_t count{};
    float c, s;

    Holder(const world::PropInstance& prop, const world::WorldPos& o, std::vector<ClothItem>& list) : p{prop}, origin{o}, out{list}, c{std::cos(prop.yaw)}, s{std::sin(prop.yaw)} {
        // The same prop comes back from another node or level with the same place, within a hair.
        const auto place = [](double v) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(v * 2.0 + 0.25))); };
        name = mix(mix(mix(p.mesh + 1u, place(o.x + p.px)), place(o.y + p.py)), place(o.z + p.pz));
    }
    [[nodiscard]] Vec3 turned(Vec3 v) const noexcept { return {c * v.x + s * v.z, v.y, -s * v.x + c * v.z}; }
    // at, wall: in the model's own metres and directions. faces: the turn from the model's +z to the cloth's front.
    void add(ClothShape shape, Vec3 at, float faces, Dye dye, float pattern, Vec3 wall = {}, float gap = 0.0f) {
        ClothItem i;
        i.key = mix(name, ++count) | 1u;
        const Vec3 away = turned({at.x * p.sx, at.y * p.sy, at.z * p.sz});
        i.at = {origin.x + double{p.px} + double{away.x}, origin.y + double{p.py} + double{away.y}, origin.z + double{p.pz} + double{away.z}};
        const float across = std::abs(std::cos(faces)) > 0.7f ? p.sx : p.sz, half = 0.5f * (p.yaw + faces);
        shape.width *= across; shape.height *= shape.radius > 0.0f ? p.sz : p.sy; shape.radius *= p.sy;
        shape.end = {shape.end.x * p.sx, shape.end.y * p.sy, shape.end.z * p.sz}; // turns with its holder
        i.shape = shape;
        i.turn[1] = std::sin(half); i.turn[3] = std::cos(half);
        i.wall = turned(wall); i.wall_gap = gap;
        i.color[0] = dye.r; i.color[1] = dye.g; i.color[2] = dye.b; i.pattern = pattern;
        out.push_back(i);
    }
};
Vec3 around(Vec3 v, float a) noexcept { const float c = std::cos(a), s = std::sin(a); return {c * v.x + s * v.z, v.y, -s * v.x + c * v.z}; }

// A long banner on a leaning wall: `out` metres from the axis at the height `y`, `lean` metres further out per metre down.
void banner(Holder& h, float side, float y, float out, float lean, float faces, float width, float height, Dye dye, float pattern, float middle = 0.0f) {
    ClothShape s{};
    s.hold = ClothHold::Top; s.cols = 9; s.rows = height > 7.0f ? 41 : 33; s.width = width; s.height = height; s.weight = 0.60f;
    const float l = 1.0f / std::sqrt(1.0f + lean * lean);
    Vec3 at = around({side, y, out + 0.30f}, faces);
    at.z += middle;
    h.add(s, at, faces, dye, pattern, around({0.0f, lean * l, l}, faces), 0.27f * l);
}
} // namespace

bool bears_cloth(std::uint32_t mesh) noexcept {
    switch (mesh) {
    case world::kPropGate: case world::kPropSekisho: case world::kPropMarket: case world::kPropShopfront: case world::kPropRowHouse:
    case world::kPropSpireTower: case world::kPropPalace: case world::kPropCityGate: return true;
    default: return false;
    }
}

void hang_cloth(const world::PropInstance& p, const world::WorldPos& origin, std::vector<ClothItem>& out) {
    if (!bears_cloth(p.mesh) || !(p.sx > 0.0f) || !(p.sy > 0.0f) || !(p.sz > 0.0f)) return;
    Holder h{p, origin, out};
    const auto pick = static_cast<std::uint32_t>(h.name >> 40);
    const Dye dye = kDyes[pick % 6u], flag = kDyes[pick & 1u];
    const float style = pick & 2u ? 1.0f : 5.0f; // all of one building alike
    ClothShape s{};
    switch (p.mesh) {
    case world::kPropGate: // a straw rope from pillar to pillar, below the tie beam
        s.hold = ClothHold::Ends; s.cols = 1; s.rows = 49; s.height = 13.45f; s.radius = 0.15f; s.weight = 9.0f * p.sy * p.sy; s.stiff = 0.1f; s.end = {0.0f, 0.0f, 13.1f};
        h.add(s, {0.0f, 7.15f, -6.55f}, 0.0f, kStraw, 4.0f);
        break;
    case world::kPropSekisho: // a curtain with crests below the lintel, on the outer face
        s.cols = 31; s.rows = 9; s.width = 5.15f; s.height = 0.95f; s.gathered = 0.96f; s.weight = 0.25f;
        h.add(s, {-0.38f, 4.42f, 0.0f}, -0.5f * kHalfTurn, kDyes[0], 2.0f, {-1.0f, 0.0f, 0.0f}, 0.05f);
        break;
    case world::kPropMarket: // below the eaves, between the posts, on both long sides
        s.cols = 21; s.rows = 9; s.width = 3.25f; s.height = 0.62f; s.gathered = 0.95f; s.weight = 0.45f;
        for (int face = 0; face < 2; ++face)
            for (int bay = -1; bay <= 1; ++bay) h.add(s, around({static_cast<float>(bay) * 3.665f, 3.72f, 3.76f}, face ? kHalfTurn : 0.0f), face ? kHalfTurn : 0.0f, kDyes[(pick + 1u) % 4u], pick % 3u == 0u ? 3.0f : 0.0f);
        break;
    case world::kPropShopfront: // noren: four short curtains across the entrance
        s.cols = 11; s.rows = 13; s.width = 0.84f; s.height = 1.05f; s.gathered = 0.98f; s.weight = 0.24f;
        for (const float x : {-1.44f, -0.57f, 0.57f, 1.44f}) h.add(s, {x, 3.04f, 4.17f}, 0.0f, dye, 2.0f, {0.0f, 0.0f, 1.0f}, 0.05f);
        break;
    case world::kPropRowHouse: // every other one, over the door
        if (pick & 64u) break;
        s.cols = 7; s.rows = 11; s.width = 0.46f; s.height = 0.85f; s.gathered = 0.98f; s.weight = 0.22f;
        for (const float x : {0.81f, 1.29f}) h.add(s, {x, 2.56f, 3.20f}, 0.0f, dye, 0.0f, {0.0f, 0.0f, 1.0f}, 0.05f);
        break;
    case world::kPropSpireTower: // one down each face
        for (int face = 0; face < 4; ++face) banner(h, 0.0f, 23.4f, 5.648f, 0.08f, 0.5f * kHalfTurn * static_cast<float>(face), 1.5f, 9.0f, flag, style);
        break;
    case world::kPropPalace: // two down each face of the middle storey
        for (int face = 0; face < 4; ++face)
            for (const float x : {-5.5f, 5.5f}) banner(h, x, 26.2f, 11.283f, 0.0753f, 0.5f * kHalfTurn * static_cast<float>(face), 1.9f, 10.0f, flag, style);
        break;
    case world::kPropCityGate: // two beside the passage, on both faces; its middle lies a metre behind the model's
        for (int face = 0; face < 2; ++face)
            for (const float x : {-9.75f, 9.75f}) banner(h, x, 18.2f, 6.93f, 0.0747f, kHalfTurn * static_cast<float>(face), 1.7f, 9.0f, flag, style, -1.0f);
        break;
    default: break;
    }
}

} // namespace sage2::render
