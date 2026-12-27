// SPDX-License-Identifier: Apache-2.0
// Trial step 4, in a release build with nothing else running: dig speed, the time from a dig to its new
// mesh and collider while a 60 Hz loop runs, and the memory of a 256 m square area.
#include "chunk_mesh.hpp"
#include "physics.hpp"
#include "render/cluster_dag.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

namespace {
using namespace dig;
using Clock = std::chrono::steady_clock;
using sage2::math::Vec3;

double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
double cpu_ms() { // of this thread
    timespec t{};
    CHECK(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0);
    return static_cast<double>(t.tv_sec) * 1e3 + static_cast<double>(t.tv_nsec) / 1e6;
}
double memory_mb() { // allocated and not freed; the process size would also count freed memory not handed back
#ifdef __APPLE__
    return static_cast<double>(mstats().bytes_used) / 1048576.0;
#else
    const auto info = mallinfo2();
    return static_cast<double>(info.uordblks + info.hblkhd) / 1048576.0;
#endif
}
struct Summary { double median, p95, worst; };
Summary summarise(std::vector<double> v) {
    CHECK(!v.empty());
    std::sort(v.begin(), v.end());
    return {v[v.size() / 2], v[std::min(v.size() - 1, v.size() * 95 / 100)], v.back()};
}

VxWorld make_world(int half_chunks, int below, int above, int ground_z) {
    const VxWorldDesc d{sizeof(VxWorldDesc), 0, {-half_chunks, -half_chunks, -below}, {half_chunks, half_chunks, above}, ground_z, ground_z - 20, -below * 64 + 4, 0};
    VxWorld w = 0;
    CHECK(vx_world_create(&d, &w) == VX_OK);
    return w;
}

struct Digger { // digs centred within 1 m below the surface, anywhere the sphere fits
    std::mt19937 random{11};
    int half, ground, radius;
    void next(std::int64_t c[3]) {
        const int room = half - radius - 1;
        for (int k = 0; k < 2; ++k) c[k] = static_cast<std::int64_t>(random() % static_cast<unsigned>(2 * room * 256)) - room * 256;
        c[2] = ground * 256 - static_cast<std::int64_t>(random() % static_cast<unsigned>(radius * 256));
    }
};

bool dig_speed(const char* name, int radius) {
    VxWorld w = 0;
    Digger digger{std::mt19937{11}, 256, 10, radius};
    std::vector<double> batches;
    std::uint64_t removed = 0;
    for (int b = 0; b < 40; ++b) {
        if (b % 2 == 0) { // new ground, or later digs would mostly remove air
            CHECK(b == 0 || vx_world_destroy(w) == VX_OK);
            w = make_world(4, 1, 1, 10);
        }
        std::int64_t c[100][3];
        for (auto& p : c) digger.next(p);
        const double start = cpu_ms();
        for (const auto& p : c) {
            VxDigResult r;
            CHECK(vx_world_dig_sphere(w, p, radius * 256, &r) == VX_OK);
            for (const auto n : r.removed) removed += n;
        }
        batches.push_back(cpu_ms() - start);
    }
    CHECK(vx_world_destroy(w) == VX_OK);
    const auto s = summarise(batches);
    std::printf("dig, %s: 100 digs of 1 m radius take %.2f ms of CPU time (median of %zu batches; slowest %.2f), %.0f voxels each\n",
                name, s.median, batches.size(), s.worst, static_cast<double>(removed) / (batches.size() * 100.0));
    return s.median < 2.0;
}

enum class Form { None, Bvh, Clusters };

struct Built { // one chunk, ready to swap in
    Coord chunk{};
    std::shared_ptr<sage2::PhysicsWorld::StaticShape> shape;
    std::size_t triangles{}, bytes{};
};
struct Job { std::int64_t center[3]; Clock::time_point asked; };
struct Parts { double dig{}, read{}, mesh{}, draw{}, collide{}; std::size_t chunks{}, triangles{}; };
struct Done { Job job; std::vector<Built> chunks; Parts parts; double built{}; };
void add(Parts& to, const Parts& p) {
    to.mesh += p.mesh; to.draw += p.draw; to.collide += p.collide; to.chunks += p.chunks; to.triangles += p.triangles;
}

Built build(const Snapshot& snapshot, const Coord& c, float voxel, Form form, Parts& p) {
    auto t = Clock::now();
    const auto lap = [&t] { const auto now = Clock::now(); const double d = ms(now - t); t = now; return d; };
    ChunkMesh mesh = build_mesh(snapshot, c, voxel);
    Built out{c, {}, mesh.triangles.size(), mesh.triangles.size() * sizeof(mesh.triangles[0])};
    p.mesh += lap();
    if (!mesh.soup.empty()) out.shape = sage2::PhysicsWorld::build_mesh_shape(mesh.soup);
    CHECK(mesh.soup.empty() || out.shape);
    p.collide += lap();
    if (form == Form::Bvh && !mesh.triangles.empty()) {
        const auto tree = sage2::render::build_bvh(std::move(mesh.triangles));
        out.bytes += tree.nodes.size() * sizeof(tree.nodes[0]) + tree.indices.size() * sizeof(tree.indices[0]);
    } else if (form == Form::Clusters && !mesh.triangles.empty()) {
        sage2::render::ClusterCookOptions options{};
        options.keep_uv = true; // uv.x is the material
        const auto cooked = sage2::render::cook_cluster_dag(mesh.triangles, options);
        CHECK(!cooked.pages.empty());
        out.bytes = cooked.pages.size() * sage2::render::kClusterPageBytes + cooked.clusters.size() * sizeof(cooked.clusters[0]);
    }
    p.draw += lap();
    ++p.chunks; p.triangles += out.triangles;
    return out;
}

// The same for several chunks, on the engine's workers. Called from a thread that may wait.
struct BuildTask { const Snapshot* snapshot; Coord chunk; float voxel; Form form; Built out; Parts parts; std::atomic<int>* left; };
std::vector<Built> build_on_workers(sage2::core::JobSystem& jobs, const Snapshot& snapshot, const std::vector<Coord>& chunks, float voxel, Form form, Parts& p) {
    std::atomic<int> left{static_cast<int>(chunks.size())};
    std::vector<BuildTask> tasks;
    for (const auto& c : chunks) tasks.push_back({&snapshot, c, voxel, form, {}, {}, &left});
    for (auto& task : tasks) {
        sage2::core::TaskDesc desc{};
        desc.priority = sage2::core::TaskPriority::Low; // physics goes first
        desc.flags = sage2::core::kTaskDetached;
        desc.user_data = &task;
        desc.name = "dig.build";
        desc.function = [](const sage2::core::TaskContext&, void* user) noexcept -> Sage2Result {
            auto& t = *static_cast<BuildTask*>(user);
            t.out = build(*t.snapshot, t.chunk, t.voxel, t.form, t.parts);
            t.left->fetch_sub(1, std::memory_order_release);
            return SAGE2_OK;
        };
        CHECK(jobs.submit(desc));
    }
    while (left.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::microseconds(100));
    std::vector<Built> out;
    for (auto& t : tasks) { add(p, t.parts); out.push_back(std::move(t.out)); }
    return out;
}

Vec3 origin_of(const Coord& c, float voxel) {
    const float s = voxel * VX_CHUNK_EDGE;
    return to_engine(static_cast<float>(c[0]) * s, static_cast<float>(c[1]) * s, static_cast<float>(c[2]) * s);
}

// One thread digs, and builds alone or on the engine's workers; the main thread steps physics at 60 Hz
// and swaps finished colliders in.
bool latency(const char* name, bool workers, Form form, float voxel, int worn, int digs) {
    constexpr double kFrame = 1000.0 / 60.0;
    const int radius = static_cast<int>(1.0f / voxel + 0.5f), half = 4;
    const VxWorld w = make_world(half, 1, 1, 10);
    Digger digger{std::mt19937{5}, half * 64, 10, radius};
    for (int i = 0; i < worn; ++i) {
        std::int64_t c[3];
        digger.next(c);
        CHECK(vx_world_dig_sphere(w, c, radius * 256, nullptr) == VX_OK);
    }
    sage2::core::JobSystem jobs{{4u, 2048u, 8192u, 1u}}; // as the engine sets it up
    sage2::GenerationSource generations;
    sage2::Scene scene{generations, 512};
    sage2::PhysicsWorld physics{&jobs};
    std::map<Coord, std::uint64_t> colliders;
    const auto place = [&](const Built& b) {
        auto& id = colliders[b.chunk];
        physics.remove_static(id);
        const Vec3 o = origin_of(b.chunk, voxel);
        id = b.shape ? physics.add_static(b.shape, {o.x, o.y, o.z}) : 0;
        CHECK(!b.shape || id);
    };
    {
        Snapshot all{w};
        Parts ignored;
        for (int z = -1; z < 1; ++z) for (int y = -half; y < half; ++y) for (int x = -half; x < half; ++x) CHECK(all.load({x, y, z}));
        for (int z = -1; z < 1; ++z) for (int y = -half; y < half; ++y) for (int x = -half; x < half; ++x) place(build(all, {x, y, z}, voxel, Form::None, ignored));
    }
    for (int i = 0; i < 200; ++i) { // loose balls, so a step has work to do
        const auto e = scene.create();
        CHECK(e);
        sage2::Transform at = sage2::identity_transform;
        const float room = static_cast<float>(half * 64) * voxel * 0.8f;
        at.position = {(static_cast<float>(i % 20) / 9.5f - 1) * room, 10 * voxel + 1.0f, (static_cast<float>(i / 20) / 4.5f - 1) * room};
        CHECK(scene.set_transform(*e, at));
        Sage2PhysicsBodyDesc ball{};
        ball.shape_type = SAGE2_SHAPE_SPHERE; ball.motion_type = SAGE2_MOTION_DYNAMIC;
        ball.half_extents = {0.3f, 0, 0}; ball.mass = 5; ball.friction = 0.6f;
        CHECK(physics.add_body(scene, *e, ball));
    }

    std::mutex mutex;
    std::deque<Job> asked;
    std::deque<Done> ready;
    std::atomic<bool> stop{false};
    std::thread builder([&] {
        while (!stop) {
            Job job{};
            {
                const std::lock_guard lock{mutex};
                if (!asked.empty()) { job = asked.front(); asked.pop_front(); }
            }
            if (job.asked == Clock::time_point{}) { std::this_thread::sleep_for(std::chrono::microseconds(200)); continue; }
            Done done{job, {}, {}, 0};
            const auto start = Clock::now();
            VxDigResult dug;
            CHECK(vx_world_dig_sphere(w, job.center, radius * 256, &dug) == VX_OK);
            const auto after_dig = Clock::now();
            Snapshot snapshot{w};
            const auto which = chunks_to_rebuild(dug);
            std::vector<Coord> inside;
            for (const auto& c : which) if (snapshot.load(c)) inside.push_back(c);
            done.parts.dig = ms(after_dig - start);
            done.parts.read = ms(Clock::now() - after_dig);
            if (workers) done.chunks = build_on_workers(jobs, snapshot, inside, voxel, form, done.parts);
            else for (const auto& c : inside) done.chunks.push_back(build(snapshot, c, voxel, form, done.parts));
            done.built = ms(Clock::now() - start);
            const std::lock_guard lock{mutex};
            ready.push_back(std::move(done));
        }
    });

    std::vector<double> total, built, busy_quiet, busy_dig, dig, read, mesh, draw, collide;
    std::size_t chunks = 0, triangles = 0;
    int sent = 0;
    auto tick = Clock::now();
    const int warmup = 60, every = 6;
    for (int frame = 0; static_cast<int>(total.size()) < digs; ++frame) {
        CHECK(frame < warmup + digs * every + 3000);
        std::this_thread::sleep_until(tick);
        const auto start = Clock::now();
        std::vector<Done> now;
        {
            const std::lock_guard lock{mutex};
            while (!ready.empty()) { now.push_back(std::move(ready.front())); ready.pop_front(); }
        }
        for (const auto& d : now) {
            for (const auto& b : d.chunks) place(b);
            total.push_back(ms(Clock::now() - d.job.asked));
            built.push_back(d.built);
            dig.push_back(d.parts.dig); read.push_back(d.parts.read); mesh.push_back(d.parts.mesh); draw.push_back(d.parts.draw); collide.push_back(d.parts.collide);
            chunks += d.parts.chunks; triangles += d.parts.triangles;
        }
        if (frame >= warmup && frame % every == 0 && sent < digs) {
            Job job{{}, Clock::now()};
            digger.next(job.center);
            ++sent;
            const std::lock_guard lock{mutex};
            asked.push_back(job);
        }
        CHECK(physics.step(scene, 1.0f / 60));
        const double busy = ms(Clock::now() - start);
        if (frame >= warmup) (now.empty() ? busy_quiet : busy_dig).push_back(busy);
        tick += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double, std::milli>(kFrame));
    }
    stop = true;
    builder.join();
    CHECK(vx_world_destroy(w) == VX_OK);

