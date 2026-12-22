/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_TELEMETRY_ABI_H
#define SAGE2_TELEMETRY_ABI_H
#include "sage2_abi.h"

#ifdef __cplusplus
extern "C" {
#  define SAGE2_TEL_STATIC_ASSERT static_assert
#  define SAGE2_TEL_NOEXCEPT noexcept
#else
#  define SAGE2_TEL_STATIC_ASSERT _Static_assert
#  define SAGE2_TEL_NOEXCEPT
#endif

#define SAGE2_TELEMETRY_ABI_VERSION UINT32_C(1)

#define SAGE2_QUEUE_KIND_GRAPHICS      UINT32_C(0)
#define SAGE2_QUEUE_KIND_ASYNC_COMPUTE UINT32_C(1)
#define SAGE2_QUEUE_KIND_TRANSFER      UINT32_C(2)

/* M5 work-stealing job system telemetry (salvaged/upgraded from legacy M32). */
typedef struct Sage2JobStats {
    uint32_t worker_count;
    uint32_t max_tasks;
    uint32_t max_dependencies;
    uint32_t live_tasks;
    uint32_t ready_tasks;
    uint32_t main_tasks;
    uint32_t running_tasks;
    uint32_t peak_live_tasks;
    uint64_t submitted;
    uint64_t completed;
    uint64_t failed;
    uint64_t cancelled;
    uint64_t rejected;
    uint64_t steals;
    uint64_t parallel_for_batches;
    uint64_t parallel_for_chunks;
} Sage2JobStats;

/* Per-pass Vulkan hardware timestamp & CPU record duration. */
typedef struct Sage2GpuPassTiming {
    char name[48];
    uint32_t queue_kind;
    uint32_t barrier_count;
    float gpu_ms;
    float cpu_record_ms;
} Sage2GpuPassTiming;

/* M5 Render Graph structural & aliasing statistics (salvaged/upgraded from legacy M33). */
typedef struct Sage2RenderGraphStats {
    uint32_t pass_count;
    uint32_t resource_count;
    uint32_t physical_slots;
    uint32_t dependency_count;
    uint32_t barrier_count;
    uint32_t aliased_reuses;
    uint32_t load_continuations;
    uint32_t reserved;
    uint64_t logical_bytes;
    uint64_t physical_bytes;
    uint64_t bytes_saved;
    uint64_t compile_ns;
    uint64_t execute_cpu_ns;
} Sage2RenderGraphStats;

/* VMA heap residency, staging ring, pipeline cache & deferred destruction stats. */
typedef struct Sage2MemoryStats {
    uint64_t vma_usage_bytes;
    uint64_t vma_budget_bytes;
    uint64_t vma_block_bytes;
    uint64_t vma_allocation_count;
    uint64_t staging_used_bytes;
    uint64_t staging_capacity_bytes;
    uint64_t pipeline_cache_bytes;
    uint32_t deferred_pending_count;
    uint32_t deferred_reclaimed_total;
} Sage2MemoryStats;

/* Rolling frame-pacing percentiles & profiler ring counters. */
typedef struct Sage2FramePacingStats {
    uint64_t total_frames;
    uint32_t sample_count;
    uint32_t hitch_count_33ms;
    float cpu_p50_ms;
    float cpu_p95_ms;
    float cpu_p99_ms;
    float cpu_max_ms;
    float gpu_p50_ms;
    float gpu_p95_ms;
    float gpu_p99_ms;
    float gpu_max_ms;
    float last_cpu_ms;
    float last_gpu_ms;
    uint32_t trace_recorded;
    uint32_t trace_overwritten;
} Sage2FramePacingStats;

/* Hardware Vulkan queue-family, timestamp, and VK_EXT_device_fault capabilities. */
typedef struct Sage2QueueCaps {
    uint32_t graphics_family;
    uint32_t compute_family;
    uint32_t transfer_family;
    uint32_t has_async_compute;
    uint32_t has_dedicated_transfer;
    uint32_t has_timestamps;
    uint32_t has_device_fault;
    uint32_t device_lost;
    uint32_t reserved;
    float timestamp_period_ns;
} Sage2QueueCaps;

typedef struct Sage2TelemetryApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *job_stats)(Sage2Engine, Sage2JobStats* out_stats);
    Sage2Result (SAGE2_CDECL *frame_pacing)(Sage2Engine, Sage2FramePacingStats* out_stats);
    Sage2Result (SAGE2_CDECL *memory_stats)(Sage2Engine, Sage2MemoryStats* out_stats);
    Sage2Result (SAGE2_CDECL *render_graph_stats)(Sage2Engine, Sage2RenderGraphStats* out_stats);
    Sage2Result (SAGE2_CDECL *queue_caps)(Sage2Engine, Sage2QueueCaps* out_caps);
    Sage2Result (SAGE2_CDECL *pass_timings)(Sage2Engine, Sage2GpuPassTiming* out_passes,
                                            uint32_t capacity, uint32_t* out_required);
    Sage2Result (SAGE2_CDECL *export_trace_json)(Sage2Engine, char* out_buf,
                                                 uint32_t capacity, uint32_t* out_required);
    Sage2Result (SAGE2_CDECL *export_graph_json)(Sage2Engine, char* out_buf,
                                                 uint32_t capacity, uint32_t* out_required);
    Sage2Result (SAGE2_CDECL *reset_pacing)(Sage2Engine);
} Sage2TelemetryApi;

SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_telemetry_api(
    uint32_t abi_version, uint32_t struct_size, Sage2TelemetryApi* out_api) SAGE2_TEL_NOEXCEPT;

SAGE2_TEL_STATIC_ASSERT(sizeof(Sage2JobStats) == 96, "Sage2JobStats size");
SAGE2_TEL_STATIC_ASSERT(sizeof(Sage2GpuPassTiming) == 64, "Sage2GpuPassTiming size");
SAGE2_TEL_STATIC_ASSERT(sizeof(Sage2RenderGraphStats) == 72, "Sage2RenderGraphStats size");
SAGE2_TEL_STATIC_ASSERT(sizeof(Sage2MemoryStats) == 64, "Sage2MemoryStats size");
SAGE2_TEL_STATIC_ASSERT(sizeof(Sage2FramePacingStats) == 64, "Sage2FramePacingStats size");
SAGE2_TEL_STATIC_ASSERT(sizeof(Sage2QueueCaps) == 40, "Sage2QueueCaps size");
SAGE2_TEL_STATIC_ASSERT(sizeof(Sage2TelemetryApi) == 80, "Sage2TelemetryApi size");

#undef SAGE2_TEL_STATIC_ASSERT
#undef SAGE2_TEL_NOEXCEPT
#ifdef __cplusplus
}
#endif
#endif
