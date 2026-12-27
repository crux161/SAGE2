// SPDX-License-Identifier: Apache-2.0
#include "check.h"
#include "../runtime/common/fixed_step.hpp"
#include <initializer_list>

using sage2::runtime::FixedStep;
using namespace std::chrono_literals;

int main() {
    const FixedStep::Clock::time_point start{1h};

    // Ten seconds are 600 ticks at any frame rate, plus the immediate first one.
    for (const std::int64_t fps : {24, 30, 60, 75, 144, 240, 1000}) {
        FixedStep step;
        int ticks = step.advance(start);
        CHECK(ticks == 1);
        for (std::int64_t frame = 1; frame <= fps * 10; ++frame)
            ticks += step.advance(start + std::chrono::nanoseconds{(frame * 1'000'000'000 + fps - 1) / fps});
        CHECK(ticks == 601);
    }

    // Uneven frames add up to the same count.
    {
        FixedStep step;
        auto now = start;
        int ticks = step.advance(now);
        for (int i = 0; i < 1000; ++i) {
            now += (i % 3 == 0) ? 3ms : (i % 3 == 1) ? 41ms : 16ms;
            ticks += step.advance(now);
        }
        const auto expected = (now - start) / 1ns * 60 / 1'000'000'000 + 1;
        CHECK(ticks == expected);
    }

    // A stall is cut short and leaves no debt behind.
    {
        FixedStep step;
        (void)step.advance(start);
        CHECK(step.advance(start + 5s) == FixedStep::max_ticks);
        CHECK(step.advance(start + 5s + 10ms) == 0);
        CHECK(step.advance(start + 5s + 17ms) == 1);
    }

    // Time that stands still or runs backwards runs no tick.
    {
        FixedStep step;
        (void)step.advance(start);
        CHECK(step.advance(start) == 0);
        CHECK(step.advance(start - 1s) == 0);
    }

    // A pause does not count once the clock is restarted.
    {
        FixedStep step;
        (void)step.advance(start);
        step.restart();
        CHECK(step.advance(start + 1h) == 1);
        CHECK(step.advance(start + 1h + 10ms) == 0);
    }
    return 0;
}
