#include "patch_backlog.hpp"
#include <cassert>
#include <string>

int main()
{
    using Queue = dxc::Backlog<std::string, int>;
    using Admission = Queue::Admission;
    Queue queue(30000);
    assert(queue.idle() && queue.pending() == 0 && !queue.start(0));
    assert(queue.admit("a", "code a", 1, 0) == Admission::queued);
    assert(queue.admit("b", "code b", 2, 0) == Admission::queued);
    assert(queue.admit("a", "ignored", 3, 0) == Admission::joined);
    assert(queue.pending() == 2);

    auto *first = queue.start(10);
    assert(first && first->key == "a" && first->payload == "code a" && (first->waiters == std::vector<int>{1, 3}));
    assert(!queue.start(10));
    assert(queue.pending() == 2);
    assert(queue.admit("a", "ignored", 4, 20) == Admission::joined);
    const auto waiters = queue.finish();
    assert((waiters == std::vector<int>{1, 3, 4}));
    assert(queue.admit("a", "code a again", 5, 30) == Admission::queued);
    assert(queue.pending() == 3);
    queue.settle();
    assert(queue.pending() == 2);

    auto *second = queue.start(100);
    assert(second && second->key == "b");
    assert(!queue.notice_slow(2100, 2000) && queue.notice_slow(2101, 2000) && !queue.notice_slow(5000, 2000));
    assert(queue.running_for(5000) == 4900);
    assert(!queue.stalled(30100) && !queue.notice_stall(30100));
    assert(queue.admit("c", "code c", 6, 30100) == Admission::queued);
    assert(queue.stalled(30101));
    assert(queue.admit("d", "code d", 7, 30101) == Admission::stalled);
    assert(queue.admit("a", "code a", 8, 30101) == Admission::stalled);
    assert(queue.notice_stall(30200) && !queue.notice_stall(40000));
    assert(queue.stalled_key() == "b");
    queue.finish();
    assert(queue.stalled(40000) && queue.stalled_key() == "b");
    queue.settle();
    assert(!queue.stalled(90000));
    assert(queue.admit("d", "code d", 9, 90000) == Admission::queued);

    auto *third = queue.start(90000);
    assert(third && third->key == "a" && (third->waiters == std::vector<int>{5}));
    queue.finish();
    queue.settle();
    auto *fourth = queue.start(90001);
    assert(fourth && fourth->key == "c" && queue.notice_slow(92002, 2000));
    assert(queue.notice_stall(200000) && queue.stalled_key() == "c");
    queue.clear();
    assert(queue.idle() && queue.finish().empty());
    queue.settle();
    assert(queue.pending() == 0 && !queue.stalled(300000) && !queue.notice_slow(300000, 2000) && !queue.running_for(300000));

    for (int i = 0; i < 509; ++i)
        queue.admit(std::to_string(i), "cold", i, 1);
    assert(!queue.visible_pending());
    assert(queue.admit("508", "same", 509, 2, true) == Admission::joined);
    assert(queue.admit("new", "visible", 510, 3, true) == Admission::queued);
    assert(queue.visible_pending() && queue.pending() == 510);
    assert(queue.start(4)->key == "new");
    assert((queue.finish() == std::vector<int>{510}));
    queue.settle();
    assert(queue.visible_pending() && queue.start(5)->key == "508");
    assert(queue.admit("508", "same", 511, 6, true) == Admission::joined);
    assert((queue.finish() == std::vector<int>{508, 509, 511}));
    queue.settle();
    assert(!queue.visible_pending() && queue.pending() == 508);
    assert(queue.start(7)->key == "0");
}
