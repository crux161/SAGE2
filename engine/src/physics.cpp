// SPDX-License-Identifier: Apache-2.0
// M2 Jolt Physics v5.7.0 integration (compiled privately inside sage2_engine under -fno-exceptions -fno-rtti).
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/FixedSizeFreeList.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemWithBarrier.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include "physics.hpp"
#include <ankerl/unordered_dense.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <vector>

static_assert(sizeof(JPH::Real) == 8, "SAGE2 requires JPH_DOUBLE_PRECISION");

namespace sage2 {
namespace {

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING = 1;
static constexpr JPH::ObjectLayer NUM_LAYERS = 2;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr JPH::uint NUM_LAYERS = 2;
} // namespace BroadPhaseLayers

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        switch (a) {
        case Layers::NON_MOVING: return b == Layers::MOVING;
        case Layers::MOVING:     return true;
        default:                 return false;
        }
    }
};

class BroadPhaseLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BroadPhaseLayerInterfaceImpl() {
        map_[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        map_[Layers::MOVING] = BroadPhaseLayers::MOVING;
    }
    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return map_[layer < Layers::NUM_LAYERS ? layer : 0];
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(layer)) {
        case 0: return "NON_MOVING";
        case 1: return "MOVING";
        default: return "UNKNOWN";
        }
    }
#endif
private:
    JPH::BroadPhaseLayer map_[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::BroadPhaseLayer b) const override {
        switch (a) {
        case Layers::NON_MOVING: return b == BroadPhaseLayers::MOVING;
        case Layers::MOVING:     return true;
        default:                 return false;
        }
    }
};

struct GlobalJoltGuard {
    static std::mutex mutex;
    static int ref_count;
    static bool allocator_registered;

    GlobalJoltGuard() { acquire(); }
    ~GlobalJoltGuard() { release(); }
    GlobalJoltGuard(const GlobalJoltGuard&) = delete;
    GlobalJoltGuard& operator=(const GlobalJoltGuard&) = delete;

    static void acquire() {
        const std::lock_guard lock{mutex};
        if (!allocator_registered) {
            JPH::RegisterDefaultAllocator();
            allocator_registered = true;
        }
        if (ref_count++ == 0) {
            JPH::Factory::sInstance = new JPH::Factory();
            JPH::RegisterTypes();
        }
    }
    static void release() {
        const std::lock_guard lock{mutex};
        if (--ref_count == 0) {
            JPH::UnregisterTypes();
            delete JPH::Factory::sInstance;
            JPH::Factory::sInstance = nullptr;
        }
    }
};

std::mutex GlobalJoltGuard::mutex;
int GlobalJoltGuard::ref_count = 0;
bool GlobalJoltGuard::allocator_registered = false;

