// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "assets.hpp"
#include "render/math.hpp"
#include <sage2/sage2_lookdev_abi.h>
#include <sage2/sage2_scene_abi.h>
#include <entt/entity/registry.hpp>
#include <cmath>
#include <span>
#include <string>

namespace sage2 {
using Transform = Sage2Transform;
using Renderable = Sage2Renderable;
inline constexpr Transform identity_transform{{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};
// Full-precision companion of Transform::position. Absent while the float value is
// exact; dropped when a legacy float write moves the entity.
struct PrecisePosition { double x{}, y{}, z{}; };
struct Parent { Sage2Entity entity{SAGE2_INVALID_ENTITY}; };
struct LocalMatrix { math::Mat4 value; };
struct ImportedNode {
    Sage2Entity root;
    std::uint32_t node_index{UINT32_MAX}, primitive_index{UINT32_MAX};
};
struct ImportAssets { std::vector<Sage2AssetHandle> handles; };
struct ImportMetadata { std::string json; };
using ImportedTags = Sage2SceneTags;

// One lens check for headless and rendered paths.
[[nodiscard]] inline bool valid_camera(const Sage2Camera& c) noexcept {
    for (float v : {c.position.x, c.position.y, c.position.z, c.fov_y_deg, c.yaw_deg, c.pitch_deg, c.near_plane, c.far_plane, c.focal_length_mm, c.aperture_fstop, c.focus_distance_m})
        if (!std::isfinite(v)) return false;
    return c.fov_y_deg >= 5.0f && c.fov_y_deg <= 150.0f && c.reserved == 0;
}
[[nodiscard]] inline bool finite_transform(const Transform& value) noexcept {
    const float components[] = {value.position.x, value.position.y, value.position.z,
        value.rotation.x, value.rotation.y, value.rotation.z, value.rotation.w,
        value.scale.x, value.scale.y, value.scale.z};
    for (const auto component : components) { if (!std::isfinite(component)) { return false; } }
    const double norm = double{value.rotation.x} * value.rotation.x + double{value.rotation.y} * value.rotation.y
        + double{value.rotation.z} * value.rotation.z + double{value.rotation.w} * value.rotation.w;
    return norm > 0;
}

class Scene {
public:
    Scene(GenerationSource& generations, std::uint32_t capacity)
        : generations_{generations}, capacity_{capacity} {}
    [[nodiscard]] Result<Sage2Entity> create() {
        if (size_ >= capacity_) { return std::unexpected(SAGE2_ERROR_CAPACITY); }
        const auto generation = generations_.acquire();
        if (!generation || *generation == UINT32_MAX) { return std::unexpected(SAGE2_ERROR_CAPACITY); }
        const auto raw = registry_.create();
        const auto entity = entt::entt_traits<std::uint64_t>::construct(entt::to_entity(raw), *generation);
        // No components exist yet. Replace EnTT's recycled version with the
        // process-unique version before exposing the 64-bit identifier.
        registry_.storage<std::uint64_t>().bump(entity);
        registry_.emplace<Transform>(entity, identity_transform);
        ++size_;
        return entity;
    }
    [[nodiscard]] Result<void> destroy(Sage2Entity entity) {
        if (!registry_.valid(entity)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        destroy_many(std::span{&entity,1u});
        return {};
    }
    [[nodiscard]] Sage2Entity parent(Sage2Entity entity) const noexcept {
        const auto* p = registry_.try_get<Parent>(entity);
        return p ? p->entity : SAGE2_INVALID_ENTITY;
    }
    [[nodiscard]] math::Mat4 local_matrix(Sage2Entity entity) const {
        if (const auto* m = registry_.try_get<LocalMatrix>(entity)) return m->value;
        return math::mat4_from_trs(registry_.get<Transform>(entity));
    }
    [[nodiscard]] math::Mat4 world_matrix(Sage2Entity entity) const {
        auto matrix = local_matrix(entity);
        for (auto p = parent(entity); p != SAGE2_INVALID_ENTITY; p = parent(p))
            matrix = math::mat4_mul(local_matrix(p), matrix);
        return matrix;
    }
    [[nodiscard]] Result<void> set_parent(Sage2Entity entity, Sage2Entity parent_entity) {
        if (!registry_.valid(entity) || (parent_entity != SAGE2_INVALID_ENTITY && !registry_.valid(parent_entity)))
            return std::unexpected(SAGE2_ERROR_HANDLE);
        for (auto p = parent_entity; p != SAGE2_INVALID_ENTITY; p = parent(p))
            if (p == entity) return std::unexpected(SAGE2_ERROR_ARGUMENT);
        if (parent_entity == SAGE2_INVALID_ENTITY) registry_.remove<Parent>(entity);
        else registry_.emplace_or_replace<Parent>(entity, parent_entity);
        return {};
    }
    [[nodiscard]] std::vector<Sage2Entity> subtree(std::span<const Sage2Entity> roots) const {
        ankerl::unordered_dense::map<Sage2Entity,std::vector<Sage2Entity>> children;
        for (auto entity : registry_.view<const Parent>()) children[registry_.get<Parent>(entity).entity].push_back(entity);
        std::vector<Sage2Entity> result;
        ankerl::unordered_dense::map<Sage2Entity,bool> visited;
        auto append=[&](Sage2Entity entity) {
            if (registry_.valid(entity) && visited.try_emplace(entity,true).second) result.push_back(entity);
        };
        for (auto root : roots) append(root);
        for (std::size_t i=0;i<result.size();++i)
            if (const auto found=children.find(result[i]);found!=children.end())
                for (auto entity : found->second) append(entity);
        return result;
    }
    [[nodiscard]] std::vector<Sage2Entity> subtree(Sage2Entity root) const {
        return subtree(std::span{&root,1u});
    }
    void destroy_many(std::span<const Sage2Entity> roots) {
        const auto entities=subtree(roots);
        for (auto it=entities.rbegin();it!=entities.rend();++it) { registry_.destroy(*it); --size_; }
    }
    [[nodiscard]] Result<Transform> transform(Sage2Entity entity) const {
        if (!registry_.valid(entity)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        return registry_.get<Transform>(entity);
    }
    [[nodiscard]] Result<void> set_transform(Sage2Entity entity, const Transform& value) {
        if (!registry_.valid(entity)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        if (!finite_transform(value)) { return std::unexpected(SAGE2_ERROR_ARGUMENT); }
        if (auto* matrix = registry_.try_get<LocalMatrix>(entity)) {
            const auto& old = registry_.get<Transform>(entity);
            if (old.scale.x == 0 || old.scale.y == 0 || old.scale.z == 0)
                return std::unexpected(SAGE2_ERROR_ARGUMENT);
            // Preserve the residual affine/shear part when the inspector edits
            // the TRS representation of an imported matrix.
            matrix->value = math::mat4_mul(math::mat4_mul(math::mat4_from_trs(value),
                math::mat4_inverse(math::mat4_from_trs(old))), matrix->value);
        }
        // A float write that leaves the mirror untouched (rotation, scale, or a
        // read-modify-write round trip) must not destroy the 64-bit position.
        // Moving one axis keeps the other two exact.
        if (auto* p = registry_.try_get<PrecisePosition>(entity)) {
            if (static_cast<float>(p->x) != value.position.x) p->x = value.position.x;
            if (static_cast<float>(p->y) != value.position.y) p->y = value.position.y;
            if (static_cast<float>(p->z) != value.position.z) p->z = value.position.z;
        }
        registry_.replace<Transform>(entity, value);
        return {};
    }
    [[nodiscard]] Result<PrecisePosition> position(Sage2Entity entity) const {
        if (!registry_.valid(entity)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        if (const auto* p = registry_.try_get<PrecisePosition>(entity)) { return *p; }
        const auto& t = registry_.get<Transform>(entity).position;
        return PrecisePosition{t.x, t.y, t.z};
    }
    // Writes the 64-bit position and keeps the 32-bit mirror coherent.
    [[nodiscard]] Result<void> set_transform_precise(Sage2Entity entity, Transform value, const PrecisePosition& position) {
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) { return std::unexpected(SAGE2_ERROR_ARGUMENT); }
        value.position = {static_cast<float>(position.x), static_cast<float>(position.y), static_cast<float>(position.z)};
        if (auto r = set_transform(entity, value); !r) { return r; }
        registry_.emplace_or_replace<PrecisePosition>(entity, position);
        return {};
    }
    // World position with the parent chain composed in doubles.
    [[nodiscard]] Result<PrecisePosition> world_position(Sage2Entity entity) const {
        auto p = position(entity);
        if (!p) { return p; }
        for (auto a = parent(entity); a != SAGE2_INVALID_ENTITY; a = parent(a)) {
            const auto m = local_matrix(a);
            const auto o = position(a);
            const PrecisePosition q = *p;
            p->x = double{m.m[0]} * q.x + double{m.m[4]} * q.y + double{m.m[8]} * q.z + o->x;
            p->y = double{m.m[1]} * q.x + double{m.m[5]} * q.y + double{m.m[9]} * q.z + o->y;
            p->z = double{m.m[2]} * q.x + double{m.m[6]} * q.y + double{m.m[10]} * q.z + o->z;
        }
        return p;
    }
    // World matrix translated by -eye in doubles, so nothing is lost far from the origin.
    [[nodiscard]] math::Mat4 relative_matrix(Sage2Entity entity, const PrecisePosition& eye) const {
        auto m = world_matrix(entity);
        if (const auto p = world_position(entity)) {
            m.m[12] = static_cast<float>(p->x - eye.x);
            m.m[13] = static_cast<float>(p->y - eye.y);
            m.m[14] = static_cast<float>(p->z - eye.z);
        }
        return m;
    }
    [[nodiscard]] Result<Renderable> renderable(Sage2Entity entity) const {
        if (!registry_.valid(entity)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        const auto* value = registry_.try_get<Renderable>(entity);
        if (!value) { return std::unexpected(SAGE2_ERROR_NOT_FOUND); }
        return *value;
    }
    [[nodiscard]] Result<void> set_renderable(Sage2Entity entity, const Renderable& value) {
        if (!registry_.valid(entity)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        registry_.emplace_or_replace<Renderable>(entity, value);
        return {};
    }
    [[nodiscard]] Result<void> read_transforms(std::span<const Sage2Entity> entities,
                                              std::span<Transform> output) const {
        if (entities.size() != output.size() || entities.size() > capacity_) {
            return std::unexpected(SAGE2_ERROR_ARGUMENT);
        }
        for (auto entity : entities) {
            if (!registry_.valid(entity)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        }
        for (std::size_t i = 0; i < entities.size(); ++i) {
            output[i] = registry_.get<Transform>(entities[i]);
        }
        return {};
    }
    [[nodiscard]] entt::basic_registry<std::uint64_t>& registry() noexcept { return registry_; }
private:
    GenerationSource& generations_;
    const std::uint32_t capacity_;
    std::uint32_t size_{};
    entt::basic_registry<std::uint64_t> registry_;
};
} // namespace sage2
