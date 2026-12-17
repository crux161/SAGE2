// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "assets.hpp"
#include <entt/entity/registry.hpp>
#include <cmath>
#include <span>

namespace sage2 {
using Transform = Sage2Transform;
using Renderable = Sage2Renderable;
inline constexpr Transform identity_transform{{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};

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
        registry_.destroy(entity);
        --size_;
        return {};
    }
    [[nodiscard]] Result<Transform> transform(Sage2Entity entity) const {
        if (!registry_.valid(entity)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        return registry_.get<Transform>(entity);
    }
    [[nodiscard]] Result<void> set_transform(Sage2Entity entity, const Transform& value) {
        if (!registry_.valid(entity)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        if (!finite_transform(value)) { return std::unexpected(SAGE2_ERROR_ARGUMENT); }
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
