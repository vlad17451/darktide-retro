#include "quiet_gate.hpp"
#include <cassert>

int main()
{
    using dxc::flowing_poll_ms;
    dxc::QuietGate gate;
    assert(gate.wait(2000) == 1000 && !gate.open(2000));
    assert(gate.wait(10000) == flowing_poll_ms && !gate.flowing(10000) && gate.clock() == 0);

    for (uint64_t now = 10000; now <= 10050; now += 16)
        gate.presented(now);
    assert(gate.flowing(10100) && gate.open(10100) && gate.clock() == 48);

    gate.busy(10100);
    assert(gate.wait(10100) == 3000 && gate.wait(12100) == 1000 && !gate.open(13099));
    assert(gate.wait(10100, true) == 0 && !gate.open(10100));
    assert(gate.wait(12100, true) == flowing_poll_ms);
    assert(gate.wait(13100) == flowing_poll_ms);

    gate.busy(20000);
    gate.presented(27000);
    assert(gate.clock() == 48);
    assert(!gate.flowing(27000) && !gate.open(27000));
    assert(gate.wait(27000, true) == flowing_poll_ms);
    for (uint64_t now = 27016; now <= 27048; now += 16)
        gate.presented(now);
    assert(gate.flowing(27100) && gate.open(27100) && gate.clock() == 96);
    assert(!gate.flowing(28100) && gate.wait(28100) == flowing_poll_ms);

    gate.presented(28500);
    gate.presented(28600);
    gate.presented(28700);
    gate.presented(28800);
    assert(gate.flowing(29000) && gate.clock() == 96 + 300);

    gate.busy(40000);
    assert(gate.wait(39000) == 4000);
}
