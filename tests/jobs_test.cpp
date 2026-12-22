// SPDX-License-Identifier: Apache-2.0
// M5 Work-Stealing JobSystem, Parallel ECS, Jolt Bridge & Telemetry ABI Tests.
#include "core/jobs.hpp"
#include "core/parallel_ecs.hpp"
#include "check.h"
#include <sage2/sage2_gameplay_abi.h>
#include <sage2/sage2_telemetry_abi.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

using namespace sage2;
using namespace sage2::core;

namespace {

std::uint64_t hash_scene_transforms(const Scene& scene, const std::vector<Sage2Entity>& entities) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    for (Sage2Entity e : entities) {
        auto xf = scene.transform(e);
        if (!xf) continue;
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&(*xf));
        for (std::size_t i = 0; i < sizeof(Transform); ++i) {
            h ^= bytes[i];
            h *= 1099511628211ULL;
        }
    }
    return h;
}

void test_chase_lev_deque() {
    WorkStealingDeque dq;
    for (std::uint32_t i = 1; i <= 512; ++i) {
        CHECK(dq.push_bottom(i));
    }
    // Owner pops LIFO
    std::uint32_t val = 0;
    CHECK(dq.pop_bottom(val) && val == 512u);
    // Thief steals FIFO
    CHECK(dq.steal_top(val) && val == 1u);

    // Concurrent multi-thief stress: sum of popped + stolen must equal exact sum 2..511.
    std::atomic<std::uint64_t> sum{0};
    std::atomic<std::uint32_t> count{0};
    std::vector<std::thread> thieves;
    for (int t = 0; t < 4; ++t) {
        thieves.emplace_back([&] {
            std::uint32_t v = 0;
            while (dq.steal_top(v)) {
                sum.fetch_add(v, std::memory_order_relaxed);
                count.fetch_add(1u, std::memory_order_relaxed);
            }
        });
    }
    std::uint32_t v = 0;
    while (dq.pop_bottom(v)) {
        sum.fetch_add(v, std::memory_order_relaxed);
        count.fetch_add(1u, std::memory_order_relaxed);
    }
    for (auto& th : thieves) th.join();
    CHECK(count.load() == 510u);
    const std::uint64_t expected_sum = (511ull * 512ull) / 2ull - 1ull;
    CHECK(sum.load() == expected_sum);
}

