// SPDX-License-Identifier: Apache-2.0
// M5 C++23 Work-Stealing Job System (zero exceptions, zero RTTI, editor-agnostic).
// Salvages v1 M32 bounded task/dependency/cancellation/main-thread/wait-helping contracts
// and upgrades scheduling with per-worker Chase-Lev lock-free work-stealing deques.
#pragma once

#include <sage2/sage2_abi.h>
#include <sage2/sage2_telemetry_abi.h>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace sage2::core {

template<class T>
using Result = std::expected<T, Sage2Result>;

// Additional engine-internal task result codes (non-zero, distinct from core ABI errors).
inline constexpr Sage2Result kTaskBusy      = 1001;
inline constexpr Sage2Result kTaskCancelled = 1002;

using TaskHandle = std::uint64_t;
inline constexpr TaskHandle kNullTask = 0;

enum class TaskPriority : std::uint8_t {
    High = 0,
    Normal = 1,
    Low = 2,
    Background = 3,
    Count = 4,
};

enum TaskFlags : std::uint32_t {
    kTaskNone       = 0u,
    kTaskHeld       = 1u << 0, // Waits for release_hold()
    kTaskMainThread = 1u << 1, // Executes only inside pump_main()
    kTaskAlwaysRun  = 1u << 2, // Runs even if a dependency failed or was cancelled
    kTaskDetached   = 1u << 3, // No handle kept; slot recycled immediately on completion
};

class JobSystem;

struct TaskContext {
    JobSystem* pool{};
    TaskHandle handle{kNullTask};
    std::uint32_t thread_index{0}; // 0 = external/main thread, 1..workers = worker lane
    TaskPriority priority{TaskPriority::Normal};
};

using TaskFn = Sage2Result (*)(const TaskContext& ctx, void* user_data) noexcept;
using ParallelForFn = void (*)(std::uint32_t begin, std::uint32_t end,
                               std::uint32_t thread_index, void* user_data) noexcept;

struct TaskDesc {
    TaskPriority priority{TaskPriority::Normal};
    std::uint32_t flags{kTaskNone};
    std::span<const TaskHandle> dependencies{};
    TaskFn function{};
    void* user_data{};
    const char* name{};
};

struct JobSystemConfig {
    std::uint32_t worker_count{0};       // 0 = deterministic inline execution
    std::uint32_t max_tasks{2048};
    std::uint32_t max_dependencies{8192};
    std::uint32_t background_lanes{0};   // 0 = max(1, worker_count - 1)
};

// Bounded power-of-2 Chase-Lev lock-free work-stealing deque (Lê et al. 2013).
// Uses atomic buffer slots + seq_cst index fencing for ARM64 & TSan safety.
class WorkStealingDeque {
public:
    static constexpr std::size_t kCapacity = 1024;
    static constexpr std::size_t kMask = kCapacity - 1;

    WorkStealingDeque() noexcept {
        for (auto& slot : buffer_) slot.store(0u, std::memory_order_relaxed);
    }
    WorkStealingDeque(const WorkStealingDeque&) = delete;
    WorkStealingDeque& operator=(const WorkStealingDeque&) = delete;

    // Owner thread only. Returns false if full (caller falls back to global queue).
    [[nodiscard]] bool push_bottom(std::uint32_t value) noexcept {
        const std::int64_t b = bottom_.load(std::memory_order_relaxed);
        const std::int64_t t = top_.load(std::memory_order_acquire);
        if (b - t >= static_cast<std::int64_t>(kCapacity)) return false;
        buffer_[static_cast<std::size_t>(b) & kMask].store(value, std::memory_order_release);
        bottom_.store(b + 1, std::memory_order_seq_cst);
        return true;
    }

