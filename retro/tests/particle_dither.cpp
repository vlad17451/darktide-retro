#include "particle_dither.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

int main(int count, char **arguments)
{
    if (count == 2 && std::string_view(arguments[1]) == "--rates") {
        for (long long cell = 0; cell <= 18; ++cell)
            for (const bool large_rates : {false, true}) {
                const auto clamped = dither::clamped_cell(cell);
                const auto rate = dither::shading_rate(clamped, large_rates);
                std::cout << cell << ' ' << large_rates << ' ' << clamped << ' ' << rate << ' '
                          << dither::variant(dither::Mode::premultiplied, clamped, rate) << ' '
                          << dither::variant(dither::Mode::additive, clamped, rate) << '\n';
            }
        return 0;
    }
    if (count < 3 || count > 5)
        return 2;
    std::ifstream input(arguments[1], std::ios::binary);
    std::stringstream text;
    text << input.rdbuf();
    const std::string_view mode = arguments[2];
    const auto cell = count >= 4 ? unsigned(std::strtoul(arguments[3], nullptr, 10)) : dither::shading_block;
    const auto floor = count == 5 ? unsigned(std::strtoul(arguments[4], nullptr, 10)) : 0u;
    const auto result =
        dither::patch(text.str(), mode == "additive" ? dither::Mode::additive : dither::Mode::premultiplied, cell, floor);
    if (!result)
        return 3;
    std::cout << *result;
    return 0;
}
