// SPDX-License-Identifier: Apache-2.0
// M5 C++23 Work-Stealing Job System implementation (zero exceptions, zero RTTI).
#include "jobs.hpp"
#include <algorithm>
#include <chrono>

namespace sage2::core {
namespace {

thread_local JobSystem* tls_pool = nullptr;
thread_local std::uint32_t tls_thread_index = 0;
thread_local std::int32_t tls_worker_id = -1;
thread_local std::uint32_t tls_help_depth = 0;

std::uint64_t steady_now_ns() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

} // namespace

std::uint32_t JobSystem::recommended_workers() noexcept {
    const unsigned hc = std::thread::hardware_concurrency();
    if (hc <= 1u) return 1u;
    return std::clamp(hc - 1u, 1u, 16u);
}

JobSystem::JobSystem(const JobSystemConfig& config)
    : worker_count_{std::min<std::uint32_t>(config.worker_count, 64u)},
      max_tasks_{std::clamp<std::uint32_t>(config.max_tasks ? config.max_tasks : 2048u, 16u, 1u << 20)},
      max_edges_{std::clamp<std::uint32_t>(config.max_dependencies ? config.max_dependencies : max_tasks_ * 4u, 16u, 1u << 22)},
      background_lanes_{config.background_lanes ? config.background_lanes : std::max<std::uint32_t>(1u, worker_count_ > 1u ? worker_count_ - 1u : 1u)} {
    tasks_ = std::make_unique<TaskSlot[]>(max_tasks_);
    for (std::uint32_t i = 0; i < max_tasks_; ++i) {
        tasks_[i].gen = 1u;
        tasks_[i].state = TaskState::Free;
        tasks_[i].next = (i + 1u < max_tasks_) ? (i + 1u) : kNone;
    }
    free_task_ = 0u;

    edges_.resize(max_edges_);
    for (std::uint32_t i = 0; i < max_edges_; ++i) {
        edges_[i].next = (i + 1u < max_edges_) ? (i + 1u) : kNone;
    }
    free_edge_ = 0u;

    if (worker_count_ > 0u) {
        deques_.reserve(worker_count_);
        for (std::uint32_t i = 0; i < worker_count_; ++i) {
            deques_.push_back(std::make_unique<WorkStealingDeque>());
        }
        workers_.reserve(worker_count_);
        for (std::uint32_t i = 0; i < worker_count_; ++i) {
            workers_.emplace_back([this, i] { worker_main(i); });
        }
    }
}

JobSystem::~JobSystem() {
    (void)quiesce(true);
    {
        const std::lock_guard lock{mutex_};
        stop_ = true;
        wake_all_locked();
    }
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
}

void JobSystem::q_push(IntrusiveQueue& q, std::uint32_t idx) noexcept {
    TaskSlot& t = tasks_[idx];
    t.next = kNone;
    t.prev = q.tail;
    if (q.tail != kNone) tasks_[q.tail].next = idx;
    else q.head = idx;
    q.tail = idx;
    ++q.count;
}

void JobSystem::q_unlink(IntrusiveQueue& q, std::uint32_t idx) noexcept {
    TaskSlot& t = tasks_[idx];
    if (t.prev != kNone) tasks_[t.prev].next = t.next;
    else q.head = t.next;
    if (t.next != kNone) tasks_[t.next].prev = t.prev;
    else q.tail = t.prev;
    t.prev = t.next = kNone;
    --q.count;
}

TaskHandle JobSystem::make_handle(std::uint32_t idx) const noexcept {
    return (static_cast<std::uint64_t>(tasks_[idx].gen) << 32) | static_cast<std::uint64_t>(idx + 1u);
}

std::uint32_t JobSystem::lookup_locked(TaskHandle handle) const noexcept {
    const std::uint32_t raw = static_cast<std::uint32_t>(handle & 0xFFFFFFFFu);
    if (handle == kNullTask || raw == 0u || raw > max_tasks_) return kNone;
    const std::uint32_t idx = raw - 1u;
    if (tasks_[idx].state == TaskState::Free || tasks_[idx].gen != static_cast<std::uint32_t>(handle >> 32)) {
        return kNone;
    }
    return idx;
}

void JobSystem::free_slot_locked(std::uint32_t idx) noexcept {
    TaskSlot& t = tasks_[idx];
    t.state = TaskState::Free;
    t.fn = nullptr;
    t.user_data = nullptr;
    t.name = nullptr;
    t.in_deque = false;
    t.gen = (t.gen + 1u) ? (t.gen + 1u) : 1u;
    t.next = free_task_;
    free_task_ = idx;
    --live_;
}

std::uint32_t JobSystem::ready_total_locked() const noexcept {
    std::uint32_t total = deque_queued_;
    for (const auto& q : global_ready_) total += q.count;
    return total;
}

void JobSystem::wake_one_locked() noexcept {
    if (sleepers_ > pending_wakes_ && pending_wakes_ < ready_total_locked()) {
        ++pending_wakes_;
        work_cv_.notify_one();
    }
}

void JobSystem::wake_all_locked() noexcept {
    if (sleepers_ > 0u) {
        pending_wakes_ = sleepers_;
        work_cv_.notify_all();
    }
}

void JobSystem::enqueue_locked(std::uint32_t idx, std::int32_t current_worker) noexcept {
    TaskSlot& t = tasks_[idx];
    if ((t.flags & kTaskMainThread) != 0u) {
        t.state = TaskState::Main;
        t.in_deque = false;
        q_push(main_queue_, idx);
        return;
    }
    t.state = TaskState::Ready;
    // Fast-path: push High/Normal tasks spawned by a worker onto its own Chase-Lev deque.
    if (worker_count_ > 0u && current_worker >= 0 &&
        t.priority != TaskPriority::Background &&
        deques_[static_cast<std::size_t>(current_worker)]->push_bottom(idx)) {
        t.in_deque = true;
        ++deque_queued_;
        wake_one_locked();
        return;
    }
    t.in_deque = false;
    q_push(global_ready_[static_cast<std::size_t>(t.priority)], idx);
    wake_one_locked();
}

void JobSystem::finalize_locked(std::uint32_t first_idx, Sage2Result first_result, bool ran,
                                std::int32_t current_worker) noexcept {
    std::uint32_t cancel_stack = kNone;
    std::uint32_t cur = first_idx;
    Sage2Result res = first_result;
    bool cur_ran = ran;
    for (;;) {
        TaskSlot& t = tasks_[cur];
        std::uint32_t e = t.succ_head;
        t.state = TaskState::Done;
        t.result = res;
        t.in_deque = false;
        --unfinished_;
        if (cur_ran) {
            if (res == SAGE2_OK) completed_.fetch_add(1u, std::memory_order_relaxed);
            else failed_.fetch_add(1u, std::memory_order_relaxed);
        } else {
            cancelled_.fetch_add(1u, std::memory_order_relaxed);
        }
        while (e != kNone) {
            DepEdge& edge = edges_[e];
            const std::uint32_t next_e = edge.next;
            TaskSlot& succ = tasks_[edge.task];
            if (res != SAGE2_OK && (succ.flags & kTaskAlwaysRun) == 0u) {
                succ.cancel.store(1u, std::memory_order_release);
            }
            if (--succ.pending == 0u) {
                if (succ.cancel.load(std::memory_order_acquire) != 0u) {
                    succ.next = cancel_stack;
                    cancel_stack = edge.task;
                } else {
                    enqueue_locked(edge.task, current_worker);
                }
            }
            edge.next = free_edge_;
            free_edge_ = e;
            e = next_e;
        }
        t.succ_head = t.succ_tail = kNone;
        if (t.released || (t.flags & kTaskDetached) != 0u) {
            free_slot_locked(cur);
        }
        if (cancel_stack == kNone) break;
        cur = cancel_stack;
        cancel_stack = tasks_[cur].next;
        res = kTaskCancelled;
        cur_ran = false;
    }
    done_cv_.notify_all();
}

std::uint32_t JobSystem::pop_global_ready_locked() noexcept {
    for (std::size_t pri = 0; pri < static_cast<std::size_t>(TaskPriority::Count); ++pri) {
        IntrusiveQueue& q = global_ready_[pri];
        if (q.head == kNone) continue;
        if (pri == static_cast<std::size_t>(TaskPriority::Background) &&
            running_background_ >= background_lanes_) {
            continue;
        }
        const std::uint32_t idx = q.head;
        q_unlink(q, idx);
        return idx;
    }
    return kNone;
}

std::uint32_t JobSystem::try_steal_or_pop(std::int32_t worker_id) noexcept {
    if (worker_count_ == 0u) return kNone;
    std::uint32_t idx = kNone;
    // 1. Pop own local deque LIFO (lock-free).
    if (worker_id >= 0 && deques_[static_cast<std::size_t>(worker_id)]->pop_bottom(idx)) {
        return idx;
    }
    // 2. Steal FIFO from sibling workers (lock-free).
    const std::uint32_t start = worker_id >= 0 ? static_cast<std::uint32_t>(worker_id + 1) : 0u;
    for (std::uint32_t step = 0; step < worker_count_; ++step) {
        const std::uint32_t victim = (start + step) % worker_count_;
        if (static_cast<std::int32_t>(victim) == worker_id) continue;
        if (deques_[victim]->steal_top(idx)) {
            steals_.fetch_add(1u, std::memory_order_relaxed);
            return idx;
        }
    }
    return kNone;
}

void JobSystem::execute_task_unlocked(std::uint32_t idx, std::uint32_t thread_index,
                                      std::int32_t worker_id) noexcept {
    TaskFn fn{};
    void* user{};
    TaskHandle handle{kNullTask};
    TaskPriority pri{TaskPriority::Normal};
    bool is_bg = false;
    bool cancelled_before_run = false;

    {
        const std::lock_guard lock{mutex_};
        TaskSlot& t = tasks_[idx];
        if (t.in_deque) {
            t.in_deque = false;
            if (deque_queued_ > 0u) --deque_queued_;
        }
        if (t.state != TaskState::Ready && t.state != TaskState::Main) return;
        if (t.cancel.load(std::memory_order_acquire) != 0u) {
            cancelled_before_run = true;
            finalize_locked(idx, kTaskCancelled, false, worker_id);
        } else {
            t.state = TaskState::Running;
            ++running_;
            is_bg = (t.priority == TaskPriority::Background);
            if (is_bg) ++running_background_;
            fn = t.fn;
            user = t.user_data;
            handle = make_handle(idx);
            pri = t.priority;
        }
    }

    if (cancelled_before_run) return;

    JobSystem* saved_pool = tls_pool;
    const std::uint32_t saved_idx = tls_thread_index;
    const std::int32_t saved_wid = tls_worker_id;
    tls_pool = this;
    tls_thread_index = thread_index;
    tls_worker_id = worker_id;

    TaskContext ctx{this, handle, thread_index, pri};
    const Sage2Result res = fn ? fn(ctx, user) : SAGE2_OK;

    tls_pool = saved_pool;
    tls_thread_index = saved_idx;
    tls_worker_id = saved_wid;

    const std::lock_guard lock{mutex_};
    --running_;
    if (is_bg) {
        --running_background_;
        if (global_ready_[static_cast<std::size_t>(TaskPriority::Background)].head != kNone) {
            wake_one_locked();
        }
    }
    finalize_locked(idx, res, true, worker_id);
}

void JobSystem::run_batch_chunks(ParallelBatch& batch, std::uint32_t thread_index) noexcept {
    for (;;) {
        const std::uint32_t begin = batch.next_index.fetch_add(batch.grain, std::memory_order_relaxed);
        if (begin >= batch.count) break;
        const std::uint32_t end = std::min(begin + batch.grain, batch.count);
        pf_chunks_.fetch_add(1u, std::memory_order_relaxed);
        batch.fn(begin, end, thread_index, batch.user_data);
    }
}

bool JobSystem::help_one_batch(std::uint32_t thread_index) noexcept {
    if (active_batch_count_.load(std::memory_order_acquire) == 0u) return false;
    ParallelBatch* batch = nullptr;
    {
        const std::lock_guard lock{mutex_};
        for (ParallelBatch* b = batches_head_; b != nullptr; b = b->next) {
            if (b->next_index.load(std::memory_order_relaxed) < b->count) {
                b->active_helpers.fetch_add(1u, std::memory_order_acq_rel);
                batch = b;
                break;
            }
        }
    }
    if (!batch) return false;
    run_batch_chunks(*batch, thread_index);
    if (batch->active_helpers.fetch_sub(1u, std::memory_order_acq_rel) == 1u) {
        const std::lock_guard lock{mutex_};
        done_cv_.notify_all();
    }
    return true;
}

void JobSystem::worker_main(std::uint32_t worker_id) noexcept {
    const std::uint32_t lane = worker_id + 1u;
    tls_pool = this;
    tls_thread_index = lane;
    tls_worker_id = static_cast<std::int32_t>(worker_id);

    for (;;) {
        if (help_one_batch(lane)) continue;

        const std::uint32_t stolen = try_steal_or_pop(static_cast<std::int32_t>(worker_id));
        if (stolen != kNone) {
            execute_task_unlocked(stolen, lane, static_cast<std::int32_t>(worker_id));
            continue;
        }

        std::uint32_t global_idx = kNone;
        {
            std::unique_lock lock{mutex_};
            for (;;) {
                if (active_batch_count_.load(std::memory_order_acquire) > 0u) break;
                global_idx = pop_global_ready_locked();
                if (global_idx != kNone) break;
                if (deque_queued_ > 0u) break;
                if (stop_) return;
                ++sleepers_;
                work_cv_.wait(lock);
                --sleepers_;
                if (pending_wakes_ > 0u) --pending_wakes_;
            }
        }
        if (global_idx != kNone) {
            execute_task_unlocked(global_idx, lane, static_cast<std::int32_t>(worker_id));
        }
    }
}

Result<TaskHandle> JobSystem::submit(const TaskDesc& desc) noexcept {
    if (!desc.function || static_cast<std::uint32_t>(desc.priority) >= static_cast<std::uint32_t>(TaskPriority::Count)) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    if (desc.dependencies.size() > max_edges_) {
        rejected_.fetch_add(1u, std::memory_order_relaxed);
        return std::unexpected(SAGE2_ERROR_CAPACITY);
    }

    const std::int32_t current_worker = (tls_pool == this) ? tls_worker_id : -1;
    std::uint32_t slot = kNone;
    TaskHandle handle = kNullTask;
    bool run_inline = false;

    {
        const std::lock_guard lock{mutex_};
        if (free_task_ == kNone) {
            rejected_.fetch_add(1u, std::memory_order_relaxed);
            return std::unexpected(SAGE2_ERROR_CAPACITY);
        }

        // Pre-validate dependency handles & edge availability before mutating state.
        std::uint32_t needed_edges = 0u;
        bool dep_failed = false;
        for (const TaskHandle dh : desc.dependencies) {
            if (dh == kNullTask) continue;
            const std::uint32_t di = lookup_locked(dh);
            if (di == kNone) continue; // Already released => treated as completed OK.
            if (tasks_[di].state == TaskState::Done) {
                if (tasks_[di].result != SAGE2_OK) dep_failed = true;
            } else {
                ++needed_edges;
            }
        }
        // Check available edges.
        std::uint32_t avail_edges = 0u;
        for (std::uint32_t e = free_edge_; e != kNone && avail_edges < needed_edges; e = edges_[e].next) {
            ++avail_edges;
        }
        if (avail_edges < needed_edges) {
            rejected_.fetch_add(1u, std::memory_order_relaxed);
            return std::unexpected(SAGE2_ERROR_CAPACITY);
        }

        slot = free_task_;
        free_task_ = tasks_[slot].next;
        ++live_;
        if (live_ > peak_live_) peak_live_ = live_;
        ++unfinished_;

        TaskSlot& t = tasks_[slot];
        t.fn = desc.function;
        t.user_data = desc.user_data;
        t.name = desc.name;
        t.pending = (desc.flags & kTaskHeld) ? 1u : 0u;
        t.succ_head = t.succ_tail = kNone;
        t.prev = t.next = kNone;
        t.flags = desc.flags;
        t.result = SAGE2_OK;
        t.cancel.store((dep_failed && (desc.flags & kTaskAlwaysRun) == 0u) ? 1u : 0u, std::memory_order_release);
        t.state = TaskState::Pending;
        t.priority = desc.priority;
        t.held = (desc.flags & kTaskHeld) != 0u;
        t.released = (desc.flags & kTaskDetached) != 0u;
        t.in_deque = false;

        for (const TaskHandle dh : desc.dependencies) {
            if (dh == kNullTask) continue;
            const std::uint32_t di = lookup_locked(dh);
            if (di == kNone || tasks_[di].state == TaskState::Done) continue;
            const std::uint32_t ei = free_edge_;
            free_edge_ = edges_[ei].next;
            edges_[ei].task = slot;
            edges_[ei].next = kNone;
            TaskSlot& pred = tasks_[di];
            if (pred.succ_tail != kNone) edges_[pred.succ_tail].next = ei;
            else pred.succ_head = ei;
            pred.succ_tail = ei;
            ++t.pending;
        }

        handle = ((desc.flags & kTaskDetached) != 0u) ? kNullTask : make_handle(slot);
        submitted_.fetch_add(1u, std::memory_order_relaxed);

        if (t.pending == 0u) {
            if (t.cancel.load(std::memory_order_acquire) != 0u) {
                finalize_locked(slot, kTaskCancelled, false, current_worker);
            } else {
                enqueue_locked(slot, current_worker);
                run_inline = (worker_count_ == 0u && (t.flags & kTaskMainThread) == 0u);
            }
        }
    }

    // Zero-worker deterministic inline mode: drain all ready tasks in FIFO priority order.
    if (run_inline) {
        for (;;) {
            std::uint32_t next_idx = kNone;
            {
                const std::lock_guard lock{mutex_};
                next_idx = pop_global_ready_locked();
            }
            if (next_idx == kNone) break;
            execute_task_unlocked(next_idx, 0u, -1);
        }
    }
    return handle;
}

Sage2Result JobSystem::cancel(TaskHandle handle) noexcept {
    const std::int32_t current_worker = (tls_pool == this) ? tls_worker_id : -1;
    const std::lock_guard lock{mutex_};
    const std::uint32_t idx = lookup_locked(handle);
    if (idx == kNone) return SAGE2_ERROR_NOT_FOUND;
    TaskSlot& t = tasks_[idx];
    t.cancel.store(1u, std::memory_order_release);
    if (t.state == TaskState::Ready && !t.in_deque) {
        q_unlink(global_ready_[static_cast<std::size_t>(t.priority)], idx);
        finalize_locked(idx, kTaskCancelled, false, current_worker);
    } else if (t.state == TaskState::Main) {
        q_unlink(main_queue_, idx);
        finalize_locked(idx, kTaskCancelled, false, current_worker);
    } else if (t.state == TaskState::Pending && t.held && t.pending == 1u) {
        t.held = false;
        t.pending = 0u;
        finalize_locked(idx, kTaskCancelled, false, current_worker);
    }
    return SAGE2_OK;
}

Sage2Result JobSystem::release_hold(TaskHandle handle) noexcept {
    const std::int32_t current_worker = (tls_pool == this) ? tls_worker_id : -1;
    bool run_inline = false;
    {
        const std::lock_guard lock{mutex_};
        const std::uint32_t idx = lookup_locked(handle);
        if (idx == kNone) return SAGE2_ERROR_NOT_FOUND;
        TaskSlot& t = tasks_[idx];
        if (!t.held) return SAGE2_OK;
        t.held = false;
        if (--t.pending == 0u) {
            if (t.cancel.load(std::memory_order_acquire) != 0u) {
                finalize_locked(idx, kTaskCancelled, false, current_worker);
            } else {
                enqueue_locked(idx, current_worker);
                run_inline = (worker_count_ == 0u && (t.flags & kTaskMainThread) == 0u);
            }
        }
    }
    if (run_inline) {
        for (;;) {
            std::uint32_t next_idx = kNone;
            {
                const std::lock_guard lock{mutex_};
                next_idx = pop_global_ready_locked();
            }
            if (next_idx == kNone) break;
            execute_task_unlocked(next_idx, 0u, -1);
        }
    }
    return SAGE2_OK;
}

bool JobSystem::is_cancelled(const TaskContext& ctx) const noexcept {
    const std::uint32_t raw = static_cast<std::uint32_t>(ctx.handle & 0xFFFFFFFFu);
    if (ctx.handle == kNullTask || raw == 0u || raw > max_tasks_) return false;
    return tasks_[raw - 1u].cancel.load(std::memory_order_acquire) != 0u;
}

Sage2Result JobSystem::poll(TaskHandle handle, Sage2Result* out_result) noexcept {
    const std::lock_guard lock{mutex_};
    const std::uint32_t idx = lookup_locked(handle);
    if (idx == kNone) return SAGE2_ERROR_NOT_FOUND;
    TaskSlot& t = tasks_[idx];
    if (t.state != TaskState::Done) return kTaskBusy;
    if (out_result) *out_result = t.result;
    free_slot_locked(idx);
    return SAGE2_OK;
}

Sage2Result JobSystem::release(TaskHandle handle) noexcept {
    const std::lock_guard lock{mutex_};
    const std::uint32_t idx = lookup_locked(handle);
    if (idx == kNone) return SAGE2_ERROR_NOT_FOUND;
    TaskSlot& t = tasks_[idx];
    if (t.state == TaskState::Done) free_slot_locked(idx);
    else t.released = true;
    return SAGE2_OK;
}

Sage2Result JobSystem::wait(TaskHandle handle, Sage2Result* out_result) noexcept {
    const std::uint32_t lane = (tls_pool == this) ? tls_thread_index : 0u;
    const std::int32_t wid = (tls_pool == this) ? tls_worker_id : -1;

    for (;;) {
        std::uint32_t help_idx = kNone;
        {
            std::unique_lock lock{mutex_};
            const std::uint32_t idx = lookup_locked(handle);
            if (idx == kNone) return SAGE2_ERROR_NOT_FOUND;
            TaskSlot& t = tasks_[idx];
            if (t.state == TaskState::Done) {
                if (out_result) *out_result = t.result;
                free_slot_locked(idx);
                return SAGE2_OK;
            }
            // Directly run target if it sits in global ready queue.
            if (t.state == TaskState::Ready && !t.in_deque && tls_help_depth < kMaxHelpDepth) {
                q_unlink(global_ready_[static_cast<std::size_t>(t.priority)], idx);
                help_idx = idx;
            } else if (tls_help_depth < kMaxHelpDepth) {
                help_idx = pop_global_ready_locked();
            }
            if (help_idx == kNone) {
                if (worker_count_ == 0u) {
                    return kTaskBusy; // Inline mode cannot progress held/main-thread waits.
                }
                if (deque_queued_ > 0u && tls_help_depth < kMaxHelpDepth) {
                    // Release lock below to attempt stealing from worker deques.
                } else {
                    done_cv_.wait(lock);
                    continue;
                }
            }
        }

        if (help_idx == kNone) {
            help_idx = try_steal_or_pop(wid);
            if (help_idx == kNone) {
                if (help_one_batch(lane)) continue;
                std::unique_lock lock{mutex_};
                const std::uint32_t idx = lookup_locked(handle);
                if (idx == kNone) return SAGE2_ERROR_NOT_FOUND;
                if (tasks_[idx].state == TaskState::Done) continue;
                done_cv_.wait(lock);
                continue;
            }
        }

        ++tls_help_depth;
        execute_task_unlocked(help_idx, lane, wid);
        --tls_help_depth;
    }
}

std::uint32_t JobSystem::pump_main(std::uint64_t budget_ns, std::uint32_t max_tasks) noexcept {
    const std::uint64_t start_ns = budget_ns ? steady_now_ns() : 0u;
    std::uint32_t ran = 0u;
    for (;;) {
        if (max_tasks > 0u && ran >= max_tasks) break;
        if (ran > 0u && budget_ns > 0u && (steady_now_ns() - start_ns) >= budget_ns) break;
        std::uint32_t idx = kNone;
        {
            const std::lock_guard lock{mutex_};
            if (main_queue_.head != kNone) {
                idx = main_queue_.head;
                q_unlink(main_queue_, idx);
            }
        }
        if (idx == kNone) break;
        execute_task_unlocked(idx, 0u, -1);
        ++ran;
    }
    return ran;
}

Sage2Result JobSystem::quiesce(bool cancel_unfinished) noexcept {
    const std::uint32_t lane = (tls_pool == this) ? tls_thread_index : 0u;
    const std::int32_t wid = (tls_pool == this) ? tls_worker_id : -1;

    if (cancel_unfinished) {
        const std::lock_guard lock{mutex_};
        for (std::uint32_t i = 0; i < max_tasks_; ++i) {
            TaskSlot& t = tasks_[i];
            if (t.state == TaskState::Free || t.state == TaskState::Done) continue;
            t.cancel.store(1u, std::memory_order_release);
            if (t.state == TaskState::Ready && !t.in_deque) {
                q_unlink(global_ready_[static_cast<std::size_t>(t.priority)], i);
                finalize_locked(i, kTaskCancelled, false, wid);
            } else if (t.state == TaskState::Main) {
                q_unlink(main_queue_, i);
                finalize_locked(i, kTaskCancelled, false, wid);
            } else if (t.state == TaskState::Pending && t.held && t.pending == 1u) {
                t.held = false;
                t.pending = 0u;
                finalize_locked(i, kTaskCancelled, false, wid);
            }
        }
        wake_all_locked();
    }

    for (;;) {
        if (pump_main(0, 0) > 0u) continue;
        const std::uint32_t stolen = try_steal_or_pop(wid);
        if (stolen != kNone) {
            execute_task_unlocked(stolen, lane, wid);
            continue;
        }
        std::uint32_t ready_idx = kNone;
        {
            std::unique_lock lock{mutex_};
            if (unfinished_ == 0u) return SAGE2_OK;
            ready_idx = pop_global_ready_locked();
            if (ready_idx == kNone) {
                if (worker_count_ == 0u && main_queue_.head == kNone) return kTaskBusy;
                if (deque_queued_ == 0u) {
                    done_cv_.wait(lock);
                    continue;
                }
            }
        }
        if (ready_idx != kNone) {
            execute_task_unlocked(ready_idx, lane, wid);
        }
    }
}

Sage2Result JobSystem::parallel_for(std::uint32_t item_count, std::uint32_t grain_size,
                                    ParallelForFn fn, void* user_data) noexcept {
    if (!fn) return SAGE2_ERROR_ARGUMENT;
    if (item_count == 0u) return SAGE2_OK;
    const std::uint32_t grain = grain_size ? grain_size : 1u;
    pf_batches_.fetch_add(1u, std::memory_order_relaxed);

    const std::uint32_t lane = (tls_pool == this) ? tls_thread_index : 0u;
    if (worker_count_ == 0u || item_count <= grain) {
        pf_chunks_.fetch_add(1u, std::memory_order_relaxed);
        fn(0u, item_count, lane, user_data);
        return SAGE2_OK;
    }

    ParallelBatch batch{};
    batch.fn = fn;
    batch.user_data = user_data;
    batch.count = item_count;
    batch.grain = grain;
    batch.active_helpers.store(1u, std::memory_order_relaxed);

    {
        const std::lock_guard lock{mutex_};
        batch.next = batches_head_;
        batches_head_ = &batch;
        active_batch_count_.fetch_add(1u, std::memory_order_release);
        wake_all_locked();
    }

    // Calling thread participates directly via lock-free chunk claiming.
    run_batch_chunks(batch, lane);

    {
        std::unique_lock lock{mutex_};
        // Unlink from head list so no new helpers join.
        ParallelBatch** cur = &batches_head_;
        while (*cur != nullptr) {
            if (*cur == &batch) {
                *cur = batch.next;
                break;
            }
            cur = &(*cur)->next;
        }
        active_batch_count_.fetch_sub(1u, std::memory_order_release);
        batch.active_helpers.fetch_sub(1u, std::memory_order_acq_rel);
        while (batch.active_helpers.load(std::memory_order_acquire) > 0u) {
            done_cv_.wait(lock);
        }
    }
    return SAGE2_OK;
}

Sage2JobStats JobSystem::stats() const noexcept {
    Sage2JobStats out{};
    {
        const std::lock_guard lock{mutex_};
        out.worker_count = worker_count_;
        out.max_tasks = max_tasks_;
        out.max_dependencies = max_edges_;
        out.live_tasks = live_;
        out.ready_tasks = ready_total_locked();
        out.main_tasks = main_queue_.count;
        out.running_tasks = running_;
        out.peak_live_tasks = peak_live_;
    }
    out.submitted = submitted_.load(std::memory_order_relaxed);
    out.completed = completed_.load(std::memory_order_relaxed);
    out.failed = failed_.load(std::memory_order_relaxed);
    out.cancelled = cancelled_.load(std::memory_order_relaxed);
    out.rejected = rejected_.load(std::memory_order_relaxed);
    out.steals = steals_.load(std::memory_order_relaxed);
    out.parallel_for_batches = pf_batches_.load(std::memory_order_relaxed);
    out.parallel_for_chunks = pf_chunks_.load(std::memory_order_relaxed);
    return out;
}

} // namespace sage2::core
