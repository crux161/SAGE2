// SPDX-License-Identifier: Apache-2.0
// M5 RenderGraph DAG, Aliasing, Sync2 Barrier, StagingRing, DeferredDestroy, PipelineCache & Profiler Tests.
#include "render/render_graph.hpp"
#include "render/gpu_infra.hpp"
#include "core/profiler.hpp"
#include "check.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace sage2::render;
using namespace sage2::core;

namespace {

void test_graph_two_pass_m6_culling_and_aliasing() {
    RenderGraphConfig cfg{};
    cfg.has_async_compute_queue = true;
    cfg.has_dedicated_transfer_queue = true;
    RenderGraph rg(cfg);

    // Imported swapchain + persistent previous Hi-Z history
    GraphImageDesc color_desc{1280, 720, 1, 1, 1, 37, 0x10, 1, 4};
    GraphImageDesc depth_desc{1280, 720, 1, 1, 1, 126, 0x20, 2, 4};
    GraphImageDesc hiz_desc{640, 360, 1, 1, 1, 100, 0x0C, 1, 4};
    GraphBufferDesc indirect_desc{4096, 0x180, false};
    GraphBufferDesc scratch_desc{65536, 0x80, false};

    const auto swap_id = rg.import_image("swapchain", color_desc, 0xAAA1, 0xAAA2, GraphAccess::Present, false);
    const auto prev_hiz = rg.import_image("prev_hiz", hiz_desc, 0xBBB1, 0xBBB2, GraphAccess::ComputeSampledRead, true);
    const auto cur_hiz = rg.import_image("cur_hiz", hiz_desc, 0xCCC1, 0xCCC2, GraphAccess::ComputeSampledRead, false);
    const auto depth_id = rg.create_image("depth_revz", depth_desc, kGraphTransient);
    const auto indirect_id = rg.create_buffer("indirect_args", indirect_desc, kGraphTransient);
    // Two non-overlapping transient scratch buffers with identical shape -> MUST alias into 1 physical slot!
    const auto scratch_a = rg.create_buffer("cull_scratch_a", scratch_desc, kGraphTransient);
    const auto scratch_b = rg.create_buffer("cull_scratch_b", scratch_desc, kGraphTransient);
    CHECK(swap_id && prev_hiz && cur_hiz && depth_id && indirect_id && scratch_a && scratch_b);

    std::vector<int> exec_log;
    auto rec = [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
        auto* log = static_cast<std::vector<int>*>(ud);
        log->push_back(static_cast<int>(ctx.pass_order_index));
        return SAGE2_OK;
    };

    // Pass 0: Compute Cull Pass 1 (reads prev_hiz, writes indirect_args + scratch_a)
    const auto p_cull1 = rg.add_pass("CullPass1", GraphPassKind::Compute, GraphQueueKind::AsyncCompute, rec, &exec_log);
    CHECK(rg.use(p_cull1, prev_hiz, GraphAccess::ComputeSampledRead) == SAGE2_OK);
    CHECK(rg.use(p_cull1, indirect_id, GraphAccess::BufferStorageWrite) == SAGE2_OK);
    CHECK(rg.use(p_cull1, scratch_a, GraphAccess::BufferStorageWrite) == SAGE2_OK);

    // Pass 1: Early Raster (reads indirect_args + scratch_a, writes swap + depth)
    const auto p_early = rg.add_pass("EarlyVisRaster", GraphPassKind::Raster, GraphQueueKind::Graphics, rec, &exec_log);
    CHECK(rg.use(p_early, indirect_id, GraphAccess::BufferIndirectRead) == SAGE2_OK);
    CHECK(rg.use(p_early, scratch_a, GraphAccess::BufferStorageRead) == SAGE2_OK);
    CHECK(rg.use(p_early, swap_id, GraphAccess::ColorAttachmentWrite) == SAGE2_OK);
    CHECK(rg.use(p_early, depth_id, GraphAccess::DepthAttachmentWrite) == SAGE2_OK);

    // Pass 2: Compute Hi-Z Downsample (reads depth, writes cur_hiz + scratch_b)
    const auto p_hiz = rg.add_pass("HiZDownsample", GraphPassKind::Compute, GraphQueueKind::Graphics, rec, &exec_log);
    CHECK(rg.use(p_hiz, depth_id, GraphAccess::ComputeSampledRead) == SAGE2_OK);
    CHECK(rg.use(p_hiz, cur_hiz, GraphAccess::ComputeStorageWrite) == SAGE2_OK);
    CHECK(rg.use(p_hiz, scratch_b, GraphAccess::BufferStorageWrite) == SAGE2_OK);

    // Pass 3: Late Raster with LOAD_OP_LOAD continuation on both Color and Depth!
    const auto p_late = rg.add_pass("LateVisRaster", GraphPassKind::Raster, GraphQueueKind::Graphics, rec, &exec_log);
    CHECK(rg.use(p_late, cur_hiz, GraphAccess::ComputeSampledRead) == SAGE2_OK);
    CHECK(rg.use(p_late, scratch_b, GraphAccess::BufferStorageRead) == SAGE2_OK);
    CHECK(rg.use(p_late, swap_id, GraphAccess::ColorAttachmentReadWrite, kGraphUseLoadOpLoad) == SAGE2_OK);
    CHECK(rg.use(p_late, depth_id, GraphAccess::DepthAttachmentReadWrite, kGraphUseLoadOpLoad) == SAGE2_OK);

    CHECK(rg.export_resource(swap_id, GraphAccess::Present) == SAGE2_OK);
    CHECK(rg.compile(0) == SAGE2_OK);

    const auto st = rg.stats();
    CHECK(st.pass_count == 4u);
    CHECK(st.load_continuations == 2u);
    CHECK(st.aliased_reuses >= 1u);
    CHECK(st.bytes_saved >= scratch_desc.size_bytes);
    CHECK(rg.physical_slot(scratch_a) == rg.physical_slot(scratch_b));
    CHECK(st.barrier_count > 0u);

    CHECK(rg.execute(1) == SAGE2_OK);
    CHECK(exec_log.size() == 4u && exec_log[0] == 0 && exec_log[3] == 3);

    // Atomic ping-pong import swap (prev_hiz <-> cur_hiz) with zero recompile!
    const GraphImportBinding swap_bindings[] = {
        {prev_hiz, 0xCCC1, 0xCCC2, GraphAccess::ComputeSampledRead, true},
        {cur_hiz, 0xBBB1, 0xBBB2, GraphAccess::ComputeSampledRead, false},
    };
    CHECK(rg.bind_imports(swap_bindings) == SAGE2_OK);
    CHECK(rg.native_handle(prev_hiz) == 0xCCC1u && rg.native_handle(cur_hiz) == 0xBBB1u);

    // Aliasing import batch must be rejected atomically without mutating prior bindings!
    const GraphImportBinding bad_alias[] = {
        {prev_hiz, 0xDDD1, 0xDDD2, GraphAccess::ComputeSampledRead, true},
        {cur_hiz, 0xDDD1, 0xDDD2, GraphAccess::ComputeSampledRead, false},
    };
    CHECK(rg.bind_imports(bad_alias) == SAGE2_ERROR_ARGUMENT);
    CHECK(rg.native_handle(prev_hiz) == 0xCCC1u && rg.native_handle(cur_hiz) == 0xBBB1u);

    const std::string json = rg.export_json();
    CHECK(json.find("\"CullPass1\"") != std::string::npos);
    CHECK(json.find("\"async_compute\"") != std::string::npos);
    CHECK(json.find("\"aliased_reuses\":1") != std::string::npos);

    // Reset invalidates prior generational handles!
    CHECK(rg.reset() == SAGE2_OK);
    CHECK(rg.physical_slot(scratch_a) == UINT32_MAX);
    CHECK(rg.trim(1) == SAGE2_OK);
}

// A transient that takes over memory starts with nothing in it, but has to wait for whoever had the memory before.
void test_graph_memory_changes_hands() {
    RenderGraph rg;
    const GraphBufferDesc scratch{65536, 0x80, false};
    const auto rec = [](const GraphPassExecContext&, void*) noexcept -> Sage2Result { return SAGE2_OK; };
    // Made in the opposite order of their use: who had the memory before follows from the passes.
    const auto third = rg.create_buffer("third", scratch, kGraphTransient), second = rg.create_buffer("second", scratch, kGraphTransient), first = rg.create_buffer("first", scratch, kGraphTransient);
    const auto kept = rg.create_buffer("kept", scratch, kGraphPersistent);
    const auto pass = [&](const char* name, GraphResourceId id, GraphAccess access) {
        const auto p = rg.add_pass(name, GraphPassKind::Compute, GraphQueueKind::Graphics, rec, nullptr);
        CHECK(rg.use(p, id, access) == SAGE2_OK);
        return p;
    };
    const auto start = pass("write first", first, GraphAccess::BufferStorageWrite);
    CHECK(rg.use(start, kept, GraphAccess::BufferStorageWrite) == SAGE2_OK);
    pass("write second", second, GraphAccess::BufferStorageWrite);
    pass("copy second", second, GraphAccess::BufferTransferSrc);
    pass("write third", third, GraphAccess::BufferTransferDst);
    CHECK(rg.compile(0) == SAGE2_OK);
    CHECK(rg.physical_slot(first) == rg.physical_slot(second) && rg.physical_slot(second) == rg.physical_slot(third) && rg.physical_slot(kept) != rg.physical_slot(first));
    const auto b = rg.compiled_barriers();
    std::size_t seen = 0;
    for (const auto& x : b) {
        const bool one = x.pass_order_index == 1, two = x.pass_order_index == 3;
        CHECK(x.handed_over == (one ? GraphAccess::BufferStorageWrite : two ? GraphAccess::BufferTransferSrc : GraphAccess::Undefined));
        if (one || two) { CHECK(x.before == GraphAccess::Undefined); ++seen; }
    }
    CHECK(seen == 2);
}

void test_graph_hazard_and_cycle_rejection() {
    // 1. Undefined read rejected.
    {
        RenderGraph rg;
        const auto buf = rg.create_buffer("undef_buf", {1024, 0x80, false});
        const auto p = rg.add_pass("ReadUndef", GraphPassKind::Compute, GraphQueueKind::Graphics, nullptr, nullptr);
        CHECK(rg.use(p, buf, GraphAccess::BufferStorageRead) == SAGE2_OK);
        CHECK(rg.compile() == SAGE2_ERROR_ARGUMENT);
    }

    // 2. Read-after-discard rejected.
    {
        RenderGraph rg;
        const auto buf = rg.create_buffer("disc_buf", {1024, 0x80, false});
        const auto p1 = rg.add_pass("WriteDiscard", GraphPassKind::Compute, GraphQueueKind::Graphics, nullptr, nullptr);
        const auto p2 = rg.add_pass("ReadAfterDiscard", GraphPassKind::Compute, GraphQueueKind::Graphics, nullptr, nullptr);
        CHECK(rg.use(p1, buf, GraphAccess::BufferStorageWrite, kGraphUseDiscardAfter) == SAGE2_OK);
        CHECK(rg.use(p2, buf, GraphAccess::BufferStorageRead) == SAGE2_OK);
        CHECK(rg.compile() == SAGE2_ERROR_ARGUMENT);
    }

    // 3. Explicit + derived dependency cycle rejected.
    {
        RenderGraph rg;
        const auto buf = rg.create_buffer("cyc_buf", {1024, 0x80, false});
        const auto p1 = rg.add_pass("Writer", GraphPassKind::Compute, GraphQueueKind::Graphics, nullptr, nullptr);
        const auto p2 = rg.add_pass("Reader", GraphPassKind::Compute, GraphQueueKind::Graphics, nullptr, nullptr);
        CHECK(rg.use(p1, buf, GraphAccess::BufferStorageWrite) == SAGE2_OK);
        CHECK(rg.use(p2, buf, GraphAccess::BufferStorageRead) == SAGE2_OK);
        CHECK(rg.add_dependency(p1, p2) == SAGE2_OK); // p1 after p2 contradicts RAW p2 after p1!
        CHECK(rg.compile() == SAGE2_ERROR_ARGUMENT);
    }

    // 4. Duplicate resource use in same pass rejected; cross-kind access rejected.
    {
        RenderGraph rg;
        const auto buf = rg.create_buffer("b", {512, 0x80, false});
        const auto p = rg.add_pass("P", GraphPassKind::Compute, GraphQueueKind::Graphics, nullptr, nullptr);
        CHECK(rg.use(p, buf, GraphAccess::ComputeStorageWrite) == SAGE2_ERROR_ASSET_TYPE);
        CHECK(rg.use(p, buf, GraphAccess::BufferStorageWrite) == SAGE2_OK);
        CHECK(rg.use(p, buf, GraphAccess::BufferStorageRead) == SAGE2_ERROR_ALREADY_EXISTS);
    }

    // 5. External pass contract & acknowledge enforcement.
    {
        RenderGraph rg;
        auto unacked = [](const GraphPassExecContext&, void*) noexcept -> Sage2Result { return SAGE2_OK; };
        const auto pe = rg.add_pass("Ext", GraphPassKind::External, GraphQueueKind::Graphics, unacked, nullptr);
        CHECK(rg.compile() == SAGE2_ERROR_ARGUMENT); // missing contract
        CHECK(rg.set_external_contract(pe, GraphQueueKind::Graphics) == SAGE2_OK);
        CHECK(rg.compile() == SAGE2_OK);
        CHECK(rg.execute(1) == SAGE2_ERROR_ARGUMENT); // missing acknowledge_external()
    }
}

void test_gpu_infrastructure_units() {
    // 1. StagingRingBuffer wrap, alignment, backpressure, serial reclamation.
    {
        StagingRingBuffer ring;
        CHECK(ring.init_logical(1024u).has_value());
        auto s1 = ring.allocate(400u, 64u, 1u);
        CHECK(s1.has_value() && s1->offset == 0u && s1->mapped != nullptr);
        auto s2 = ring.allocate(400u, 64u, 2u);
        CHECK(s2.has_value() && s2->offset == 448u); // 400 aligned up to 64 -> 448
        // Remaining bytes = 1024 - 848 = 176 -> 300B must hit backpressure!
        auto s3 = ring.allocate(300u, 64u, 3u);
        CHECK(!s3.has_value() && s3.error() == SAGE2_ERROR_CAPACITY);
        // Reclaim serial 1 (frees 0..448) -> 300B wraps cleanly to offset 0!
        CHECK(ring.reclaim(1u) == 1u);
        auto s4 = ring.allocate(300u, 64u, 3u);
        CHECK(s4.has_value() && s4->offset == 0u);
        CHECK(ring.reclaim(3u) == 2u);
        CHECK(ring.used_bytes() == 0u && ring.pending_slices() == 0u);
        // Exactly full: the cursors meet, and in-flight slices must not be handed out again.
        for (std::uint64_t i = 0; i < 4u; ++i) {
            auto fill = ring.allocate(256u, 256u, 4u + i);
            CHECK(fill.has_value() && fill->offset == i * 256u);
        }
        CHECK(!ring.allocate(256u, 256u, 8u).has_value());
        CHECK(ring.reclaim(4u) == 1u);
        auto reuse = ring.allocate(256u, 256u, 8u);
        CHECK(reuse.has_value() && reuse->offset == 0u);
        CHECK(!ring.allocate(256u, 256u, 9u).has_value()); // full again, away from the end of the buffer
        CHECK(ring.reclaim(8u) == 4u && ring.used_bytes() == 0u);
    }

    // 2. DeferredDestructionQueue serial ordering.
    {
        DeferredDestructionQueue dq;
        int destroyed = 0;
        auto cb = [](void* u) noexcept { ++(*static_cast<int*>(u)); };
        dq.retire_callback(1u, cb, &destroyed);
        dq.retire_callback(2u, cb, &destroyed);
        dq.retire_callback(3u, cb, &destroyed);
        CHECK(dq.pending_count() == 3u);
        CHECK(dq.reclaim(1u) == 1u && destroyed == 1 && dq.pending_count() == 2u);
        CHECK(dq.reclaim(1u) == 0u && destroyed == 1);
        dq.flush_all();
        CHECK(destroyed == 3 && dq.pending_count() == 0u && dq.reclaimed_total() == 3u);
    }

    // 3. PipelineCacheEnvelope integrity + UUID/corruption rejection.
    {
        PipelineCacheIdentity id{0x106Bu, 0x1234u, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}};
        const std::vector<std::uint8_t> payload{0xDE, 0xAD, 0xBE, 0xEF, 0x42, 0x99};
        auto blob = PipelineCacheEnvelope::pack(id, payload);
        auto unpacked = PipelineCacheEnvelope::validate_and_unpack(id, blob);
        CHECK(unpacked.has_value() && unpacked->size() == payload.size());
        CHECK(std::memcmp(unpacked->data(), payload.data(), payload.size()) == 0);

        // Tamper payload byte -> rejected!
        auto bad_hash = blob;
        bad_hash.back() ^= 0xFFu;
        CHECK(!PipelineCacheEnvelope::validate_and_unpack(id, bad_hash).has_value());

        // Mismatched UUID -> rejected!
        PipelineCacheIdentity other = id;
        other.uuid[0] = 99u;
        CHECK(!PipelineCacheEnvelope::validate_and_unpack(other, blob).has_value());

        // Truncated -> rejected!
        CHECK(!PipelineCacheEnvelope::validate_and_unpack(id, std::span{blob}.first(12)).has_value());
    }

