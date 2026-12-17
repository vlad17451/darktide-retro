#include "particle_update.hpp"
#include <cassert>

int main()
{
    particles::Control control;
    assert(control.change(8, 25, 50, 0));
    const auto start = control.get();
    assert(!control.first_bind(start));
    assert(!control.change(8, 25, 50, 250));
    assert(control.get() == start);
    assert(control.change(8, 25, 0, 300));
    const auto clear = control.get();
    assert(control.change(8, 25, 100, 320));
    const auto dense = control.get();
    assert(!control.first_bind(start) && !control.first_bind(clear));
    assert(control.first_bind(dense) && !control.first_bind(dense));
    assert(control.change(8, 25, 0, 420));
    assert(control.get() != clear && !control.first_bind(clear));
    assert(control.first_bind(control.get()));
    assert(control.change(3, 25, 0, 500));
    assert(control.change(3, 0, 0, 600));
    assert(control.get().cell == 3 && control.get().floor == 0 && control.get().grid == 0);
    assert(!start.edited_within(100, 3000));
    assert(control.get().edited_within(650, 3000));
    assert(!control.get().edited_within(3600, 3000));
    const particles::Pattern near_wrap{4, 0, 100, UINT32_MAX - 99};
    assert(near_wrap.edited_within(5, 110) && !near_wrap.edited_within(5, 100));
    const particles::Pattern native{4, 0, 0, 1};
    assert(!native.needs_shader(4) && native.needs_shader(2));
    assert((particles::Pattern{4, 25, 0, 1}.needs_shader(4)));
    assert((particles::Pattern{4, 0, 50, 1}.needs_shader(4)));

    particles::Usage usage;
    assert(!usage.recent(1));
    assert(usage.request(start) && !usage.request(start));
    usage.mark_bound(10);
    assert(usage.current(start));
    assert(usage.recent(10) && usage.recent(11) && !usage.recent(200));
    usage.mark_bound(200);
    assert(!usage.current(dense) && usage.request(dense) && usage.current(dense));
    assert(!usage.current(control.get()) && usage.request(control.get()));
    assert(!usage.current(dense) && usage.current(control.get()));
    usage.cancel(dense);
    assert(usage.current(control.get()));
    usage.cancel(control.get());
    assert(usage.recent(203) && !usage.current(control.get()));
    assert(usage.request(control.get()));
    usage.forget();
    assert(!usage.current(control.get()) && !usage.recent(202));
}
