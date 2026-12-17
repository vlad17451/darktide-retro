#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace nearest {
constexpr unsigned facets = 1, pixels = 2;

constexpr unsigned mode(bool flat, bool point)
{
    return (flat ? facets : 0u) | (point ? pixels : 0u);
}

template <typename Pipeline>
struct Variants {
    Pipeline flat{}, point{}, combined{};

    Pipeline select(unsigned flags) const
    {
        if (flags == (facets | pixels) && combined.handle)
            return combined;
        if (flags & facets)
            return flat;
        return flags & pixels ? point : Pipeline{};
    }
};

struct Read {
    std::string_view sample, channels, replacement;
};

inline std::optional<std::string> patch(std::string_view text, std::span<const Read> reads)
{
    const auto declarations = text.find("\nattributes #0");
    if (reads.empty() || declarations == text.npos || text.find("%px.") != text.npos)
        return std::nullopt;
    std::string output;
    size_t cursor = 0;
    for (const auto &read : reads) {
        const auto sample = text.find(read.sample, cursor);
        if (sample == text.npos || sample >= declarations)
            return std::nullopt;
        const auto start = text.find('\n', sample) + 1;
        if (!text.substr(start).starts_with(read.channels))
            return std::nullopt;
        output.append(text.substr(cursor, start - cursor));
        output.append(read.replacement);
        cursor = start + read.channels.size();
    }
    output.append(text.substr(cursor, declarations + 1 - cursor));
    if (text.find("declare i32 @dx.op.binary.i32(") == text.npos)
        output += "declare i32 @dx.op.binary.i32(i32, i32, i32) #0\n\n";
    if (text.find("declare %dx.types.ResRet.f32 @dx.op.textureLoad.f32(") == text.npos)
        output += "declare %dx.types.ResRet.f32 @dx.op.textureLoad.f32(i32, %dx.types.Handle, i32, i32, i32, i32, i32, i32, i32) #2\n\n";
    output.append(text.substr(declarations + 1));
    return output;
}
}
