// SPDX-License-Identifier: Apache-2.0
// Everything that hangs in the streamed world, against the models it hangs on: close to something at its upper edge, clear of
// the model below it, of a shape the solver takes, and the same whichever node brings the prop.
#include "render/hangings.hpp"
#include "world/prop_blob.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

using namespace sage2;
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); std::exit(1); } } while (0)

namespace {
using math::Vec3;
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 add(Vec3 a, Vec3 b, float t) { return {a.x + b.x * t, a.y + b.y * t, a.z + b.z * t}; }
// From a point along a unit direction to the first triangle, or 1e9.
float ray(const std::vector<render::GpuTriangle>& mesh, Vec3 from, Vec3 way) {
    float first = 1e9f;
    for (const auto& t : mesh) {
        const Vec3 a{t.v0[0], t.v0[1], t.v0[2]}, e1 = sub({t.v1[0], t.v1[1], t.v1[2]}, a), e2 = sub({t.v2[0], t.v2[1], t.v2[2]}, a);
        const Vec3 h = math::cross(way, e2); const float d = math::dot(e1, h);
        if (std::abs(d) < 1e-9f) continue;
        const Vec3 o = sub(from, a); const float u = math::dot(o, h) / d;
        const Vec3 q = math::cross(o, e1); const float v = math::dot(way, q) / d, l = math::dot(e2, q) / d;
        if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f && l > 1e-4f) first = std::min(first, l);
    }
    return first;
}
} // namespace

int main() {
    struct Bearer { std::uint32_t mesh; const char* name; std::size_t most; };
    constexpr Bearer all[] = {{world::kPropGate, "gate", 1}, {world::kPropSekisho, "sekisho", 1}, {world::kPropMarket, "market", 6}, {world::kPropShopfront, "shopfront", 4},
                              {world::kPropRowHouse, "row_house", 2}, {world::kPropSpireTower, "spire_tower", 4}, {world::kPropPalace, "palace", 8}, {world::kPropCityGate, "city_gate", 4}};
    std::uint32_t bearers = 0;
    for (std::uint32_t m = 0; m < world::kPropMeshCount; ++m) bearers += render::bears_cloth(m);
    CHECK(bearers == std::size(all));
    std::vector<render::ClothNode> nodes(render::kClothNodes);
    for (const auto& b : all) {
        const auto mesh = world::decode_prop(world::embedded_props(), b.name);
        CHECK(mesh.has_value());
        std::set<std::uint64_t> keys;
        std::size_t most = 0;
        float nearest = 1e9f, farthest = 0.0f, clear = 1e9f;
        for (int n = 0; n < 24; ++n) { // at places where the picture shows different ones
            world::PropInstance p{}; p.mesh = b.mesh; p.px = 13.0f * static_cast<float>(n) + 3.1f; p.py = 41.2f; p.pz = 7.3f; p.yaw = 0.7f * static_cast<float>(n);
            std::vector<render::ClothItem> hung;
            render::hang_cloth(p, {1000.0, 0.0, -500.0}, hung);
            most = std::max(most, hung.size());
            for (const auto& c : hung) {
                CHECK(keys.insert(c.key).second && c.key);
                CHECK(render::cloth_nodes(c.shape, std::span<render::ClothNode, render::kClothNodes>{nodes.data(), render::kClothNodes}));
                // Back into the model's own directions.
                const float cy = std::cos(p.yaw), sy = std::sin(p.yaw);
                const auto back_to = [&](Vec3 v) { return Vec3{cy * v.x - sy * v.z, v.y, sy * v.x + cy * v.z}; };
                const auto of_holder = [&](Vec3 v) { const float s = 2.0f * c.turn[1] * c.turn[3], k = 1.0f - 2.0f * c.turn[1] * c.turn[1]; return back_to({k * v.x + s * v.z, v.y, -s * v.x + k * v.z}); };
                const Vec3 wall = back_to(c.wall), at = back_to({static_cast<float>(c.at.x - 1000.0 - double{p.px}), static_cast<float>(c.at.y - double{p.py}), static_cast<float>(c.at.z + 500.0 - double{p.pz})});
                if (c.shape.hold == render::ClothHold::Ends) { // tied to something at both ends, free between them
                    const Vec3 way = math::normalize(of_holder(c.shape.end)); const float l = math::length(c.shape.end);
                    CHECK(ray(*mesh, at, way) < 0.3f && ray(*mesh, add(at, way, l), {-way.x, -way.y, -way.z}) < 0.3f);
                    CHECK(ray(*mesh, add(at, way, 0.4f), way) > l - 0.8f);
                    CHECK(c.shape.height > l && c.shape.height < l * 1.06f);
                    nearest = farthest = 0.0f; clear = l;
                    continue;
                }
                // Its own directions: width along x, front along z.
                const Vec3 across = of_holder({1.0f, 0.0f, 0.0f}), front = of_holder({0.0f, 0.0f, 1.0f});
                for (const float k : {-0.45f, 0.0f, 0.45f}) {
                    const Vec3 top = add(at, across, k * c.shape.width);
                    const float back = ray(*mesh, top, {-front.x, 0.0f, -front.z}), up = ray(*mesh, top, {0.0f, 1.0f, 0.0f});
                    const float held = std::min(back, up); // a wall behind it, or a beam or eaves above
                    nearest = std::min(nearest, held); farthest = std::max(farthest, held);
                    const float open = ray(*mesh, top, front); // nothing stands in front of it
                    clear = std::min(clear, open);
                    if (math::dot(wall, wall) > 0.5f) { // it cannot sink into the wall anywhere down its length
                        for (const float d : {0.1f, 0.35f, 0.6f, 0.85f, 1.0f}) {
                            const Vec3 q{top.x, top.y - d * c.shape.height, top.z};
                            const float plane = (math::dot(sub(q, at), wall) + c.wall_gap) / math::dot(front, wall); // from q back to the plane; negative: the plane pushes it out
                            const Vec3 rest = add(q, front, -plane);
                            const float behind = ray(*mesh, add(rest, front, 0.5f), {-front.x, 0.0f, -front.z}) - 0.5f;
                            if (!(behind > -0.005f)) std::printf("%s: at %.2f %.2f %.2f, %.2f of the way down: %.3f m behind\n", b.name, static_cast<double>(q.x), static_cast<double>(q.y), static_cast<double>(q.z), static_cast<double>(d), static_cast<double>(behind));
                            CHECK(behind > -0.005f && (b.mesh == world::kPropSekisho || b.mesh == world::kPropShopfront || b.mesh == world::kPropRowHouse || behind < 0.12f));
                        }
                    }
                }
            }
            std::vector<render::ClothItem> again; // the same prop from a neighbouring node: float positions round differently
            world::PropInstance q = p; q.px += 64.0f; q.pz -= 128.0f;
            render::hang_cloth(q, {936.0, 0.0, -372.0}, again);
            CHECK(again.size() == hung.size());
            for (std::size_t i = 0; i < hung.size(); ++i) CHECK(again[i].key == hung[i].key && again[i].shape == hung[i].shape);
        }
        std::printf("%-12s up to %zu, held %.2f to %.2f m from the model, %.1f m free in front\n", b.name, most, static_cast<double>(nearest), static_cast<double>(farthest), static_cast<double>(std::min(clear, 99.0f)));
        CHECK(most == b.most && farthest < 0.45f && clear > 0.25f);
    }
    std::puts("m9.hangings: ok");
}
