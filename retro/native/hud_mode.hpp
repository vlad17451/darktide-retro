#pragma once

#include <cstdint>
#include <string_view>

namespace hud {
enum class Mode : uint8_t { dither, clean, palette };

constexpr Mode default_mode = Mode::dither;
constexpr std::string_view names[] = {"dither", "clean", "palette"};

inline std::string_view name(Mode mode)
{
    return names[static_cast<unsigned>(mode)];
}

inline bool parse(std::string_view text, Mode &mode)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == text.npos)
        return false;
    text = text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    for (unsigned i = 0; i < std::size(names); ++i) {
        const auto &candidate = names[i];
        const bool same = text.size() == candidate.size() && [&] {
            for (size_t c = 0; c < text.size(); ++c)
                if ((text[c] | 0x20) != candidate[c])
                    return false;
            return true;
        }();
        if (same) {
            mode = static_cast<Mode>(i);
            return true;
        }
    }
    return false;
}

struct Ledger {
    uint64_t frames = 0, mid_frame = 0, present = 0, unprocessed = 0, doubled = 0;

    void settle(unsigned mid_frame_passes, unsigned present_passes)
    {
        ++frames;
        mid_frame += mid_frame_passes;
        present += present_passes;
        const auto passes = mid_frame_passes + present_passes;
        unprocessed += passes == 0;
        doubled += passes > 1;
    }
};
}
