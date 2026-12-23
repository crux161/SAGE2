// SPDX-License-Identifier: Apache-2.0
// M8 asynchronous file reads behind one earliest-deadline-first scheduler.
// The implemented backend is a bounded pool of positional-read worker threads
// (POSIX pread; overlapped-offset ReadFile on Windows). It never touches the
// main thread. io_uring / IoRing backends are NOT implemented yet.
#pragma once
#include <sage2/sage2_abi.h>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace sage2::world {
template<class T> using Result = std::expected<T, Sage2Result>;

struct IoRequest {
    std::uint64_t offset{};
    std::span<std::byte> destination{};
    std::uint64_t deadline_ns{};   // steady-clock ns; earliest runs first
    std::uint64_t tag{};
    void (*complete)(void* user, std::uint64_t tag, Sage2Result result) noexcept {}; // called on an I/O thread
    void* user{};
};
struct IoStats {
    std::uint64_t reads{}, bytes{}, failed{}, cancelled{}, deadline_missed{};
    std::uint32_t queued{}, peak_queued{};
    float p50_ms{}, p95_ms{}, max_ms{}; // submit-to-complete latency, recent window
};

class AsyncFile {
public:
    AsyncFile() = default;
    ~AsyncFile() { close(); }
    AsyncFile(const AsyncFile&) = delete;
    AsyncFile& operator=(const AsyncFile&) = delete;
    [[nodiscard]] Result<void> open(const std::string& path, std::uint32_t threads = 2);
    void close() noexcept; // cancels queued work (callbacks still fire), joins threads
    [[nodiscard]] bool is_open() const noexcept { return file_ != -1; }
    [[nodiscard]] std::uint64_t size() const noexcept { return size_; }
    void submit(const IoRequest& request);
    // Re-prioritises a queued request; false once it is already being read.
    bool set_deadline(std::uint64_t tag, std::uint64_t deadline_ns);
    // Removes a queued request; its callback fires with SAGE2_ERROR_ENGINE.
    bool cancel(std::uint64_t tag);
    [[nodiscard]] IoStats stats() const;
    [[nodiscard]] Result<void> read_now(std::uint64_t offset, std::span<std::byte> destination) const noexcept;
    [[nodiscard]] static const char* backend_name() noexcept;

private:
    struct Queued { IoRequest request; std::uint64_t submitted_ns; };
    void worker() noexcept;
    std::intptr_t file_{-1};
    std::uint64_t size_{};
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::vector<Queued> queue_;
    std::vector<std::thread> threads_;
    std::vector<float> latency_;
    std::size_t latency_head_{};
    IoStats stats_{};
    bool stop_{false};
};
[[nodiscard]] std::uint64_t steady_ns() noexcept;
// ABI paths are UTF-8; Windows needs them widened (not yet run on Windows).
[[nodiscard]] inline std::filesystem::path native_path(const std::string& utf8) { return std::filesystem::path{std::u8string{utf8.begin(), utf8.end()}}; }
} // namespace sage2::world
