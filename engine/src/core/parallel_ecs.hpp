// SPDX-License-Identifier: Apache-2.0
// M5 Parallel ECS Phase Scheduler & Deferred Structural Command Buffer over EnTT 64-bit.
// Preserves ADR 0002 §6 co-op seams: explicit Authoritative vs Cosmetic system domain tagging
// and deterministic registration-order command application.
#pragma once

#include "../scene.hpp"
#include "jobs.hpp"
#include <cstdint>
#include <vector>

namespace sage2::core {

enum class SimDomain : std::uint8_t {
    Authoritative = 0, // Gameplay/physics/world state (must be runnable headless without GPU/cosmetics)
    Cosmetic = 1,      // Client-local visual/cloth/foliage/VFX state
};

enum ComponentAccessBits : std::uint32_t {
    kAccessNone            = 0u,
    kReadTransform         = 1u << 0,
    kWriteTransform        = 1u << 1,
    kReadRenderable        = 1u << 2,
    kWriteRenderable       = 1u << 3,
    kReadPhysics           = 1u << 4,
    kWritePhysics          = 1u << 5,
    kReadUser0             = 1u << 8,
    kWriteUser0            = 1u << 9,
    kReadUser1             = 1u << 10,
    kWriteUser1            = 1u << 11,
    kAccessExclusive       = 1u << 31, // Full barrier across all components/resources
};

// Thread-local per-system structural mutation buffer flushed deterministically on the owner thread.
class DeferredCommandBuffer {
public:
    static constexpr std::uint32_t kPendingTag = 1u << 31;

    void clear() noexcept {
        commands_.clear();
        pending_count_ = 0u;
    }

    [[nodiscard]] std::uint32_t create_entity() {
        const std::uint32_t token = kPendingTag | pending_count_++;
        commands_.push_back({Op::Create, token, {}, {}});
        return token;
    }

    void destroy_entity(Sage2Entity entity) {
        commands_.push_back({Op::Destroy, entity, {}, {}});
    }

    void set_transform(Sage2Entity entity_or_pending, const Transform& xf) {
        commands_.push_back({Op::SetTransform, entity_or_pending, xf, {}});
    }

    void set_renderable(Sage2Entity entity_or_pending, const Renderable& rend) {
        commands_.push_back({Op::SetRenderable, entity_or_pending, {}, rend});
    }

    [[nodiscard]] std::size_t size() const noexcept { return commands_.size(); }

    // Applies all recorded commands atomically (preflight validates transforms before mutation).
    [[nodiscard]] Result<std::uint32_t> apply(Scene& scene) const {
        for (const auto& cmd : commands_) {
            if (cmd.op == Op::SetTransform && !finite_transform(cmd.transform)) {
                return std::unexpected(SAGE2_ERROR_ARGUMENT);
            }
        }
        std::vector<Sage2Entity> resolved(pending_count_, SAGE2_INVALID_ENTITY);
        std::uint32_t applied = 0u;
        for (const auto& cmd : commands_) {
            if (cmd.op == Op::Create) {
                const std::uint32_t idx = static_cast<std::uint32_t>(cmd.target & ~std::uint64_t{kPendingTag});
                auto created = scene.create();
                if (!created) return std::unexpected(created.error());
                resolved[idx] = *created;
                ++applied;
            } else {
                Sage2Entity ent = cmd.target;
                if ((ent & kPendingTag) != 0u && ent < (std::uint64_t{kPendingTag} + pending_count_)) {
                    ent = resolved[static_cast<std::size_t>(ent & ~std::uint64_t{kPendingTag})];
                }
                if (cmd.op == Op::Destroy) {
                    if (scene.destroy(ent)) ++applied; // Stale entities skipped cleanly.
                } else if (cmd.op == Op::SetTransform) {
                    if (scene.set_transform(ent, cmd.transform)) ++applied;
                } else if (cmd.op == Op::SetRenderable) {
                    if (scene.set_renderable(ent, cmd.renderable)) ++applied;
                }
            }
        }
        return applied;
    }

private:
    enum class Op : std::uint8_t { Create, Destroy, SetTransform, SetRenderable };
    struct Command {
        Op op{Op::Create};
        Sage2Entity target{SAGE2_INVALID_ENTITY};
        Transform transform{identity_transform};
        Renderable renderable{};
    };
    std::vector<Command> commands_;
    std::uint32_t pending_count_{0};
};

struct EcsSystemContext {
    Scene* scene{};
    DeferredCommandBuffer* commands{};
    JobSystem* jobs{};
    float dt{0.0f};
    std::uint32_t thread_index{0};
};

using EcsSystemFn = Sage2Result (*)(const EcsSystemContext& ctx, void* user_data) noexcept;

struct EcsSystemDesc {
    const char* name{};
    std::uint32_t access_mask{kAccessExclusive};
    SimDomain domain{SimDomain::Authoritative};
    EcsSystemFn function{};
    void* user_data{};
};

// Executes declared ECS systems in parallel whenever their component read/write masks do not conflict.
// Derives RAW, WAR, WAW edges preserving registration order, runs non-conflicting tasks on JobSystem,
// and flushes per-system DeferredCommandBuffers deterministically in registration order.
class EcsPhaseScheduler {
public:
    void clear() noexcept { systems_.clear(); }

