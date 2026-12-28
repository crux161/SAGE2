// SPDX-License-Identifier: Apache-2.0
// M2 Jolt Physics v5.7.0 world integration owned by Engine (zero exceptions, zero RTTI).
// Authority contract:
//   - Dynamic bodies: Jolt owns simulation integration; step() writes authoritative
//     poses back into EnTT Transform components after each fixed step.
//   - Static / Kinematic bodies: EnTT / gameplay owns poses; reset_pose() teleports
//     bodies and resets both linear & angular velocities deterministically.
//   - Contacts: captured in Jolt's ContactListener during step() and drained on the
//     creating/scripting thread via drain_contacts(). quiesce() drops pending events
//     and silences callbacks across C# script reloads.
#pragma once

#include "scene.hpp"
#include "core/jobs.hpp"
#include <sage2/sage2_gameplay_abi.h>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace sage2 {

class PhysicsWorld {
public:
    explicit PhysicsWorld(core::JobSystem* jobs = nullptr);
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    [[nodiscard]] Result<void> add_body(Scene& scene, Sage2Entity entity, const Sage2PhysicsBodyDesc& desc);
    [[nodiscard]] Result<void> remove_body(Sage2Entity entity);
    [[nodiscard]] bool has_body(Sage2Entity entity) const noexcept;
    [[nodiscard]] Result<void> reset_pose(Scene& scene, Sage2Entity entity,
                                          const Sage2Transform& pose,
                                          const Sage2Vec3& linear_vel,
                                          const Sage2Vec3& angular_vel);
    [[nodiscard]] Result<void> get_velocities(Sage2Entity entity,
                                              Sage2Vec3& out_linear,
                                              Sage2Vec3& out_angular) const;
    [[nodiscard]] Result<void> add_force(Sage2Entity entity, const Sage2Vec3& force);
    [[nodiscard]] Result<void> add_impulse(Sage2Entity entity, const Sage2Vec3& impulse);
    // `ground_ready` (optional) reports whether streamed ground around a point has its collider.
    // Dynamic bodies wait, with their velocity, until it does instead of falling through.
    using GroundReady = bool (*)(const void* user, const PrecisePosition& position) noexcept;
    [[nodiscard]] Result<void> step(Scene& scene, float fixed_dt, GroundReady ground_ready = nullptr, const void* user = nullptr);
    // Dynamic bodies in water are lifted and dragged before the next step. The surface may be asked for only while this runs.
    struct WaterSurface { double height{}; math::Vec3 normal{0, 1, 0}, velocity{}; bool water{}; };
    using WaterAt = WaterSurface (*)(void* user, double x, double z);
    using WaterTop = double (*)(void* user, double x, double z); // no water stands higher there
    void float_bodies(float fixed_dt, WaterTop top, WaterAt water, void* user);
    // Dynamic and kinematic bodies whose box comes within `reach` metres of a point, for the picture's water. Between steps only.
    struct MovingBody { std::uint32_t id{}; PrecisePosition low{}, high{}; math::Vec3 velocity{}; };
    void moving_near(const PrecisePosition& at, double reach, std::vector<MovingBody>& out) const;
    [[nodiscard]] std::uint32_t drain_contacts(std::span<Sage2ContactEvent> out);
    // --- M8 streamed world statics (double-precision placement) ---
    struct StaticShape; // opaque, reference counted, safe to build on any thread
    [[nodiscard]] static std::shared_ptr<StaticShape> build_height_shape(std::span<const float> heights, std::uint32_t side, float size);
    [[nodiscard]] static std::shared_ptr<StaticShape> build_mesh_shape(std::span<const math::Vec3> triangle_soup);
    struct ShapePart { const StaticShape* shape{}; math::Vec3 position{}, scale{1, 1, 1}; Sage2Quat rotation{0, 0, 0, 1}; };
    [[nodiscard]] static std::shared_ptr<StaticShape> build_compound_shape(std::span<const ShapePart> parts);
    [[nodiscard]] std::uint64_t add_static(const std::shared_ptr<StaticShape>& shape, const PrecisePosition& position);
    void remove_static(std::uint64_t id) noexcept;
    struct RayHit { PrecisePosition position{}; math::Vec3 normal{}; float distance{}; Sage2Entity entity{SAGE2_INVALID_ENTITY}; };
    // Nearest body or streamed collider; entity stays invalid for the streamed world itself.
    [[nodiscard]] bool raycast(const PrecisePosition& from, math::Vec3 direction, float max_distance, RayHit& out) const;
    // Teleports a body, if the entity has one, without rounding its position.
    void sync_position(Sage2Entity entity, const PrecisePosition& position, const Sage2Quat& rotation) noexcept;
    // M9: wet, snowy or icy ground. Scales the friction of contacts with the streamed world from the next step on.
    void set_ground_friction(float scale) noexcept;
    void quiesce() noexcept;
    void destroy_all() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sage2