    // 4. Profiler pacing percentiles + hitches + Chrome Trace JSON.
    {
        Profiler prof;
        for (int i = 1; i <= 100; ++i) {
            prof.record_frame(static_cast<float>(i) * 0.5f, static_cast<float>(i) * 0.25f);
        }
        const auto p = prof.pacing_stats();
        CHECK(p.total_frames == 100u && p.sample_count == 100u);
        CHECK(std::fabs(p.cpu_p50_ms - 25.0f) <= 1.0f);
        CHECK(std::fabs(p.cpu_p95_ms - 47.5f) <= 1.0f);
        CHECK(std::fabs(p.cpu_max_ms - 50.0f) <= 0.1f);
        CHECK(p.hitch_count_33ms == 34u); // 67..100 => 33.5..50.0 ms > 33.333 ms
        prof.record_span(TraceCategory::Gpu, "PathTrace", Profiler::now_ns(), 450000u, 1u, 0u, 0);
        const std::string trace = prof.export_chrome_trace_json();
        CHECK(trace.find("\"PathTrace\"") != std::string::npos);
        CHECK(trace.find("\"cat\":\"gpu\"") != std::string::npos);
    }
}

} // namespace

int main() {
    test_graph_two_pass_m6_culling_and_aliasing();
    test_graph_memory_changes_hands();
    test_graph_hazard_and_cycle_rejection();
    test_gpu_infrastructure_units();
    std::puts("PASS m5.render-graph (DAG RAW/WAR/WAW, M6 two-pass LOAD+Indirect, aliasing, ping-pong bind, StagingRing, DeferredDestroy, PipelineCache, Profiler)");
    return 0;
}
