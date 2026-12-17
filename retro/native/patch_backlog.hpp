#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace dxc {
template <typename Payload, typename Waiter>
class Backlog {
public:
    enum class Admission { queued, joined, stalled };

    struct Job {
        std::string key;
        Payload payload;
        std::vector<Waiter> waiters;
        bool visible;
    };

    explicit Backlog(uint64_t stall_after_ms) : stall_after(stall_after_ms) {}

    /// Queues `payload` under `key`, or adds `waiter` to the job already waiting or running under the same key. Refuses
    /// every request while the running job has been busy for longer than the stall limit.
    Admission admit(std::string key, Payload payload, Waiter waiter, uint64_t now, bool visible = false)
    {
        if (stalled(now))
            return Admission::stalled;
        if (active && active->key == key) {
            active->waiters.push_back(std::move(waiter));
            return Admission::joined;
        }
        for (auto job = waiting.begin(); job != waiting.end(); ++job) {
            if (job->key != key)
                continue;
            job->waiters.push_back(std::move(waiter));
            if (visible) {
                job->visible = true;
                std::rotate(waiting.begin(), job, job + 1);
            }
            return Admission::joined;
        }
        Job job{std::move(key), std::move(payload), {}, visible};
        job.waiters.push_back(std::move(waiter));
        if (visible)
            waiting.push_front(std::move(job));
        else
            waiting.push_back(std::move(job));
        return Admission::queued;
    }

    bool idle() const { return waiting.empty(); }

    bool visible_pending() const { return !waiting.empty() && waiting.front().visible; }

    /// Moves the next waiting job into the running slot and starts its stall clock.
    Job *start(uint64_t now)
    {
        if (waiting.empty() || busy)
            return nullptr;
        active = std::move(waiting.front());
        waiting.pop_front();
        busy = true;
        stall_noticed = false;
        slow_noticed = false;
        since = now;
        running_key = active->key;
        return &*active;
    }

    /// Hands over the waiters of the running job. Later requests for its key queue a new job, while the stall clock
    /// keeps running until `settle`, so completions that hang count as a stall too.
    std::vector<Waiter> finish()
    {
        if (!active)
            return {};
        auto waiters = std::move(active->waiters);
        active.reset();
        return waiters;
    }

    void settle()
    {
        active.reset();
        busy = false;
    }

    bool stalled(uint64_t now) const { return busy && now - since > stall_after; }

    /// Returns true exactly once for each running job that exceeds the stall limit.
    bool notice_stall(uint64_t now)
    {
        if (!stalled(now) || stall_noticed)
            return false;
        stall_noticed = true;
        return true;
    }

    /// Returns true exactly once for each running job busy for longer than `limit`, while it is still running.
    bool notice_slow(uint64_t now, uint64_t limit)
    {
        if (!busy || now - since <= limit || slow_noticed)
            return false;
        slow_noticed = true;
        return true;
    }

    uint64_t running_for(uint64_t now) const { return busy ? now - since : 0; }

    const std::string &stalled_key() const { return running_key; }

    unsigned pending() const { return unsigned(waiting.size()) + (busy ? 1u : 0u); }

    void clear()
    {
        waiting.clear();
        active.reset();
    }

private:
    std::deque<Job> waiting;
    std::optional<Job> active;
    std::string running_key;
    uint64_t stall_after, since = 0;
    bool busy = false, stall_noticed = false, slow_noticed = false;
};
}