void test_job_system_contracts() {
    // 1. Deterministic 0-worker inline execution + DAG + cancellation + ALWAYS_RUN + MAIN_THREAD.
    {
        JobSystem inline_pool(JobSystemConfig{0u, 128u, 512u, 1u});
        CHECK(inline_pool.worker_count() == 0u);
        std::vector<int> order;
        auto rec = [](const TaskContext&, void* ud) noexcept -> Sage2Result {
            auto* p = static_cast<std::pair<std::vector<int>*, int>*>(ud);
            p->first->push_back(p->second);
            return SAGE2_OK;
        };
        std::pair<std::vector<int>*, int> a{&order, 1}, b{&order, 2}, c{&order, 3};
        auto hA = inline_pool.submit({TaskPriority::Normal, kTaskHeld, {}, rec, &a, "A"});
        CHECK(hA.has_value());
        const TaskHandle depsB[] = {*hA};
        auto hB = inline_pool.submit({TaskPriority::Normal, kTaskNone, depsB, rec, &b, "B"});
        CHECK(hB.has_value());
        const TaskHandle depsC[] = {*hB};
        auto hC = inline_pool.submit({TaskPriority::Normal, kTaskMainThread, depsC, rec, &c, "C"});
        CHECK(hC.has_value());
        CHECK(order.empty());
        CHECK(inline_pool.release_hold(*hA) == SAGE2_OK);
        CHECK(order.size() == 2u && order[0] == 1 && order[1] == 2);
        CHECK(inline_pool.pump_main(0, 1) == 1u);
        CHECK(order.size() == 3u && order[2] == 3);
        Sage2Result rA = -1, rB = -1, rC = -1;
        CHECK(inline_pool.poll(*hA, &rA) == SAGE2_OK && rA == SAGE2_OK);
        CHECK(inline_pool.poll(*hB, &rB) == SAGE2_OK && rB == SAGE2_OK);
        CHECK(inline_pool.poll(*hC, &rC) == SAGE2_OK && rC == SAGE2_OK);
        // Stale handles rejected cleanly.
        CHECK(inline_pool.poll(*hA) == SAGE2_ERROR_NOT_FOUND);
    }

    // 2. Cancellation propagation + ALWAYS_RUN cleanup + bounded backpressure.
    {
        JobSystem pool(JobSystemConfig{2u, 16u, 32u, 1u});
        std::atomic<int> cleanup_ran{0};
        std::atomic<int> skipped_ran{0};
        auto fail_fn = [](const TaskContext&, void*) noexcept -> Sage2Result { return SAGE2_ERROR_ARGUMENT; };
        auto skip_fn = [](const TaskContext&, void* ud) noexcept -> Sage2Result {
            static_cast<std::atomic<int>*>(ud)->fetch_add(1);
            return SAGE2_OK;
        };
        auto clean_fn = [](const TaskContext&, void* ud) noexcept -> Sage2Result {
            static_cast<std::atomic<int>*>(ud)->fetch_add(1);
            return SAGE2_OK;
        };
        auto h1 = pool.submit({TaskPriority::High, kTaskHeld, {}, fail_fn, nullptr, "fail"});
        CHECK(h1.has_value());
        const TaskHandle d1[] = {*h1};
        auto h2 = pool.submit({TaskPriority::Normal, kTaskNone, d1, skip_fn, &skipped_ran, "skip"});
        auto h3 = pool.submit({TaskPriority::Normal, kTaskAlwaysRun, d1, clean_fn, &cleanup_ran, "clean"});
        CHECK(h2.has_value() && h3.has_value());
        CHECK(pool.release_hold(*h1) == SAGE2_OK);
        Sage2Result r1 = 0, r2 = 0, r3 = 0;
        CHECK(pool.wait(*h1, &r1) == SAGE2_OK && r1 == SAGE2_ERROR_ARGUMENT);
        CHECK(pool.wait(*h2, &r2) == SAGE2_OK && r2 == kTaskCancelled);
        CHECK(pool.wait(*h3, &r3) == SAGE2_OK && r3 == SAGE2_OK);
        CHECK(skipped_ran.load() == 0);
        CHECK(cleanup_ran.load() == 1);

        // Saturate 16-slot pool with held tasks and assert SAGE2_ERROR_CAPACITY backpressure.
        std::vector<TaskHandle> held;
        for (int i = 0; i < 16; ++i) {
            auto h = pool.submit({TaskPriority::Low, kTaskHeld, {}, skip_fn, &skipped_ran, "held"});
            CHECK(h.has_value());
            held.push_back(*h);
        }
        auto overflow = pool.submit({TaskPriority::Low, kTaskHeld, {}, skip_fn, &skipped_ran, "overflow"});
        CHECK(!overflow.has_value() && overflow.error() == SAGE2_ERROR_CAPACITY);
        CHECK(pool.stats().rejected >= 1u);
        CHECK(pool.quiesce(true) == SAGE2_OK);
        for (TaskHandle h : held) (void)pool.release(h);
    }

    // 3. Deadlock-free nested wait-helping: 24 nested waits over a single worker!
    {
        JobSystem pool(JobSystemConfig{1u, 512u, 1024u, 1u});
        struct Nest { JobSystem* pool; int depth; std::atomic<int>* total; };
        struct Rec {
            static Sage2Result run(const TaskContext& ctx, void* ud) noexcept {
                auto* n = static_cast<Nest*>(ud);
                n->total->fetch_add(1, std::memory_order_relaxed);
                if (n->depth <= 0) return SAGE2_OK;
                Nest child{n->pool, n->depth - 1, n->total};
                auto h = ctx.pool->submit({TaskPriority::High, kTaskNone, {}, &Rec::run, &child, "rec"});
                if (!h) return h.error();
                Sage2Result cr = SAGE2_OK;
                const Sage2Result wr = ctx.pool->wait(*h, &cr);
                return wr == SAGE2_OK ? cr : wr;
            }
        };
        std::atomic<int> total{0};
        Nest root{&pool, 24, &total};
        auto h = pool.submit({TaskPriority::High, kTaskNone, {}, &Rec::run, &root, "root"});
        CHECK(h.has_value());
        Sage2Result rr = -1;
        CHECK(pool.wait(*h, &rr) == SAGE2_OK && rr == SAGE2_OK);
        CHECK(total.load() == 25);
    }

    // 4. Work-stealing + parallel_for stress across 4 workers.
    {
        JobSystem pool(JobSystemConfig{4u, 2048u, 8192u, 1u});
        constexpr std::uint32_t kN = 100000u;
        std::vector<std::uint64_t> data(kN, 0u);
        auto fill = [](std::uint32_t begin, std::uint32_t end, std::uint32_t, void* ud) noexcept {
            auto* arr = static_cast<std::uint64_t*>(ud);
            for (std::uint32_t i = begin; i < end; ++i) arr[i] = static_cast<std::uint64_t>(i + 1u);
        };
        CHECK(pool.parallel_for(kN, 256u, fill, data.data()) == SAGE2_OK);
        std::uint64_t sum = 0;
        for (auto v : data) sum += v;
        CHECK(sum == (std::uint64_t{kN} * (kN + 1u)) / 2u);

        // Spawn a worker task that fans out 256 child tasks onto its local Chase-Lev deque so siblings steal!
        struct FanOut {
            std::atomic<std::uint32_t> done{0};
            static Sage2Result leaf(const TaskContext&, void* ud) noexcept {
                // Tiny spin to give sibling workers time to steal from deque.
                volatile std::uint32_t acc = 0;
                for (std::uint32_t i = 0; i < 400u; ++i) acc += i;
                static_cast<FanOut*>(ud)->done.fetch_add(1u, std::memory_order_relaxed);
                return SAGE2_OK;
            }
            static Sage2Result spawner(const TaskContext& ctx, void* ud) noexcept {
                std::vector<TaskHandle> kids;
                kids.reserve(256);
                for (int i = 0; i < 256; ++i) {
                    auto h = ctx.pool->submit({TaskPriority::Normal, kTaskNone, {}, &FanOut::leaf, ud, "leaf"});
                    if (h) kids.push_back(*h);
                }
                for (TaskHandle h : kids) (void)ctx.pool->wait(h);
                return SAGE2_OK;
            }
        } fan;
        auto root = pool.submit({TaskPriority::High, kTaskNone, {}, &FanOut::spawner, &fan, "spawner"});
        CHECK(root.has_value());
        CHECK(pool.wait(*root) == SAGE2_OK);
        CHECK(fan.done.load() == 256u);
        const auto st = pool.stats();
        CHECK(st.completed >= 257u && st.parallel_for_batches == 1u && st.parallel_for_chunks > 1u);
        std::printf("  JobSystem 4w fan-out: completed=%llu steals=%llu pf_chunks=%llu\n",
                    static_cast<unsigned long long>(st.completed),
                    static_cast<unsigned long long>(st.steals),
                    static_cast<unsigned long long>(st.parallel_for_chunks));
    }
}

