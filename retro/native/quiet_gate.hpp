#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace dxc {
constexpr uint64_t quiet_after_ms = 3000, flowing_window_ms = 1000, flowing_poll_ms = 250;
constexpr unsigned flowing_presents = 4;

/// Tells when background work may run: no pipeline was created for 3 s and the game presents frames again, at least
/// four within the last second. Also keeps a frame clock that advances only between presents less than a second
/// apart, so a level load that stops presenting does not count against work started before it. Safe on any thread.
class QuietGate {
public:
    /// Marks pipeline creation activity at `now`.
    void busy(uint64_t now) { activity.store(now, std::memory_order_relaxed); }

    /// Marks a presented frame at `now`.
    void presented(uint64_t now)
    {
        const auto slot = count.fetch_add(1, std::memory_order_relaxed) % flowing_presents;
        recent[slot].store(now, std::memory_order_relaxed);
        const auto previous = last.exchange(now, std::memory_order_relaxed);
        const bool steady = previous && now >= previous && now - previous <= flowing_window_ms;
        if (steady)
            clock_ms.fetch_add(now - previous, std::memory_order_relaxed);
    }

    bool flowing(uint64_t now) const
    {
        if (count.load(std::memory_order_relaxed) < flowing_presents)
            return false;
        uint64_t oldest = UINT64_MAX;
        for (const auto &moment : recent)
            oldest = std::min(oldest, moment.load(std::memory_order_relaxed));
        return now >= oldest && now - oldest <= flowing_window_ms;
    }

    /// Returns how long to wait before work may start, or 0 when it may start now.
    uint64_t wait(uint64_t now, bool visible = false) const
    {
        const auto quiet_at = activity.load(std::memory_order_relaxed) + quiet_after_ms;
        if (!visible && now < quiet_at)
            return quiet_at - now;
        return flowing(now) ? 0 : flowing_poll_ms;
    }

    bool open(uint64_t now) const { return !wait(now); }

    /// Milliseconds of steadily presented frames so far.
    uint64_t clock() const { return clock_ms.load(std::memory_order_relaxed); }

private:
    std::atomic<uint64_t> activity{0}, last{0}, clock_ms{0}, recent[flowing_presents]{};
    std::atomic<unsigned> count{0};
};
}
