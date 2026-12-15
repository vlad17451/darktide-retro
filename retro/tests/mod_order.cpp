#include "mod_order.hpp"
#include <cassert>

int main()
{
    using namespace std::literals;
    for (const auto order : {"retro", "retro\n", "one\nretro\ntwo", "\tretro \r\n", "\xef\xbb\xbfretro\r\n", "-- retro\nretro"})
        assert(retro::listed(order));
    for (const auto order : {"", " \n", "\t-- retro\t\r\n", "retro_lod", "retros", "pre_retro", "--retro", "other\n--  retro\n", "retro other"})
        assert(!retro::listed(order));
    assert(!retro::listed("retro\n\0other"sv));
}
