#pragma once

#include <cstdint>
#include <limits>

namespace komapaint::input {
// MotionEvent eventTime and Android's C++ steady_clock both use uptime
// (CLOCK_MONOTONIC), excluding suspend. Do not anchor to delivery time: the
// first frame in a batched MotionEvent can legitimately be old by >50 ms.
// Zero and overflow are invalid and must be handled by the caller.
constexpr std::uint64_t androidUptimeMillisecondsToNs(std::uint64_t milliseconds) noexcept
{
    constexpr std::uint64_t nanosPerMillisecond = 1'000'000;
    if (!milliseconds || milliseconds > std::numeric_limits<std::uint64_t>::max() / nanosPerMillisecond)
        return 0;
    return milliseconds * nanosPerMillisecond;
}
} // namespace komapaint::input