    [[nodiscard]] Result<std::uint32_t> add_system(const EcsSystemDesc& desc) {
        if (!desc.function) return std::unexpected(SAGE2_ERROR_ARGUMENT);
        const auto id = static_cast<std::uint32_t>(systems_.size());
        systems_.push_back(Entry{desc, {}});
        return id;
    }

    // Runs all registered systems (optionally skipping Cosmetic systems for headless/authoritative mode).
    [[nodiscard]] Result<std::uint32_t> execute(Scene& scene, JobSystem& jobs, float dt,
                                                bool include_cosmetic = true) {
        std::vector<std::uint32_t> active;
        active.reserve(systems_.size());
        for (std::uint32_t i = 0; i < systems_.size(); ++i) {
            if (!include_cosmetic && systems_[i].desc.domain == SimDomain::Cosmetic) continue;
            systems_[i].commands.clear();
            active.push_back(i);
        }
        if (active.empty()) return 0u;

        // Build per-system dependency list (RAW, WAR, WAW, or Exclusive barrier).
        const std::size_t n = active.size();
        std::vector<TaskHandle> handles(n, kNullTask);
        struct RunPayload {
            EcsSystemDesc desc;
            Scene* scene;
            DeferredCommandBuffer* commands;
            JobSystem* jobs;
            float dt;
        };
        std::vector<RunPayload> payloads(n);
        for (std::size_t i = 0; i < n; ++i) {
            auto& entry = systems_[active[i]];
            payloads[i] = {entry.desc, &scene, &entry.commands, &jobs, dt};
        }

        auto thunk = [](const TaskContext& tctx, void* ud) noexcept -> Sage2Result {
            auto* p = static_cast<RunPayload*>(ud);
            const EcsSystemContext sctx{p->scene, p->commands, p->jobs, p->dt, tctx.thread_index};
            return p->desc.function(sctx, p->desc.user_data);
        };

        std::vector<TaskHandle> deps;
        for (std::size_t i = 0; i < n; ++i) {
            deps.clear();
            const std::uint32_t mask_i = payloads[i].desc.access_mask;
            for (std::size_t j = 0; j < i; ++j) {
                if (conflicts(payloads[j].desc.access_mask, mask_i) && handles[j] != kNullTask) {
                    deps.push_back(handles[j]);
                }
            }
            TaskDesc td{};
            td.priority = TaskPriority::High;
            td.dependencies = deps;
            td.function = thunk;
            td.user_data = &payloads[i];
            td.name = payloads[i].desc.name;
            auto h = jobs.submit(td);
            if (!h) {
                // Graceful serial fallback if job table is saturated (preserves determinism).
                for (std::size_t k = 0; k < i; ++k) {
                    if (handles[k] != kNullTask) (void)jobs.wait(handles[k]);
                    handles[k] = kNullTask;
                }
                const EcsSystemContext sctx{&scene, payloads[i].commands, &jobs, dt, 0u};
                if (const Sage2Result r = payloads[i].desc.function(sctx, payloads[i].desc.user_data); r != SAGE2_OK) {
                    return std::unexpected(r);
                }
            } else {
                handles[i] = *h;
            }
        }

        Sage2Result first_err = SAGE2_OK;
        for (std::size_t i = 0; i < n; ++i) {
            if (handles[i] == kNullTask) continue;
            Sage2Result task_res = SAGE2_OK;
            const Sage2Result wr = jobs.wait(handles[i], &task_res);
            if (wr != SAGE2_OK && first_err == SAGE2_OK) first_err = wr;
            if (task_res != SAGE2_OK && first_err == SAGE2_OK) first_err = task_res;
        }
        if (first_err != SAGE2_OK) return std::unexpected(first_err);

        // Apply deferred commands deterministically in exact registration order.
        std::uint32_t total_applied = 0u;
        for (std::size_t i = 0; i < n; ++i) {
            auto applied = systems_[active[i]].commands.apply(scene);
            if (!applied) return std::unexpected(applied.error());
            total_applied += *applied;
        }
        return total_applied;
    }

    [[nodiscard]] static constexpr bool conflicts(std::uint32_t a, std::uint32_t b) noexcept {
        if ((a & kAccessExclusive) != 0u || (b & kAccessExclusive) != 0u) return true;
        // Extract read/write pairs: bit 2k is Read, bit 2k+1 is Write for each component domain.
        constexpr std::uint32_t kReadBits  = 0x55555555u;
        constexpr std::uint32_t kWriteBits = 0x2AAAAAAAu; // Excludes bit 31 (Exclusive)
        const std::uint32_t a_writes = (a & kWriteBits) >> 1;
        const std::uint32_t b_writes = (b & kWriteBits) >> 1;
        const std::uint32_t a_reads  = (a & kReadBits);
        const std::uint32_t b_reads  = (b & kReadBits);
        // Conflict on WAW, RAW, or WAR.
        return ((a_writes & b_writes) != 0u) ||
               ((a_writes & b_reads) != 0u) ||
               ((a_reads & b_writes) != 0u);
    }

private:
    struct Entry {
        EcsSystemDesc desc{};
        DeferredCommandBuffer commands{};
    };
    std::vector<Entry> systems_;
};

} // namespace sage2::core
