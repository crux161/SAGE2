// SPDX-License-Identifier: Apache-2.0
// M5 Correlated CPU/GPU/Job/Memory Profiler & Frame-Pacing Percentile Tracker.
// Salvages legacy M31 bounded trace ring + Chrome Trace JSON export without OS/editor deps.
#pragma once

#include <sage2/sage2_telemetry_abi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace sage2::core {

enum class TraceCategory : std::uint8_t {
    Cpu = 0,
    Gpu,
    Job,
    RenderGraph,
    Memory,
    Shader,
    Fault,
};

struct TraceEvent {
    std::uint64_t timestamp_ns{0};
    std::uint64_t duration_ns{0};
    std::uint64_t frame{0};
    std::uint32_t tid{0};
    TraceCategory category{TraceCategory::Cpu};
    std::int32_t status{0};
    char name[48]{};
};

class Profiler {
public:
    static constexpr std::size_t kTraceCapacity = 4096;
    static constexpr std::size_t kPacingWindow = 240;

    Profiler() noexcept : origin_ns_{now_ns()} {}

    static std::uint64_t now_ns() noexcept {
        const auto d = std::chrono::steady_clock::now().time_since_epoch();
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(d).count());
    }

    void record_span(TraceCategory cat, const char* name, std::uint64_t start_ns,
                     std::uint64_t duration_ns, std::uint64_t frame, std::uint32_t tid = 0,
                     std::int32_t status = 0) noexcept {
        TraceEvent ev{};
        ev.timestamp_ns = start_ns >= origin_ns_ ? (start_ns - origin_ns_) : 0u;
        ev.duration_ns = duration_ns;
        ev.frame = frame;
        ev.tid = tid;
        ev.category = cat;
        ev.status = status;
        if (name) {
            std::size_t i = 0;
            for (; i + 1 < sizeof(ev.name) && name[i]; ++i) {
                const unsigned char c = static_cast<unsigned char>(name[i]);
                ev.name[i] = (c >= 32 && c < 127 && c != '"' && c != '\\') ? static_cast<char>(c) : '_';
            }
            ev.name[i] = '\0';
        }
        const std::lock_guard lock{mutex_};
        ring_[write_cursor_] = ev;
        write_cursor_ = (write_cursor_ + 1u) % kTraceCapacity;
        if (retained_ < kTraceCapacity) ++retained_;
        else ++overwritten_;
        ++recorded_;
    }

    void record_frame(float cpu_ms, float gpu_ms) noexcept {
        const std::lock_guard lock{mutex_};
        cpu_samples_[pacing_cursor_] = cpu_ms;
        gpu_samples_[pacing_cursor_] = gpu_ms;
        pacing_cursor_ = (pacing_cursor_ + 1u) % kPacingWindow;
        if (pacing_count_ < kPacingWindow) ++pacing_count_;
        ++total_frames_;
        last_cpu_ms_ = cpu_ms;
        last_gpu_ms_ = gpu_ms;
        if (cpu_ms > 33.333f || gpu_ms > 33.333f) ++hitches_33ms_;
    }

    void reset_pacing() noexcept {
        const std::lock_guard lock{mutex_};
        pacing_cursor_ = 0;
        pacing_count_ = 0;
        total_frames_ = 0;
        hitches_33ms_ = 0;
        last_cpu_ms_ = 0.0f;
        last_gpu_ms_ = 0.0f;
    }

    [[nodiscard]] Sage2FramePacingStats pacing_stats() const noexcept {
        Sage2FramePacingStats out{};
        std::array<float, kPacingWindow> cpu_sorted{};
        std::array<float, kPacingWindow> gpu_sorted{};
        std::size_t n = 0;
        {
            const std::lock_guard lock{mutex_};
            n = pacing_count_;
            out.total_frames = total_frames_;
            out.sample_count = static_cast<std::uint32_t>(n);
            out.hitch_count_33ms = hitches_33ms_;
            out.last_cpu_ms = last_cpu_ms_;
            out.last_gpu_ms = last_gpu_ms_;
            out.trace_recorded = static_cast<std::uint32_t>(std::min<std::uint64_t>(recorded_, UINT32_MAX));
            out.trace_overwritten = static_cast<std::uint32_t>(std::min<std::uint64_t>(overwritten_, UINT32_MAX));
            for (std::size_t i = 0; i < n; ++i) {
                cpu_sorted[i] = cpu_samples_[i];
                gpu_sorted[i] = gpu_samples_[i];
            }
        }
        if (n > 0) {
            std::sort(cpu_sorted.begin(), cpu_sorted.begin() + static_cast<std::ptrdiff_t>(n));
            std::sort(gpu_sorted.begin(), gpu_sorted.begin() + static_cast<std::ptrdiff_t>(n));
            auto pct = [n](const std::array<float, kPacingWindow>& a, double p) noexcept -> float {
                const std::size_t idx = std::min(n - 1, static_cast<std::size_t>(p * static_cast<double>(n - 1)));
                return a[idx];
            };
            out.cpu_p50_ms = pct(cpu_sorted, 0.50);
            out.cpu_p95_ms = pct(cpu_sorted, 0.95);
            out.cpu_p99_ms = pct(cpu_sorted, 0.99);
            out.cpu_max_ms = cpu_sorted[n - 1];
            out.gpu_p50_ms = pct(gpu_sorted, 0.50);
            out.gpu_p95_ms = pct(gpu_sorted, 0.95);
            out.gpu_p99_ms = pct(gpu_sorted, 0.99);
            out.gpu_max_ms = gpu_sorted[n - 1];
        }
        return out;
    }

    // Exports Chrome Trace Event JSON (chrome://tracing / Perfetto compatible).
    [[nodiscard]] std::string export_chrome_trace_json() const {
        std::vector<TraceEvent> snapshot;
        std::uint64_t rec = 0, ovr = 0;
        {
            const std::lock_guard lock{mutex_};
            rec = recorded_;
            ovr = overwritten_;
            snapshot.reserve(retained_);
            const std::size_t start = (retained_ < kTraceCapacity) ? 0u : write_cursor_;
            for (std::size_t i = 0; i < retained_; ++i) {
                snapshot.push_back(ring_[(start + i) % kTraceCapacity]);
            }
        }
        static constexpr const char* kCatNames[] = {"cpu", "gpu", "job", "render_graph", "memory", "shader", "fault"};
        std::string out;
        out.reserve(256 + snapshot.size() * 140);
        out += "{\"displayTimeUnit\":\"ms\",\"metadata\":{\"recorded\":";
        out += std::to_string(rec);
        out += ",\"overwritten\":";
        out += std::to_string(ovr);
        out += "},\"traceEvents\":[";
        char buf[256];
        for (std::size_t i = 0; i < snapshot.size(); ++i) {
            const auto& e = snapshot[i];
            const char* cat = kCatNames[static_cast<std::size_t>(e.category) % 7u];
            const std::uint32_t pid = (e.category == TraceCategory::Gpu) ? 2u : 1u;
            const double ts_us = static_cast<double>(e.timestamp_ns) * 1e-3;
            const double dur_us = static_cast<double>(e.duration_ns) * 1e-3;
            const int len = std::snprintf(
                buf, sizeof(buf),
                "%s{\"name\":\"%s\",\"cat\":\"%s\",\"ph\":\"X\",\"pid\":%u,\"tid\":%u,\"ts\":%.3f,\"dur\":%.3f,\"args\":{\"frame\":%llu,\"status\":%d}}",
                i ? "," : "", e.name[0] ? e.name : "span", cat, pid, e.tid, ts_us, dur_us,
                static_cast<unsigned long long>(e.frame), e.status);
            if (len > 0) out.append(buf, static_cast<std::size_t>(std::min<int>(len, static_cast<int>(sizeof(buf) - 1))));
        }
        out += "]}";
        return out;
    }

private:
    const std::uint64_t origin_ns_;
    mutable std::mutex mutex_;
    std::array<TraceEvent, kTraceCapacity> ring_{};
    std::size_t write_cursor_{0};
    std::size_t retained_{0};
    std::uint64_t recorded_{0};
    std::uint64_t overwritten_{0};

    std::array<float, kPacingWindow> cpu_samples_{};
    std::array<float, kPacingWindow> gpu_samples_{};
    std::size_t pacing_cursor_{0};
    std::size_t pacing_count_{0};
    std::uint64_t total_frames_{0};
    std::uint32_t hitches_33ms_{0};
    float last_cpu_ms_{0.0f};
    float last_gpu_ms_{0.0f};
};

} // namespace sage2::core
