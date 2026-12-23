// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "assets.hpp"
#include "render/math.hpp"
#include <sage2/sage2_scene_abi.h>
#include <entt/entity/registry.hpp>
#include <cmath>
#include <span>
#include <string>

namespace sage2 {
using Transform = Sage2Transform;
using Renderable = Sage2Renderable;
inline constexpr Transform identity_transform{{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};
struct Parent { Sage2Entity entity{SAGE2_INVALID_ENTITY}; };
struct LocalMatrix { math::Mat4 value; };
struct ImportedNode {
    Sage2Entity root;
    std::uint32_t node_index{UINT32_MAX}, primitive_index{UINT32_MAX};
};
struct ImportAssets { std::vector<Sage2AssetHandle> handles; };
struct ImportMetadata { std::string json; };
using ImportedTags = Sage2SceneTags;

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
        registry_.replace<Transform>(entity, value);
        return {};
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