    const auto t = summarise(total), b = summarise(built), quiet = summarise(busy_quiet), with = summarise(busy_dig);
    std::printf("%s: dig to swapped-in mesh and collider %.1f ms (p95 %.1f, worst %.1f); building alone %.1f (p95 %.1f, worst %.1f)\n",
                name, t.median, t.p95, t.worst, b.median, b.p95, b.worst);
    std::printf("    median work, added up over threads: dig %.2f, read %.2f, mesh %.2f, draw form %.2f, collider %.2f ms; %.1f chunks and %.0f triangles per dig\n",
                summarise(dig).median, summarise(read).median, summarise(mesh).median, summarise(draw).median, summarise(collide).median,
                static_cast<double>(chunks) / digs, static_cast<double>(triangles) / digs);
    std::printf("    main thread, of 16.7 ms: %.2f ms worst when swapping, %.2f ms worst otherwise\n", with.worst, quiet.worst);
    return t.worst < 50.0 && with.worst < kFrame && quiet.worst < kFrame;
}

void memory(const char* name, float voxel, int below, int above) {
    const int half = static_cast<int>(128.0f / (voxel * VX_CHUNK_EDGE) + 0.5f), radius = static_cast<int>(1.0f / voxel + 0.5f);
    const double empty = memory_mb();
    auto t = Clock::now();
    const VxWorld w = make_world(half, below, above, 10);
    const double made = ms(Clock::now() - t), fresh = memory_mb();
    Digger digger{std::mt19937{5}, half * 64, 10, radius};
    for (int i = 0; i < 10000; ++i) {
        std::int64_t c[3];
        digger.next(c);
        CHECK(vx_world_dig_sphere(w, c, radius * 256, nullptr) == VX_OK);
    }
    const double dug = memory_mb();
    std::size_t saved = 0;
    CHECK(vx_world_save(w, nullptr, 0, &saved) == VX_ERROR_BUFFER_SIZE);
    std::printf("memory, %s: %d x %d x %d chunks (made in %.0f ms): voxels %.0f MB fresh, %.0f MB after 10,000 digs; saved %.0f MB\n",
                name, 2 * half, 2 * half, below + above, made, fresh - empty, dug - empty, static_cast<double>(saved) / 1048576.0);
    // Every collider and mesh of the dug area, as a host with no streaming would hold them.
    const double before = memory_mb();
    std::vector<Built> all;
    std::size_t bytes = 0, triangles = 0;
    t = Clock::now();
    std::mutex mutex;
    std::atomic<int> next{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 6; ++i) threads.emplace_back([&] {
        for (int row = next++; row < 2 * half; row = next++) {
            std::vector<Built> mine;
            Parts ignored;
            for (int x = -half; x < half; ++x) for (int z = -below; z < above; ++z) {
                Snapshot s{w};
                const Coord c{x, row - half, z};
                CHECK(s.load(c));
                mine.push_back(build(s, c, voxel, Form::Clusters, ignored));
            }
            const std::lock_guard lock{mutex};
            for (auto& b : mine) { bytes += b.bytes; triangles += b.triangles; all.push_back(std::move(b)); }
        }
    });
    for (auto& th : threads) th.join();
    std::printf("    all its meshes: %.1f million triangles, %.0f MB as cluster pages; its colliders: %.0f MB; built in %.1f s on 6 threads\n",
                static_cast<double>(triangles) / 1e6, static_cast<double>(bytes) / 1048576.0, memory_mb() - before, ms(Clock::now() - t) / 1000);
    CHECK(vx_world_destroy(w) == VX_OK);
}
} // namespace