    // Owner thread only (LIFO for cache locality).
    [[nodiscard]] bool pop_bottom(std::uint32_t& out) noexcept {
        const std::int64_t b = bottom_.load(std::memory_order_relaxed) - 1;
        bottom_.store(b, std::memory_order_seq_cst);
        std::int64_t t = top_.load(std::memory_order_seq_cst);
        if (t <= b) {
            const std::uint32_t val =
                buffer_[static_cast<std::size_t>(b) & kMask].load(std::memory_order_acquire);
            if (t == b) {
                if (!top_.compare_exchange_strong(t, t + 1, std::memory_order_seq_cst,
                                                  std::memory_order_relaxed)) {
                    bottom_.store(b + 1, std::memory_order_relaxed);
                    return false;
                }
                bottom_.store(b + 1, std::memory_order_relaxed);
            }
            out = val;
            return true;
        }
        bottom_.store(b + 1, std::memory_order_relaxed);
        return false;
    }

    // Any thief thread (FIFO for coarse work).
    [[nodiscard]] bool steal_top(std::uint32_t& out) noexcept {
        std::int64_t t = top_.load(std::memory_order_seq_cst);
        const std::int64_t b = bottom_.load(std::memory_order_seq_cst);
        if (t < b) {
            const std::uint32_t val =
                buffer_[static_cast<std::size_t>(t) & kMask].load(std::memory_order_acquire);
            if (top_.compare_exchange_strong(t, t + 1, std::memory_order_seq_cst,
                                              std::memory_order_relaxed)) {
                out = val;
                return true;
            }
        }
        return false;
    }

private:
    alignas(64) std::atomic<std::int64_t> top_{0};
    alignas(64) std::atomic<std::int64_t> bottom_{0};
    alignas(64) std::array<std::atomic<std::uint32_t>, kCapacity> buffer_{};
};

class JobSystem {
public:
    static std::uint32_t recommended_workers() noexcept;

    explicit JobSystem(const JobSystemConfig& config = {});
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    [[nodiscard]] std::uint32_t worker_count() const noexcept { return worker_count_; }

    // Preallocated zero-allocation submission. Returns SAGE2_ERROR_CAPACITY when full.
    [[nodiscard]] Result<TaskHandle> submit(const TaskDesc& desc) noexcept;
    [[nodiscard]] Sage2Result cancel(TaskHandle handle) noexcept;
    [[nodiscard]] Sage2Result release_hold(TaskHandle handle) noexcept;
    [[nodiscard]] bool is_cancelled(const TaskContext& ctx) const noexcept;

    // Poll returns kTaskBusy while running; SAGE2_OK once complete (releasing handle).
    [[nodiscard]] Sage2Result poll(TaskHandle handle, Sage2Result* out_result = nullptr) noexcept;
    // Deadlock-free wait: helps execute ready work up to kMaxHelpDepth while waiting.
    [[nodiscard]] Sage2Result wait(TaskHandle handle, Sage2Result* out_result = nullptr) noexcept;
    [[nodiscard]] Sage2Result release(TaskHandle handle) noexcept;

    // Runs queued kTaskMainThread tasks FIFO until empty, max_tasks reached, or budget_ns elapsed.
    [[nodiscard]] std::uint32_t pump_main(std::uint64_t budget_ns = 0, std::uint32_t max_tasks = 0) noexcept;

    // Drains all queued/running work; cancel_unfinished=true cancels pending tasks first.
    [[nodiscard]] Sage2Result quiesce(bool cancel_unfinished = false) noexcept;

    // Lock-free dynamic-chunk parallel_for. Multiple concurrent batches supported.
    [[nodiscard]] Sage2Result parallel_for(std::uint32_t item_count, std::uint32_t grain_size,
                                           ParallelForFn fn, void* user_data) noexcept;

    [[nodiscard]] Sage2JobStats stats() const noexcept;

private:
    static constexpr std::uint32_t kNone = UINT32_MAX;
    static constexpr std::uint32_t kMaxHelpDepth = 32;

    enum class TaskState : std::uint8_t {
        Free = 0,
        Pending,
        Ready,
        Main,
        Running,
        Done,
    };

    struct TaskSlot {
        TaskFn fn{};
        void* user_data{};
        const char* name{};
        std::uint32_t gen{1};
        std::uint32_t pending{0};
        std::uint32_t succ_head{kNone};
        std::uint32_t succ_tail{kNone};
        std::uint32_t prev{kNone};
        std::uint32_t next{kNone};
        std::uint32_t flags{0};
        Sage2Result result{SAGE2_OK};
        std::atomic<std::uint8_t> cancel{0};
        TaskState state{TaskState::Free};
        TaskPriority priority{TaskPriority::Normal};
        bool held{false};
        bool released{false};
        bool in_deque{false};
    };