void test_parallel_ecs_determinism_and_domains() {
    // Conflict matrix checks
    CHECK(!EcsPhaseScheduler::conflicts(kReadTransform, kReadTransform));
    CHECK(!EcsPhaseScheduler::conflicts(kReadTransform, kWriteRenderable));
    CHECK(EcsPhaseScheduler::conflicts(kWriteTransform, kReadTransform));  // RAW
    CHECK(EcsPhaseScheduler::conflicts(kReadTransform, kWriteTransform));  // WAR
    CHECK(EcsPhaseScheduler::conflicts(kWriteTransform, kWriteTransform)); // WAW
    CHECK(EcsPhaseScheduler::conflicts(kReadTransform, kAccessExclusive));

    auto run_ecs_scenario = [](std::uint32_t workers, bool include_cosmetic,
                               std::uint32_t& out_entity_count, int& out_cosmetic_ran) -> std::uint64_t {
        GenerationSource gens;
        Scene scene(gens, 4096u);
        JobSystem pool(JobSystemConfig{workers, 2048u, 8192u, 1u});

        std::vector<Sage2Entity> ents;
        ents.reserve(1000);
        for (int i = 0; i < 1000; ++i) {
            auto e = scene.create();
            CHECK(e.has_value());
            Transform xf = identity_transform;
            xf.position = {static_cast<float>(i) * 0.25f, 1.0f, -static_cast<float>(i % 17)};
            CHECK(scene.set_transform(*e, xf).has_value());
            ents.push_back(*e);
        }

        struct SimData {
            const std::vector<Sage2Entity>* ents;
            std::atomic<int> cosmetic_hits{0};
            std::atomic<int> read_sum{0};
        } sim{&ents};

        EcsPhaseScheduler sched;
        // System 0 & 1: two read-only Transform readers (can run concurrently!)
        auto reader_sys = [](const EcsSystemContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* d = static_cast<SimData*>(ud);
            int acc = 0;
            for (Sage2Entity e : *d->ents) {
                auto xf = ctx.scene->transform(e);
                if (xf && xf->position.y > 0.0f) ++acc;
            }
            d->read_sum.fetch_add(acc, std::memory_order_relaxed);
            return SAGE2_OK;
        };
        CHECK(sched.add_system({"read_a", kReadTransform, SimDomain::Authoritative, reader_sys, &sim}).has_value());
        CHECK(sched.add_system({"read_b", kReadTransform, SimDomain::Authoritative, reader_sys, &sim}).has_value());

        // System 2: authoritative writer integrating positions via parallel_for + spawning 2 deferred entities.
        auto writer_sys = [](const EcsSystemContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* d = static_cast<SimData*>(ud);
            struct SliceCtx { Scene* scene; const std::vector<Sage2Entity>* ents; float dt; } sc{ctx.scene, d->ents, ctx.dt};
            (void)ctx.jobs->parallel_for(static_cast<std::uint32_t>(d->ents->size()), 128u,
                [](std::uint32_t b, std::uint32_t e, std::uint32_t, void* p) noexcept {
                    auto* s = static_cast<SliceCtx*>(p);
                    auto& reg = s->scene->registry();
                    for (std::uint32_t i = b; i < e; ++i) {
                        auto& xf = reg.get<Transform>((*s->ents)[i]);
                        xf.position.x += 2.0f * s->dt;
                        xf.position.y += 0.5f * s->dt;
                    }
                }, &sc);
            const std::uint32_t pending = ctx.commands->create_entity();
            Transform spawned = identity_transform;
            spawned.position = {42.0f, 7.0f, -3.0f};
            ctx.commands->set_transform(pending, spawned);
            return SAGE2_OK;
        };
        CHECK(sched.add_system({"integrate", kReadTransform | kWriteTransform, SimDomain::Authoritative, writer_sys, &sim}).has_value());

        // System 3: cosmetic-only system (skipped when include_cosmetic == false -> co-op server seam!)
        auto cosmetic_sys = [](const EcsSystemContext&, void* ud) noexcept -> Sage2Result {
            static_cast<SimData*>(ud)->cosmetic_hits.fetch_add(1, std::memory_order_relaxed);
            return SAGE2_OK;
        };
        CHECK(sched.add_system({"cosmetic_wind", kReadTransform | kWriteUser0, SimDomain::Cosmetic, cosmetic_sys, &sim}).has_value());

        for (int step = 0; step < 5; ++step) {
            auto applied = sched.execute(scene, pool, 1.0f / 60.0f, include_cosmetic);
            CHECK(applied.has_value() && *applied == 2u);
        }
        CHECK(sim.read_sum.load() == 10000);
        out_cosmetic_ran = sim.cosmetic_hits.load();
        out_entity_count = static_cast<std::uint32_t>(scene.registry().storage<Transform>().size());
        return hash_scene_transforms(scene, ents);
    };

    std::uint32_t cnt0 = 0, cnt4 = 0, cnt_auth = 0;
    int cos0 = 0, cos4 = 0, cos_auth = 0;
    const std::uint64_t digest0 = run_ecs_scenario(0u, true, cnt0, cos0);
    const std::uint64_t digest4 = run_ecs_scenario(4u, true, cnt4, cos4);
    const std::uint64_t digest_auth = run_ecs_scenario(4u, false, cnt_auth, cos_auth);
    CHECK(digest0 == digest4);
    CHECK(digest0 == digest_auth);
    CHECK(cnt0 == 1005u && cnt4 == 1005u);
    CHECK(cos0 == 5 && cos4 == 5 && cos_auth == 0);
}

