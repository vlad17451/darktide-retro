#include "facet_patch.hpp"
#include <fstream>
#include <iostream>
#include <sstream>

int main(int count, char **arguments)
{
    const bool overlay = count == 3 && std::string_view(arguments[2]) == "overlay";
    if (count != 2 && !overlay)
        return 2;
    std::ifstream input(arguments[1], std::ios::binary);
    std::stringstream text;
    text << input.rdbuf();
    const auto result = facet::patch(text.str(), "-1.000000e+00", overlay ? facet::Pass::overlay : facet::Pass::gbuffer);
    if (!result)
        return 3;
    std::cout << *result;
    return 0;
}