    struct DepEdge {
        std::uint32_t task{kNone};
        std::uint32_t next{kNone};
    };

    struct IntrusiveQueue {
        std::uint32_t head{kNone};
        std::uint32_t tail{kNone};
        std::uint32_t count{0};
    };

    struct ParallelBatch {
        ParallelForFn fn{};
        void* user_data{};
        std::uint32_t count{0};
        std::uint32_t grain{1};
        std::atomic<std::uint32_t> next_index{0};
        std::atomic<std::uint32_t> active_helpers{0};
        std::atomic<bool> finished{false};
        ParallelBatch* next{nullptr};
    };

    void worker_main(std::uint32_t worker_id) noexcept;
    void q_push(IntrusiveQueue& q, std::uint32_t idx) noexcept;
    void q_unlink(IntrusiveQueue& q, std::uint32_t idx) noexcept;
    [[nodiscard]] TaskHandle make_handle(std::uint32_t idx) const noexcept;
    [[nodiscard]] std::uint32_t lookup_locked(TaskHandle handle) const noexcept;
    void free_slot_locked(std::uint32_t idx) noexcept;
    void enqueue_locked(std::uint32_t idx, std::int32_t current_worker) noexcept;
    void finalize_locked(std::uint32_t first_idx, Sage2Result first_result, bool ran,
                         std::int32_t current_worker) noexcept;
    [[nodiscard]] std::uint32_t pop_global_ready_locked() noexcept;
    [[nodiscard]] std::uint32_t try_steal_or_pop(std::int32_t worker_id) noexcept;
    void execute_task_unlocked(std::uint32_t idx, std::uint32_t thread_index,
                               std::int32_t worker_id) noexcept;
    bool help_one_batch(std::uint32_t thread_index) noexcept;
    void run_batch_chunks(ParallelBatch& batch, std::uint32_t thread_index) noexcept;
    void wake_one_locked() noexcept;
    void wake_all_locked() noexcept;
    [[nodiscard]] std::uint32_t ready_total_locked() const noexcept;

    std::uint32_t worker_count_{0};
    std::uint32_t max_tasks_{2048};
    std::uint32_t max_edges_{8192};
    std::uint32_t background_lanes_{1};

    mutable std::mutex mutex_;
    std::condition_variable work_cv_;
    std::condition_variable done_cv_;

    std::unique_ptr<TaskSlot[]> tasks_;
    std::vector<DepEdge> edges_;
    std::uint32_t free_task_{kNone};
    std::uint32_t free_edge_{kNone};
    std::uint32_t live_{0};
    std::uint32_t peak_live_{0};
    std::uint32_t unfinished_{0};
    std::uint32_t running_{0};
    std::uint32_t running_background_{0};
    std::uint32_t sleepers_{0};
    std::uint32_t pending_wakes_{0};
    std::uint32_t deque_queued_{0};
    bool stop_{false};

    std::array<IntrusiveQueue, static_cast<std::size_t>(TaskPriority::Count)> global_ready_{};
    IntrusiveQueue main_queue_{};

    // Concurrent parallel_for batch list (guarded by mutex_ for link/unlink; atomic chunk cursor).
    ParallelBatch* batches_head_{nullptr};
    std::atomic<std::uint32_t> active_batch_count_{0};

    // Per-worker Chase-Lev work-stealing deques.
    std::vector<std::unique_ptr<WorkStealingDeque>> deques_;
    std::vector<std::thread> workers_;

    // Telemetry counters.
    std::atomic<std::uint64_t> submitted_{0};
    std::atomic<std::uint64_t> completed_{0};
    std::atomic<std::uint64_t> failed_{0};
    std::atomic<std::uint64_t> cancelled_{0};
    std::atomic<std::uint64_t> rejected_{0};
    std::atomic<std::uint64_t> steals_{0};
    std::atomic<std::uint64_t> pf_batches_{0};
    std::atomic<std::uint64_t> pf_chunks_{0};
};

} // namespace sage2::core