bool finite_vec3(const Sage2Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

JPH::Quat to_jph_quat(const Sage2Quat& q) noexcept {
    const float len2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (len2 <= 1e-12f) return JPH::Quat::sIdentity();
    const float inv = 1.0f / std::sqrt(len2);
    return JPH::Quat(q.x * inv, q.y * inv, q.z * inv, q.w * inv);
}

// Bridges Jolt Physics jobs directly onto SAGE2's shared Chase-Lev work-stealing JobSystem.
class Sage2JoltJobSystem final : public JPH::JobSystemWithBarrier {
public:
    Sage2JoltJobSystem(core::JobSystem* pool, JPH::uint max_jobs, JPH::uint max_barriers)
        : JPH::JobSystemWithBarrier(max_barriers), pool_{pool} {
        jobs_.Init(max_jobs, max_jobs);
    }
    // Jolt's waiting thread runs jobs itself, so a step can return while the pool still holds entries for
    // finished jobs. They point into jobs_, which must outlive them.
    ~Sage2JoltJobSystem() override {
        while (queued_.load(std::memory_order_acquire) != 0u) std::this_thread::yield();
    }

    int GetMaxConcurrency() const override {
        return pool_ ? static_cast<int>(pool_->worker_count()) + 1 : 1;
    }

    JPH::JobHandle CreateJob(const char* name, JPH::ColorArg color, const JobFunction& fn,
                             JPH::uint32 num_dependencies = 0) override {
        JPH::uint32 idx = JPH::FixedSizeFreeList<Job>::cInvalidObjectIndex;
        for (;;) {
            idx = jobs_.ConstructObject(name, color, this, fn, num_dependencies);
            if (idx != JPH::FixedSizeFreeList<Job>::cInvalidObjectIndex) break;
            std::this_thread::yield();
        }
        Job* job = &jobs_.Get(idx);
        JPH::JobHandle handle(job);
        if (num_dependencies == 0) QueueJob(job);
        return handle;
    }

    void CreateJobs(const char* name, JPH::ColorArg color, const JobFunction& fn,
                    JPH::JobHandle* out_jobs, JPH::uint32 num_jobs,
                    JPH::uint32 num_dependencies = 0) override {
        for (JPH::uint32 i = 0; i < num_jobs; ++i) {
            out_jobs[i] = CreateJob(name, color, fn, num_dependencies);
        }
    }

protected:
    void QueueJob(Job* job) override {
        job->AddRef();
        if (!pool_ || pool_->worker_count() == 0u) {
            job->Execute();
            job->Release();
            return;
        }
        core::TaskDesc desc{};
        desc.priority = core::TaskPriority::High;
        desc.flags = core::kTaskDetached;
        desc.function = [](const core::TaskContext&, void* ud) noexcept -> Sage2Result {
            auto* j = static_cast<Job*>(ud);
            auto* self = static_cast<Sage2JoltJobSystem*>(j->GetJobSystem());
            j->Execute();
            j->Release();
            self->queued_.fetch_sub(1u, std::memory_order_release); // last: the bridge may be gone after this
            return SAGE2_OK;
        };
        desc.user_data = job;
        desc.name = "jolt.job";
        queued_.fetch_add(1u, std::memory_order_relaxed);
        if (!pool_->submit(desc)) {
            queued_.fetch_sub(1u, std::memory_order_release);
            // Saturated fallback: execute inline so Jolt barrier never starves.
            job->Execute();
            job->Release();
        }
    }

    void QueueJobs(Job** jobs, JPH::uint count) override {
        for (JPH::uint i = 0; i < count; ++i) QueueJob(jobs[i]);
    }

    void FreeJob(Job* job) override {
        jobs_.DestructObject(job);
    }

private:
    core::JobSystem* pool_{nullptr};
    JPH::FixedSizeFreeList<Job> jobs_;
    std::atomic<JPH::uint32> queued_{0}; // pool entries not finished yet
};

} // namespace

struct PhysicsWorld::Impl final : public JPH::ContactListener {
    GlobalJoltGuard jolt_guard; // Constructed first, destroyed LAST (after JPH::PhysicsSystem!)
    BroadPhaseLayerInterfaceImpl bp_interface;
    ObjectVsBroadPhaseLayerFilterImpl obj_vs_bp_filter;
    ObjectLayerPairFilterImpl obj_pair_filter;
    std::unique_ptr<JPH::TempAllocatorImpl> temp_alloc;
    std::unique_ptr<JPH::JobSystem> job_system;
    JPH::PhysicsSystem system;

    ankerl::unordered_dense::map<Sage2Entity, JPH::BodyID> entity_to_body;
    ankerl::unordered_dense::map<std::uint32_t, Sage2Entity> body_to_entity;
    ankerl::unordered_dense::map<Sage2Entity, std::uint32_t> entity_motion;
    struct Held { JPH::Vec3 linear, angular; };
    ankerl::unordered_dense::map<Sage2Entity, Held> held; // dynamic bodies waiting for streamed ground
    std::vector<JPH::BodyID> statics; // streamed world colliders, owned by the world partition

    std::mutex contact_mutex;
    std::vector<Sage2ContactEvent> pending_contacts;
    std::atomic<bool> quiesced{false};
    float ground_friction{1.0f}; // written between steps only

