#include "hud_mode.hpp"
#include <cassert>

int main()
{
    using hud::Mode;
    const struct {
        const char *text;
        Mode mode;
    } accepted[] = {{"dither", Mode::dither}, {"clean", Mode::clean}, {"palette", Mode::palette},
                    {" Clean\r\n", Mode::clean}, {"PALETTE", Mode::palette}, {"\tDither ", Mode::dither}};
    for (const auto &[text, expected] : accepted) {
        Mode mode = Mode::palette;
        assert(hud::parse(text, mode));
        assert(mode == expected);
    }
    for (const auto text : {"", " ", "cleanly", "clea", "pal ette", "0", "1", "dither;", "c\xc3\xa9"}) {
        Mode mode = hud::default_mode;
        assert(!hud::parse(text, mode));
        assert(mode == hud::default_mode);
    }
    for (const auto mode : {Mode::dither, Mode::clean, Mode::palette}) {
        Mode parsed = Mode::dither;
        assert(hud::parse(hud::name(mode), parsed) && parsed == mode);
    }
    assert(hud::default_mode == Mode::dither);

    hud::Ledger ledger;
    ledger.settle(1, 0);
    ledger.settle(0, 1);
    ledger.settle(0, 0);
    ledger.settle(1, 1);
    assert(ledger.frames == 4 && ledger.mid_frame == 2 && ledger.present == 2);
    assert(ledger.unprocessed == 1 && ledger.doubled == 1);
}
