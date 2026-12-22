// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class TelemetryAbi
{
    public const uint Version = 1;
    public const uint QueueGraphics = 0;
    public const uint QueueAsyncCompute = 1;
    public const uint QueueTransfer = 2;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2JobStats
{
    public uint worker_count;
    public uint max_tasks;
    public uint max_dependencies;
    public uint live_tasks;
    public uint ready_tasks;
    public uint main_tasks;
    public uint running_tasks;
    public uint peak_live_tasks;
    public ulong submitted;
    public ulong completed;
    public ulong failed;
    public ulong cancelled;
    public ulong rejected;
    public ulong steals;
    public ulong parallel_for_batches;
    public ulong parallel_for_chunks;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2GpuPassTiming
{
    public fixed byte name[48];
    public uint queue_kind;
    public uint barrier_count;
    public float gpu_ms;
    public float cpu_record_ms;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2RenderGraphStats
{
    public uint pass_count;
    public uint resource_count;
    public uint physical_slots;
    public uint dependency_count;
    public uint barrier_count;
    public uint aliased_reuses;
    public uint load_continuations;
    public uint reserved;
    public ulong logical_bytes;
    public ulong physical_bytes;
    public ulong bytes_saved;
    public ulong compile_ns;
    public ulong execute_cpu_ns;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2MemoryStats
{
    public ulong vma_usage_bytes;
    public ulong vma_budget_bytes;
    public ulong vma_block_bytes;
    public ulong vma_allocation_count;
    public ulong staging_used_bytes;
    public ulong staging_capacity_bytes;
    public ulong pipeline_cache_bytes;
    public uint deferred_pending_count;
    public uint deferred_reclaimed_total;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2FramePacingStats
{
    public ulong total_frames;
    public uint sample_count;
    public uint hitch_count_33ms;
    public float cpu_p50_ms;
    public float cpu_p95_ms;
    public float cpu_p99_ms;
    public float cpu_max_ms;
    public float gpu_p50_ms;
    public float gpu_p95_ms;
    public float gpu_p99_ms;
    public float gpu_max_ms;
    public float last_cpu_ms;
    public float last_gpu_ms;
    public uint trace_recorded;
    public uint trace_overwritten;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2QueueCaps
{
    public uint graphics_family;
    public uint compute_family;
    public uint transfer_family;
    public uint has_async_compute;
    public uint has_dedicated_transfer;
    public uint has_timestamps;
    public uint has_device_fault;
    public uint device_lost;
    public uint reserved;
    public float timestamp_period_ns;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2TelemetryApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2JobStats*, int> job_stats;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FramePacingStats*, int> frame_pacing;
    public delegate* unmanaged[Cdecl]<ulong, Sage2MemoryStats*, int> memory_stats;
    public delegate* unmanaged[Cdecl]<ulong, Sage2RenderGraphStats*, int> render_graph_stats;
    public delegate* unmanaged[Cdecl]<ulong, Sage2QueueCaps*, int> queue_caps;
    public delegate* unmanaged[Cdecl]<ulong, Sage2GpuPassTiming*, uint, uint*, int> pass_timings;
    public delegate* unmanaged[Cdecl]<ulong, byte*, uint, uint*, int> export_trace_json;
    public delegate* unmanaged[Cdecl]<ulong, byte*, uint, uint*, int> export_graph_json;
    public delegate* unmanaged[Cdecl]<ulong, int> reset_pacing;
}