    explicit Impl(core::JobSystem* jobs) {
        temp_alloc = std::make_unique<JPH::TempAllocatorImpl>(8 * 1024 * 1024);
        if (jobs && jobs->worker_count() > 0u) {
            job_system = std::make_unique<Sage2JoltJobSystem>(jobs, JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers);
        } else {
            job_system = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
        }
        constexpr JPH::uint max_bodies = 4096;
        constexpr JPH::uint num_body_mutexes = 0;
        constexpr JPH::uint max_body_pairs = 8192;
        constexpr JPH::uint max_contact_constraints = 4096;
        system.Init(max_bodies, num_body_mutexes, max_body_pairs, max_contact_constraints,
                    bp_interface, obj_vs_bp_filter, obj_pair_filter);
        system.SetGravity(JPH::Vec3(0.0f, -9.81f, 0.0f));
        system.SetContactListener(this);
    }

    ~Impl() override {
        clear_all();
        for (const auto id : statics) { system.GetBodyInterface().RemoveBody(id); system.GetBodyInterface().DestroyBody(id); }
        system.SetContactListener(nullptr);
        job_system.reset();
        temp_alloc.reset();
    }

    void clear_all() noexcept {
        auto& bi = system.GetBodyInterface();
        for (const auto& [ent, bid] : entity_to_body) {
            if (!bid.IsInvalid()) {
                bi.RemoveBody(bid);
                bi.DestroyBody(bid);
            }
        }
        entity_to_body.clear();
        body_to_entity.clear();
        entity_motion.clear();
        held.clear();
        const std::lock_guard lock{contact_mutex};
        pending_contacts.clear();
    }

    void record_contact(const JPH::Body& b1, const JPH::Body& b2,
                        const JPH::ContactManifold& manifold) noexcept {
        if (quiesced.load(std::memory_order_acquire)) return;
        const auto it1 = body_to_entity.find(b1.GetID().GetIndexAndSequenceNumber());
        const auto it2 = body_to_entity.find(b2.GetID().GetIndexAndSequenceNumber());
        if (it1 == body_to_entity.end() && it2 == body_to_entity.end()) return;

        Sage2ContactEvent ev{};
        ev.entity_a = it1 == body_to_entity.end() ? SAGE2_INVALID_ENTITY : it1->second; // invalid = the streamed world
        ev.entity_b = it2 == body_to_entity.end() ? SAGE2_INVALID_ENTITY : it2->second;
        if (manifold.mRelativeContactPointsOn1.size() > 0) {
            const JPH::RVec3 p = manifold.GetWorldSpaceContactPointOn1(0);
            ev.point = {static_cast<float>(p.GetX()), static_cast<float>(p.GetY()), static_cast<float>(p.GetZ())};
        }
        const JPH::Vec3 n = manifold.mWorldSpaceNormal;
        ev.normal = {n.GetX(), n.GetY(), n.GetZ()};
        ev.impulse = manifold.mPenetrationDepth;
        ev.is_trigger = (b1.IsSensor() || b2.IsSensor()) ? 1u : 0u;

        const std::lock_guard lock{contact_mutex};
        if (pending_contacts.size() < 4096u) {
            pending_contacts.push_back(ev);
        }
    }

    // Static bodies that belong to no entity are the streamed world.
    void weather_ground(const JPH::Body& b1, const JPH::Body& b2, JPH::ContactSettings& settings) const noexcept {
        if (ground_friction == 1.0f) return;
        const auto streamed = [this](const JPH::Body& b) { return b.IsStatic() && !body_to_entity.contains(b.GetID().GetIndexAndSequenceNumber()); };
        if (streamed(b1) || streamed(b2)) settings.mCombinedFriction *= ground_friction;
    }

    void OnContactAdded(const JPH::Body& b1, const JPH::Body& b2,
                        const JPH::ContactManifold& manifold,
                        JPH::ContactSettings& settings) override {
        weather_ground(b1, b2, settings);
        record_contact(b1, b2, manifold);
    }

    void OnContactPersisted(const JPH::Body& b1, const JPH::Body& b2,
                            const JPH::ContactManifold& manifold,
                            JPH::ContactSettings& settings) override {
        weather_ground(b1, b2, settings); // Jolt combines the bodies' own friction anew every step
        if (b1.IsSensor() || b2.IsSensor()) {
            record_contact(b1, b2, manifold);
        }
    }
};