void test_jolt_shared_job_system() {
    Sage2EngineApi core{};
    Sage2GameplayApi game{};
    Sage2TelemetryApi tel{};
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core) == SAGE2_OK);
    CHECK(sage2_get_gameplay_api(SAGE2_GAMEPLAY_ABI_VERSION, sizeof(game), &game) == SAGE2_OK);
    CHECK(sage2_get_telemetry_api(SAGE2_TELEMETRY_ABI_VERSION, sizeof(tel), &tel) == SAGE2_OK);

    Sage2Engine eng = SAGE2_INVALID_ENGINE;
    Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof(cfg), 256u, 64u, nullptr, nullptr};
    CHECK(core.create(&cfg, &eng) == SAGE2_OK);

    Sage2JobStats before{};
    CHECK(tel.job_stats(eng, &before) == SAGE2_OK);
    CHECK(before.worker_count >= 1u);

    Sage2Entity floor = SAGE2_INVALID_ENTITY;
    CHECK(core.entity_create(eng, &floor) == SAGE2_OK);
    Sage2Transform fxf{{0.0f, -0.5f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}};
    CHECK(core.transform_set(eng, floor, &fxf) == SAGE2_OK);
    Sage2PhysicsBodyDesc fdesc{SAGE2_SHAPE_BOX, SAGE2_MOTION_STATIC, 0u, 0u, {40.0f, 0.5f, 40.0f}, 0.0f, 0.5f, 0.2f, 0.0f, 0.0f};
    CHECK(game.physics_body_add(eng, floor, &fdesc) == SAGE2_OK);

    std::vector<Sage2Entity> balls;
    balls.reserve(64);
    for (int i = 0; i < 64; ++i) {
        Sage2Entity b = SAGE2_INVALID_ENTITY;
        CHECK(core.entity_create(eng, &b) == SAGE2_OK);
        Sage2Transform bxf{
            {static_cast<float>((i % 8) - 4) * 1.4f, 3.0f + static_cast<float>(i / 8) * 1.1f, static_cast<float>((i / 8) - 4) * 1.4f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}};
        CHECK(core.transform_set(eng, b, &bxf) == SAGE2_OK);
        Sage2PhysicsBodyDesc bdesc{SAGE2_SHAPE_SPHERE, SAGE2_MOTION_DYNAMIC, 0u, 0u, {0.4f, 0.4f, 0.4f}, 1.0f, 0.4f, 0.3f, 0.05f, 0.05f};
        CHECK(game.physics_body_add(eng, b, &bdesc) == SAGE2_OK);
        balls.push_back(b);
    }

    const auto t0 = std::chrono::steady_clock::now();
    for (int step = 0; step < 90; ++step) {
        CHECK(game.physics_step(eng, 1.0f / 60.0f) == SAGE2_OK);
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    float mean_y = 0.0f;
    for (Sage2Entity b : balls) {
        Sage2Transform xf{};
        CHECK(core.transform_get(eng, b, &xf) == SAGE2_OK && std::isfinite(xf.position.y));
        CHECK(xf.position.y > 0.1f && xf.position.y < 12.0f);
        mean_y += xf.position.y;
    }
    mean_y /= static_cast<float>(balls.size());

    Sage2JobStats after{};
    CHECK(tel.job_stats(eng, &after) == SAGE2_OK);
    CHECK(after.submitted > before.submitted && after.completed > before.completed);
    std::printf("  Jolt 64-body 90-step on Engine::JobSystem (%uw): %.2f ms (mean_y=%.3f, jobs=%llu, steals=%llu)\n",
                after.worker_count, ms, mean_y,
                static_cast<unsigned long long>(after.completed - before.completed),
                static_cast<unsigned long long>(after.steals - before.steals));
    CHECK(core.destroy(eng) == SAGE2_OK);
}

