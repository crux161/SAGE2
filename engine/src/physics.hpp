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
    [[nodiscard]] Result<void> step(Scene& scene, float fixed_dt);
    [[nodiscard]] std::uint32_t drain_contacts(std::span<Sage2ContactEvent> out);
    void quiesce() noexcept;
    void destroy_all() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sage2