int main(int argc, char** argv) {
    const std::string only = argc > 1 ? argv[1] : "";
    bool ok = true;
    if (only.empty() || only == "dig") {
        ok &= dig_speed("10 cm voxels", 10);
        (void)dig_speed("5 cm voxels", 20); // for information; the limit is set for 10 cm
    }
    if (only.empty() || only == "latency") {
        constexpr int kDigs = 120; // each run lasts 13 s, so the whole program about a minute
        ok &= latency("fresh ground, cluster pages, 4 workers", true, Form::Clusters, 0.1f, 0, kDigs);
        ok &= latency("dug-up ground, cluster pages, 4 workers", true, Form::Clusters, 0.1f, 2000, kDigs);
        ok &= latency("dug-up ground, path-tracing tree, 4 workers", true, Form::Bvh, 0.1f, 2000, kDigs);
        (void)latency("dug-up ground, cluster pages, 1 thread", false, Form::Clusters, 0.1f, 2000, kDigs); // for comparison
    }
    if (only.empty() || only == "memory") memory("10 cm voxels", 0.1f, 2, 1);
    std::puts(ok ? "PASS measure" : "OVER THE LIMIT: dig 2 ms, 50 ms to swap, or 16.7 ms per frame");
    return ok ? 0 : 1;
}
