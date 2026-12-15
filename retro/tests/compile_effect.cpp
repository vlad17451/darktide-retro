#include "effect_codegen.hpp"
#include "effect_parser.hpp"
#include "effect_preprocessor.hpp"
#include <fstream>
#include <iostream>

int main(int argc, char **argv)
{
    if (argc != 5)
        return 2;

    reshadefx::preprocessor input;
    input.add_macro_definition("BUFFER_WIDTH", argv[2]);
    input.add_macro_definition("BUFFER_HEIGHT", argv[3]);
    reshadefx::parser parser;
    parser.set_codegen_hlsl(50, false, true);
    if (!input.append_file(argv[1]) || !parser.parse(input.output())) {
        std::cerr << input.errors() << parser.errors();
        return 1;
    }

    auto &module = parser.output()->module();
    if (module.techniques.size() != 1 || module.techniques[0].passes.size() != 1 || module.entry_points.size() != 2)
        return 1;

    std::ofstream output(argv[4]);
    output << parser.output()->finalize_code();
    for (const auto &entry : module.entry_points)
        std::cout << entry.first << '\n';
    return output.good() ? 0 : 1;
}