void test_telemetry_c11_abi() {
    Sage2EngineApi core{};
    Sage2TelemetryApi tel{};
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core) == SAGE2_OK);
    CHECK(sage2_get_telemetry_api(999u, sizeof(tel), &tel) == SAGE2_ERROR_ABI_VERSION);
    CHECK(sage2_get_telemetry_api(SAGE2_TELEMETRY_ABI_VERSION, 8u, &tel) == SAGE2_ERROR_BUFFER_SIZE);
    CHECK(sage2_get_telemetry_api(SAGE2_TELEMETRY_ABI_VERSION, sizeof(tel), &tel) == SAGE2_OK);

    Sage2Engine eng = SAGE2_INVALID_ENGINE;
    Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof(cfg), 64u, 64u, nullptr, nullptr};
    CHECK(core.create(&cfg, &eng) == SAGE2_OK);

    Sage2JobStats jst{};
    CHECK(tel.job_stats(eng, &jst) == SAGE2_OK);
    CHECK(jst.worker_count >= 1u && jst.max_tasks >= 1024u);

    Sage2FramePacingStats pacing{};
    CHECK(tel.frame_pacing(eng, &pacing) == SAGE2_OK);
    CHECK(pacing.total_frames == 0u);

    std::uint32_t req = 0u;
    CHECK(tel.export_trace_json(eng, nullptr, 0u, &req) == SAGE2_OK && req > 16u);
    std::vector<char> buf(req);
    CHECK(tel.export_trace_json(eng, buf.data(), req, &req) == SAGE2_OK);
    CHECK(std::strstr(buf.data(), "\"traceEvents\"") != nullptr);

    CHECK(tel.reset_pacing(eng) == SAGE2_OK);
    CHECK(core.destroy(eng) == SAGE2_OK);
}

} // namespace

int main() {
    test_chase_lev_deque();
    test_job_system_contracts();
    test_parallel_ecs_determinism_and_domains();
    test_jolt_shared_job_system();
    test_telemetry_c11_abi();
    std::puts("PASS m5.jobs-parallel-ecs (Chase-Lev work-stealing, DAG/cancel/nested-wait, parallel EnTT, Jolt bridge, C11 Telemetry ABI)");
    return 0;
}