PhysicsWorld::PhysicsWorld(core::JobSystem* jobs) : impl_{std::make_unique<Impl>(jobs)} {}
PhysicsWorld::~PhysicsWorld() = default;

Result<void> PhysicsWorld::add_body(Scene& scene, Sage2Entity entity, const Sage2PhysicsBodyDesc& desc) {
    if (desc.shape_type > SAGE2_SHAPE_CAPSULE || desc.motion_type > SAGE2_MOTION_DYNAMIC ||
        desc.is_sensor > 1u || desc.reserved != 0u || !finite_vec3(desc.half_extents) ||
        !std::isfinite(desc.mass) || !std::isfinite(desc.friction) || !std::isfinite(desc.restitution) ||
        !std::isfinite(desc.linear_damping) || !std::isfinite(desc.angular_damping) ||
        desc.friction < 0.0f || desc.restitution < 0.0f || desc.restitution > 1.0f ||
        desc.linear_damping < 0.0f || desc.angular_damping < 0.0f) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    const auto xf = scene.transform(entity);
    if (!xf) return std::unexpected(xf.error());
    const auto at = scene.position(entity);
    if (!at) return std::unexpected(at.error());
    if (impl_->entity_to_body.contains(entity)) return std::unexpected(SAGE2_ERROR_ALREADY_EXISTS);

    JPH::ShapeRefC shape;
    if (desc.shape_type == SAGE2_SHAPE_SPHERE) {
        const float r = desc.half_extents.x;
        if (r <= 1e-4f) return std::unexpected(SAGE2_ERROR_ARGUMENT);
        shape = new JPH::SphereShape(r);
    } else if (desc.shape_type == SAGE2_SHAPE_BOX) {
        if (desc.half_extents.x <= 1e-4f || desc.half_extents.y <= 1e-4f || desc.half_extents.z <= 1e-4f) {
            return std::unexpected(SAGE2_ERROR_ARGUMENT);
        }
        shape = new JPH::BoxShape(JPH::Vec3(desc.half_extents.x, desc.half_extents.y, desc.half_extents.z));
    } else {
        const float r = desc.half_extents.x;
        const float hh = desc.half_extents.y;
        if (r <= 1e-4f || hh <= 1e-4f) return std::unexpected(SAGE2_ERROR_ARGUMENT);
        shape = new JPH::CapsuleShape(hh, r);
    }

    const JPH::EMotionType motion =
        desc.motion_type == SAGE2_MOTION_STATIC ? JPH::EMotionType::Static :
        desc.motion_type == SAGE2_MOTION_KINEMATIC ? JPH::EMotionType::Kinematic :
        JPH::EMotionType::Dynamic;
    const JPH::ObjectLayer layer =
        desc.motion_type == SAGE2_MOTION_STATIC ? Layers::NON_MOVING : Layers::MOVING;

    JPH::BodyCreationSettings bcs(
        shape,
        JPH::RVec3(at->x, at->y, at->z),
        to_jph_quat(xf->rotation),
        motion,
        layer);
    bcs.mIsSensor = (desc.is_sensor != 0u);
    bcs.mFriction = desc.friction;
    bcs.mRestitution = desc.restitution;
    bcs.mLinearDamping = desc.linear_damping;
    bcs.mAngularDamping = desc.angular_damping;
    if (motion == JPH::EMotionType::Dynamic) {
        bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        bcs.mMassPropertiesOverride.mMass = std::max(desc.mass, 0.01f);
        bcs.mAllowSleeping = false;
    }

    auto& bi = impl_->system.GetBodyInterface();
    JPH::Body* body = bi.CreateBody(bcs);
    if (!body) return std::unexpected(SAGE2_ERROR_CAPACITY);

    const JPH::BodyID bid = body->GetID();
    bi.AddBody(bid, motion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    impl_->entity_to_body.emplace(entity, bid);
    impl_->body_to_entity.emplace(bid.GetIndexAndSequenceNumber(), entity);
    impl_->entity_motion.emplace(entity, desc.motion_type);
    return {};
}

Result<void> PhysicsWorld::remove_body(Sage2Entity entity) {
    const auto it = impl_->entity_to_body.find(entity);
    if (it == impl_->entity_to_body.end()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    const JPH::BodyID bid = it->second;
    auto& bi = impl_->system.GetBodyInterface();
    bi.RemoveBody(bid);
    bi.DestroyBody(bid);
    impl_->body_to_entity.erase(bid.GetIndexAndSequenceNumber());
    impl_->entity_to_body.erase(it);
    impl_->entity_motion.erase(entity);
    impl_->held.erase(entity);
    return {};
}

bool PhysicsWorld::has_body(Sage2Entity entity) const noexcept {
    return impl_->entity_to_body.contains(entity);
}

Result<void> PhysicsWorld::reset_pose(Scene& scene, Sage2Entity entity,
                                      const Sage2Transform& pose,
                                      const Sage2Vec3& linear_vel,
                                      const Sage2Vec3& angular_vel) {
    if (!finite_transform(pose) || !finite_vec3(linear_vel) || !finite_vec3(angular_vel)) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    const auto it = impl_->entity_to_body.find(entity);
    if (it == impl_->entity_to_body.end()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);

    if (auto sr = scene.set_transform(entity, pose); !sr) return sr;
    const auto at = scene.position(entity); // keeps the 64-bit value when the pose only mirrors it
    impl_->held.erase(entity);
    auto& bi = impl_->system.GetBodyInterface();
    const JPH::BodyID bid = it->second;
    bi.SetPositionAndRotation(bid,
                              JPH::RVec3(at->x, at->y, at->z),
                              to_jph_quat(pose.rotation),
                              JPH::EActivation::Activate);
    const auto mot_it = impl_->entity_motion.find(entity);
    if (mot_it != impl_->entity_motion.end() && mot_it->second != SAGE2_MOTION_STATIC) {
        bi.SetLinearAndAngularVelocity(bid,
                                       JPH::Vec3(linear_vel.x, linear_vel.y, linear_vel.z),
                                       JPH::Vec3(angular_vel.x, angular_vel.y, angular_vel.z));
    }
    return {};
}

Result<void> PhysicsWorld::get_velocities(Sage2Entity entity,
                                          Sage2Vec3& out_linear,
                                          Sage2Vec3& out_angular) const {
    const auto it = impl_->entity_to_body.find(entity);
    if (it == impl_->entity_to_body.end()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    const auto& bi = impl_->system.GetBodyInterface();
    const JPH::Vec3 lv = bi.GetLinearVelocity(it->second);
    const JPH::Vec3 av = bi.GetAngularVelocity(it->second);
    out_linear = {lv.GetX(), lv.GetY(), lv.GetZ()};
    out_angular = {av.GetX(), av.GetY(), av.GetZ()};
    return {};
}

Result<void> PhysicsWorld::add_force(Sage2Entity entity, const Sage2Vec3& force) {
    if (!finite_vec3(force)) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    const auto it = impl_->entity_to_body.find(entity);
    if (it == impl_->entity_to_body.end()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    impl_->system.GetBodyInterface().AddForce(it->second, JPH::Vec3(force.x, force.y, force.z));
    return {};
}

Result<void> PhysicsWorld::add_impulse(Sage2Entity entity, const Sage2Vec3& impulse) {
    if (!finite_vec3(impulse)) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    const auto it = impl_->entity_to_body.find(entity);
    if (it == impl_->entity_to_body.end()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    impl_->system.GetBodyInterface().AddImpulse(it->second, JPH::Vec3(impulse.x, impulse.y, impulse.z));
    return {};
}

Result<void> PhysicsWorld::step(Scene& scene, float fixed_dt, GroundReady ground_ready, const void* user) {
    if (!std::isfinite(fixed_dt) || fixed_dt <= 0.0f || fixed_dt > 0.25f) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    impl_->quiesced.store(false, std::memory_order_release);
    if (ground_ready || !impl_->held.empty()) {
        auto& bodies = impl_->system.GetBodyInterface();
        for (const auto& [ent, bid] : impl_->entity_to_body) {
            const auto mot = impl_->entity_motion.find(ent);
            if (mot == impl_->entity_motion.end() || mot->second != SAGE2_MOTION_DYNAMIC) continue;
            const JPH::RVec3 p = bodies.GetPosition(bid);
            const auto waiting = impl_->held.find(ent);
            if (ground_ready && !ground_ready(user, {p.GetX(), p.GetY(), p.GetZ()})) {
                if (waiting == impl_->held.end()) impl_->held.emplace(ent, Impl::Held{bodies.GetLinearVelocity(bid), bodies.GetAngularVelocity(bid)});
                bodies.DeactivateBody(bid); // every step: a contact or an impulse may have woken it
            } else if (waiting != impl_->held.end()) {
                bodies.ActivateBody(bid);
                bodies.SetLinearAndAngularVelocity(bid, waiting->second.linear, waiting->second.angular);
                impl_->held.erase(waiting);
            }
        }
    }
    impl_->system.Update(fixed_dt, 1, impl_->temp_alloc.get(), impl_->job_system.get());

    // Authoritative physics -> EnTT transform sync for dynamic bodies.
    const auto& bi = impl_->system.GetBodyInterface();
    for (const auto& [ent, bid] : impl_->entity_to_body) {
        const auto mot = impl_->entity_motion.find(ent);
        if (mot == impl_->entity_motion.end() || mot->second != SAGE2_MOTION_DYNAMIC) continue;
        auto cur = scene.transform(ent);
        if (!cur) continue;
        JPH::RVec3 pos{};
        JPH::Quat rot{};
        bi.GetPositionAndRotation(bid, pos, rot);
        cur->rotation = {rot.GetX(), rot.GetY(), rot.GetZ(), rot.GetW()};
        (void)scene.set_transform_precise(ent, *cur, {pos.GetX(), pos.GetY(), pos.GetZ()});
    }
    return {};
}

void PhysicsWorld::moving_near(const PrecisePosition& at, double reach, std::vector<MovingBody>& out) const {
    out.clear();
    const auto& locks = impl_->system.GetBodyLockInterfaceNoLock();
    for (const auto& [ent, bid] : impl_->entity_to_body) {
        const auto mot = impl_->entity_motion.find(ent);
        if (mot == impl_->entity_motion.end() || mot->second == SAGE2_MOTION_STATIC) continue;
        JPH::BodyLockRead lock(locks, bid);
        if (!lock.Succeeded() || lock.GetBody().IsSensor()) continue;
        const JPH::Body& body = lock.GetBody();
        const JPH::AABox box = body.GetWorldSpaceBounds();
        const JPH::Vec3 a = box.mMin, b = box.mMax;
        if (double{a.GetX()} > at.x + reach || double{b.GetX()} < at.x - reach || double{a.GetZ()} > at.z + reach || double{b.GetZ()} < at.z - reach) continue;
        const JPH::Vec3 v = body.GetLinearVelocity();
        out.push_back({bid.GetIndexAndSequenceNumber(), {a.GetX(), a.GetY(), a.GetZ()}, {b.GetX(), b.GetY(), b.GetZ()}, {v.GetX(), v.GetY(), v.GetZ()}});
    }
}

void PhysicsWorld::float_bodies(float dt, WaterTop top, WaterAt water, void* user) {
    if (!std::isfinite(dt) || dt <= 0.0f || dt > 0.25f) return;
    constexpr float kDensity = 1025.0f;
    const auto& locks = impl_->system.GetBodyLockInterfaceNoLock(); // between steps nothing else touches the bodies
    const JPH::Vec3 gravity = impl_->system.GetGravity();
    std::vector<JPH::BodyID> wake; // light bodies the water has reached in their sleep
    for (const auto& [ent, bid] : impl_->entity_to_body) {
        const auto mot = impl_->entity_motion.find(ent);
        if (mot == impl_->entity_motion.end() || mot->second != SAGE2_MOTION_DYNAMIC || impl_->held.contains(ent)) continue;
        JPH::BodyLockWrite lock(locks, bid);
        if (!lock.Succeeded()) continue;
        JPH::Body& body = lock.GetBody();
        const JPH::AABox box = body.GetWorldSpaceBounds();
        if (body.IsSensor() || double{box.mMin.GetY()} >= top(user, body.GetCenterOfMassPosition().GetX(), body.GetCenterOfMassPosition().GetZ())) continue;
        const float lift = kDensity * body.GetShape()->GetVolume() * body.GetMotionProperties()->GetInverseMass();
        if (!body.IsActive() && lift <= 1.0f) continue; // lies on the bottom
        // The surface under the whole body is one plane, through the middles of the sides of its outline.
        const JPH::RVec3 at = body.GetCenterOfMassPosition();
        const JPH::Vec3 half = box.GetExtent();
        const double hx = std::max(half.GetX(), 0.05f), hz = std::max(half.GetZ(), 0.05f);
        const WaterSurface mid = water(user, at.GetX(), at.GetZ());
        if (!mid.water) continue;
        if (!body.IsActive()) { if (double{box.mMin.GetY()} < mid.height) wake.push_back(bid); continue; }
        JPH::Vec3 normal(mid.normal.x, mid.normal.y, mid.normal.z);
        double height = mid.height;
        if (hx > 0.75 || hz > 0.75) { // small ones ride on the slope where they are
            const double e = water(user, at.GetX() + hx, at.GetZ()).height, w = water(user, at.GetX() - hx, at.GetZ()).height;
            const double s = water(user, at.GetX(), at.GetZ() + hz).height, n = water(user, at.GetX(), at.GetZ() - hz).height;
            height = (e + w + s + n + mid.height) * 0.2;
            normal = JPH::Vec3(static_cast<float>((w - e) / (2.0 * hx)), 1.0f, static_cast<float>((n - s) / (2.0 * hz))).Normalized();
        }
        (void)body.ApplyBuoyancyImpulse(JPH::RVec3(at.GetX(), height, at.GetZ()), normal, lift, 0.5f, 0.05f,
                                        JPH::Vec3(mid.velocity.x, mid.velocity.y, mid.velocity.z), gravity, dt);
    }
    for (const auto& bid : wake) impl_->system.GetBodyInterfaceNoLock().ActivateBody(bid);
}

void PhysicsWorld::set_ground_friction(float scale) noexcept { impl_->ground_friction = scale; }

struct PhysicsWorld::StaticShape {
    GlobalJoltGuard guard; // the shape must not outlive Jolt's allocator/type registry
    JPH::ShapeRefC shape;
};
std::shared_ptr<PhysicsWorld::StaticShape> PhysicsWorld::build_height_shape(std::span<const float> heights, std::uint32_t side, float size) {
    if (side < 4u || heights.size() != std::size_t{side} * side) return {};
    auto out = std::make_shared<StaticShape>();
    const float step = size / static_cast<float>(side - 1u);
    JPH::HeightFieldShapeSettings settings(heights.data(), JPH::Vec3::sZero(), JPH::Vec3(step, 1.0f, step), side);
    settings.SetEmbedded();
    const auto result = settings.Create();
    if (result.HasError()) return {};
    out->shape = result.Get();
    return out;
}
std::shared_ptr<PhysicsWorld::StaticShape> PhysicsWorld::build_mesh_shape(std::span<const math::Vec3> soup) {
    if (soup.size() < 3u) return {};
    auto out = std::make_shared<StaticShape>();
    JPH::TriangleList triangles;
    triangles.reserve(soup.size() / 3u);
    for (std::size_t i = 0; i + 2 < soup.size(); i += 3)
        triangles.push_back(JPH::Triangle(JPH::Float3(soup[i].x, soup[i].y, soup[i].z), JPH::Float3(soup[i + 1].x, soup[i + 1].y, soup[i + 1].z), JPH::Float3(soup[i + 2].x, soup[i + 2].y, soup[i + 2].z)));
    JPH::MeshShapeSettings settings(std::move(triangles));
    settings.SetEmbedded();
    const auto result = settings.Create();
    if (result.HasError()) return {};
    out->shape = result.Get();
    return out;
}
std::shared_ptr<PhysicsWorld::StaticShape> PhysicsWorld::build_compound_shape(std::span<const ShapePart> parts) {
    auto out = std::make_shared<StaticShape>();
    JPH::StaticCompoundShapeSettings settings;
    settings.SetEmbedded();
    for (const auto& p : parts) {
        if (!p.shape || !p.shape->shape) continue;
        settings.AddShape(JPH::Vec3(p.position.x, p.position.y, p.position.z), to_jph_quat(p.rotation).Normalized(),
                          new JPH::ScaledShape(p.shape->shape, JPH::Vec3(p.scale.x, p.scale.y, p.scale.z)));
    }
    if (settings.mSubShapes.empty()) return {};
    JPH::TempAllocatorMalloc scratch; // workers have no share in the stepping allocator
    const auto result = settings.Create(scratch);
    if (result.HasError()) return {};
    out->shape = result.Get();
    return out;
}
std::uint64_t PhysicsWorld::add_static(const std::shared_ptr<StaticShape>& shape, const PrecisePosition& p) {
    if (!shape || !shape->shape) return 0;
    JPH::BodyCreationSettings settings(shape->shape, JPH::RVec3(p.x, p.y, p.z), JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING);
    settings.mFriction = 0.8f;
    const auto id = impl_->system.GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
    if (id.IsInvalid()) return 0;
    impl_->statics.push_back(id);
    return std::uint64_t{id.GetIndexAndSequenceNumber()} + 1u;
}
void PhysicsWorld::remove_static(std::uint64_t handle) noexcept {
    if (!handle) return;
    const JPH::BodyID id{static_cast<JPH::uint32>(handle - 1u)};
    const auto it = std::find(impl_->statics.begin(), impl_->statics.end(), id);
    if (it == impl_->statics.end()) return; // not ours
    impl_->statics.erase(it);
    impl_->system.GetBodyInterface().RemoveBody(id);
    impl_->system.GetBodyInterface().DestroyBody(id);
}
bool PhysicsWorld::raycast(const PrecisePosition& from, math::Vec3 direction, float max_distance, RayHit& out) const {
    const JPH::RRayCast ray{JPH::RVec3(from.x, from.y, from.z), JPH::Vec3(direction.x, direction.y, direction.z) * max_distance};
    JPH::RayCastResult hit;
    if (!impl_->system.GetNarrowPhaseQuery().CastRay(ray, hit)) return false;
    const JPH::RVec3 p = ray.GetPointOnRay(hit.mFraction);
    out = {};
    out.position = {p.GetX(), p.GetY(), p.GetZ()};
    out.distance = hit.mFraction * max_distance;
    const JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(), hit.mBodyID);
    if (lock.Succeeded()) {
        const JPH::Vec3 n = lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, p);
        out.normal = {n.GetX(), n.GetY(), n.GetZ()};
    }
    const auto it = impl_->body_to_entity.find(hit.mBodyID.GetIndexAndSequenceNumber());
    if (it != impl_->body_to_entity.end()) out.entity = it->second;
    return true;
}
void PhysicsWorld::sync_position(Sage2Entity entity, const PrecisePosition& p, const Sage2Quat& rotation) noexcept {
    const auto it = impl_->entity_to_body.find(entity);
    if (it == impl_->entity_to_body.end()) return;
    impl_->system.GetBodyInterface().SetPositionAndRotation(it->second, JPH::RVec3(p.x, p.y, p.z), to_jph_quat(rotation), JPH::EActivation::Activate);
}

std::uint32_t PhysicsWorld::drain_contacts(std::span<Sage2ContactEvent> out) {
    const std::lock_guard lock{impl_->contact_mutex};
    const std::size_t n = std::min(out.size(), impl_->pending_contacts.size());
    for (std::size_t i = 0; i < n; ++i) {
        out[i] = impl_->pending_contacts[i];
    }
    impl_->pending_contacts.erase(impl_->pending_contacts.begin(),
                                  impl_->pending_contacts.begin() + static_cast<std::ptrdiff_t>(n));
    return static_cast<std::uint32_t>(n);
}

void PhysicsWorld::quiesce() noexcept {
    impl_->quiesced.store(true, std::memory_order_release);
    const std::lock_guard lock{impl_->contact_mutex};
    impl_->pending_contacts.clear();
}

void PhysicsWorld::destroy_all() noexcept {
    impl_->quiesced.store(true, std::memory_order_release);
    impl_->clear_all();
}

} // namespace sage2
