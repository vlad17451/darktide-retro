#pragma once

#include <atomic>
#include <cstdint>

namespace particles {
struct alignas(8) Pattern {
    uint16_t cell;
    uint8_t floor, grid;
    uint32_t since;
    bool operator==(const Pattern &) const = default;

    bool edited_within(uint32_t now, uint32_t window) const { return since && now - since < window; }
    bool needs_shader(unsigned rate) const { return grid || floor || cell != rate; }
};

class Control {
public:
    Pattern get() const { return wanted.load(std::memory_order_relaxed); }

    bool change(unsigned cell, unsigned floor, unsigned grid, uint32_t now)
    {
        const auto previous = get();
        if (previous.cell == cell && previous.floor == floor && previous.grid == grid)
            return false;
        const Pattern next{uint16_t(cell), uint8_t(floor), uint8_t(grid), now};
        wanted.store(next);
        awaiting.store(next);
        return true;
    }

    bool first_bind(Pattern applied)
    {
        if (!applied.since || awaiting.load(std::memory_order_relaxed) != applied || get() != applied)
            return false;
        return awaiting.compare_exchange_strong(applied, {});
    }

private:
    std::atomic<Pattern> wanted{}, awaiting{};
};

class Usage {
public:
    void mark_bound(uint64_t frame) { last_bound.store(frame, std::memory_order_relaxed); }

    bool recent(uint64_t frame) const
    {
        const auto seen = last_bound.load(std::memory_order_relaxed);
        return seen && frame <= seen + 4;
    }

    bool current(Pattern pattern) const { return requested.load(std::memory_order_relaxed) == pattern; }

    bool request(Pattern pattern) { return requested.exchange(pattern) != pattern; }

    void cancel(Pattern pattern) { requested.compare_exchange_strong(pattern, {}); }

    void forget()
    {
        last_bound.store(0);
        requested.store({});
    }

private:
    std::atomic<uint64_t> last_bound{0};
    std::atomic<Pattern> requested{};
};
}
