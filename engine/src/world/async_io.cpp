// SPDX-License-Identifier: Apache-2.0
#include "async_io.hpp"
#include <algorithm>
#include <chrono>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace sage2::world {
std::uint64_t steady_ns() noexcept {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
const char* AsyncFile::backend_name() noexcept {
#ifdef _WIN32
    return "positional ReadFile workers";
#else
    return "pread workers";
#endif
}

Result<void> AsyncFile::open(const std::string& path, std::uint32_t threads) {
    close();
#ifdef _WIN32
    HANDLE h = CreateFileW(native_path(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    LARGE_INTEGER n{};
    if (!GetFileSizeEx(h, &n)) { CloseHandle(h); return std::unexpected(SAGE2_ERROR_NOT_FOUND); }
    file_ = reinterpret_cast<std::intptr_t>(h);
    size_ = static_cast<std::uint64_t>(n.QuadPart);
#else
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) { ::close(fd); return std::unexpected(SAGE2_ERROR_NOT_FOUND); }
    file_ = fd;
    size_ = static_cast<std::uint64_t>(st.st_size);
#endif
    stop_ = false;
    stats_ = {};
    latency_.clear();
    latency_head_ = 0;
    for (std::uint32_t i = 0; i < std::clamp(threads, 1u, 8u); ++i) threads_.emplace_back([this] { worker(); });
    return {};
}

void AsyncFile::close() noexcept {
    std::vector<Queued> dropped;
    {
        const std::lock_guard lock{mutex_};
        stop_ = true;
        dropped.swap(queue_);
    }
    wake_.notify_all();
    for (auto& t : threads_) t.join();
    threads_.clear();
    for (const auto& q : dropped)
        if (q.request.complete) q.request.complete(q.request.user, q.request.tag, SAGE2_ERROR_ENGINE);
    if (file_ != -1) {
#ifdef _WIN32
        CloseHandle(reinterpret_cast<HANDLE>(file_));
#else
        ::close(static_cast<int>(file_));
#endif
        file_ = -1;
    }
    size_ = 0;
}

Result<void> AsyncFile::read_now(std::uint64_t offset, std::span<std::byte> dst) const noexcept {
    if (file_ == -1 || offset > size_ || dst.size() > size_ - offset) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    std::size_t done = 0;
    while (done < dst.size()) {
#ifdef _WIN32
        OVERLAPPED ov{};
        ov.Offset = static_cast<DWORD>((offset + done) & 0xffffffffu);
        ov.OffsetHigh = static_cast<DWORD>((offset + done) >> 32);
        DWORD n = 0;
        if (!ReadFile(reinterpret_cast<HANDLE>(file_), dst.data() + done, static_cast<DWORD>(std::min<std::size_t>(dst.size() - done, 1u << 30)), &n, &ov) || n == 0)
            return std::unexpected(SAGE2_ERROR_ENGINE);
#else
        const ssize_t n = ::pread(static_cast<int>(file_), dst.data() + done, dst.size() - done, static_cast<off_t>(offset + done));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return std::unexpected(SAGE2_ERROR_ENGINE);
#endif
        done += static_cast<std::size_t>(n);
    }
    return {};
}

void AsyncFile::submit(const IoRequest& request) {
    {
        const std::lock_guard lock{mutex_};
        if (!stop_ && file_ != -1) {
            queue_.push_back({request, steady_ns()});
            stats_.peak_queued = std::max(stats_.peak_queued, static_cast<std::uint32_t>(queue_.size()));
            wake_.notify_one();
            return;
        }
    }
    if (request.complete) request.complete(request.user, request.tag, SAGE2_ERROR_ENGINE);
}
bool AsyncFile::set_deadline(std::uint64_t tag, std::uint64_t deadline_ns) {
    const std::lock_guard lock{mutex_};
    for (auto& q : queue_) if (q.request.tag == tag) { q.request.deadline_ns = deadline_ns; return true; }
    return false;
}
bool AsyncFile::cancel(std::uint64_t tag) {
    IoRequest r{};
    {
        const std::lock_guard lock{mutex_};
        const auto it = std::find_if(queue_.begin(), queue_.end(), [&](const Queued& q) { return q.request.tag == tag; });
        if (it == queue_.end()) return false;
        r = it->request;
        queue_.erase(it);
        ++stats_.cancelled;
    }
    if (r.complete) r.complete(r.user, r.tag, SAGE2_ERROR_ENGINE);
    return true;
}

void AsyncFile::worker() noexcept {
    for (;;) {
        Queued job{};
        {
            std::unique_lock lock{mutex_};
            wake_.wait(lock, [&] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            // Earliest deadline first; ties go to the lower file offset (Morton neighbour).
            const auto it = std::min_element(queue_.begin(), queue_.end(), [](const Queued& a, const Queued& b) {
                return a.request.deadline_ns != b.request.deadline_ns ? a.request.deadline_ns < b.request.deadline_ns
                                                                      : a.request.offset < b.request.offset;
            });
            job = *it;
            queue_.erase(it);
        }
        const auto result = read_now(job.request.offset, job.request.destination);
        const std::uint64_t now = steady_ns();
        {
            const std::lock_guard lock{mutex_};
            if (result) { ++stats_.reads; stats_.bytes += job.request.destination.size(); } else ++stats_.failed;
            if (now > job.request.deadline_ns) ++stats_.deadline_missed;
            const float ms = static_cast<float>(now - job.submitted_ns) * 1e-6f;
            if (latency_.size() < 1024u) latency_.push_back(ms);
            else { latency_[latency_head_] = ms; latency_head_ = (latency_head_ + 1u) % latency_.size(); }
        }
        if (job.request.complete) job.request.complete(job.request.user, job.request.tag, result ? SAGE2_OK : result.error());
    }
}

IoStats AsyncFile::stats() const {
    std::vector<float> sorted;
    IoStats out;
    {
        const std::lock_guard lock{mutex_};
        out = stats_;
        out.queued = static_cast<std::uint32_t>(queue_.size());
        sorted = latency_;
    }
    if (!sorted.empty()) {
        std::sort(sorted.begin(), sorted.end());
        out.p50_ms = sorted[sorted.size() / 2];
        out.p95_ms = sorted[sorted.size() * 95 / 100];
        out.max_ms = sorted.back();
    }
    return out;
}
} // namespace sage2::world
