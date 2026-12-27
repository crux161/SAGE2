// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <chrono>
#include <cstdint>

namespace sage2::runtime {

// Turns real time into whole 1/60 s game ticks, so that Play runs at the same speed
// however often the host draws. The remainder is kept in integers and never drifts.
class FixedStep {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::int64_t rate = 60;
    static constexpr float dt = 1.0f / static_cast<float>(rate);
    // After a stall the game catches up by at most a quarter of a second and drops the rest.
    static constexpr int max_ticks = 15;

    // Call when Play starts, resumes or reloads: time before this moment does not count.
    void restart() noexcept { started_ = false; }

    // Ticks to run now. The first call after a restart always runs one.
    int advance(Clock::time_point now) noexcept {
        if (!started_) {
            started_ = true;
            last_ = now;
            owed_ = 0;
            return 1;
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - last_).count();
        last_ = now;
        if (elapsed <= 0) return 0;
        if (elapsed >= max_ticks * second / rate) { owed_ = 0; return max_ticks; }
        owed_ += elapsed * rate;
        const auto ticks = owed_ / second;
        if (ticks > max_ticks) { owed_ = 0; return max_ticks; }
        owed_ -= ticks * second;
        return static_cast<int>(ticks);
    }

private:
    static constexpr std::int64_t second = 1'000'000'000;
    Clock::time_point last_{};
    std::int64_t owed_{}; // nanoseconds times rate, always below one tick between calls
    bool started_{};
};

} // namespace sage2::runtime
