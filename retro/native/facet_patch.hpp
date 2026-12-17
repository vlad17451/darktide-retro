#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace facet {
constexpr size_t gbuffer_targets = 7;
constexpr std::string_view normal_target = "1";

struct Element {
    std::string_view name, index;
};

struct Store {
    size_t start, size;
    std::string_view value;
};

inline std::vector<std::string_view> lines_of(std::string_view text)
{
    std::vector<std::string_view> lines;
    size_t start = 0;
    while (start <= text.size()) {
        const auto end = text.find('\n', start);
        const auto stop = end == std::string_view::npos ? text.size() : end;
        lines.push_back(text.substr(start, stop - start));
        if (end == std::string_view::npos)
            break;
        start = end + 1;
    }
    return lines;
}

inline std::string_view word(std::string_view &rest)
{
    const auto begin = rest.find_first_not_of(" \t");
    if (begin == std::string_view::npos) {
        rest = {};
        return {};
    }
    rest.remove_prefix(begin);
    const auto end = std::min(rest.find_first_of(" \t"), rest.size());
    const auto found = rest.substr(0, end);
    rest.remove_prefix(end);
    return found;
}

inline std::vector<Element> signature(std::string_view text, std::string_view section)
{
    std::vector<Element> elements;
    const std::string header = "; " + std::string(section) + " signature:";
    const auto found = text.find(header);
    if (found == std::string_view::npos)
        return elements;
    const auto lines = lines_of(text.substr(found + header.size()));
    size_t index = 1;
    while (index < lines.size() && !lines[index].starts_with("; ---"))
        ++index;
    for (++index; index < lines.size() && lines[index].starts_with("; "); ++index) {
        auto rest = lines[index].substr(2);
        const auto name = word(rest);
        if (name.empty())
            break;
        elements.push_back({name, word(rest)});
    }
    return elements;
}

inline std::optional<std::array<Store, 4>> normal_stores(std::string_view text)
{
    const std::string prefix = "  call void @dx.op.storeOutput.f32(i32 5, i32 " + std::string(normal_target) + ", i32 0, i8 ";
    std::array<Store, 4> stores{};
    std::array<bool, 4> seen{};
    unsigned count = 0;
    size_t start = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        const auto line = text.substr(start, end - start);
        const auto line_start = start;
        start = end + 1;
        if (!line.starts_with(prefix))
            continue;
        const auto after = line.substr(prefix.size());
        if (after.size() < 10 || after[0] < '0' || after[0] > '3' || !after.substr(1).starts_with(", float "))
            continue;
        const auto value_text = after.substr(9);
        const auto close = value_text.find(')');
        if (close == std::string_view::npos || close == 0)
            continue;
        const unsigned channel = after[0] - '0';
        if (seen[channel])
            return std::nullopt;
        seen[channel] = true;
        ++count;
        stores[channel] = {line_start, prefix.size() + 9 + close + 1, value_text.substr(0, close)};
    }
    if (count != 4)
        return std::nullopt;
    return stores;
}

inline void face_block(std::vector<std::string> &lines, size_t world, std::string_view orientation)
{
    const auto element = std::to_string(world);
    for (int axis = 0; axis < 3; ++axis) {
        const auto a = std::to_string(axis);
        lines.push_back("%fc.w" + a + " = call float @dx.op.loadInput.f32(i32 4, i32 " + element + ", i32 0, i8 " + a + ", i32 undef)");
    }
    for (int axis = 0; axis < 3; ++axis) {
        const auto a = std::to_string(axis);
        lines.push_back("%fc.x" + a + " = call float @dx.op.unary.f32(i32 83, float %fc.w" + a + ")");
        lines.push_back("%fc.y" + a + " = call float @dx.op.unary.f32(i32 84, float %fc.w" + a + ")");
    }
    for (int axis = 0; axis < 3; ++axis) {
        const auto a = std::to_string(axis);
        const auto first = std::to_string((axis + 1) % 3);
        const auto second = std::to_string((axis + 2) % 3);
        lines.push_back("%fc.a" + a + " = fmul fast float %fc.x" + first + ", %fc.y" + second);
        lines.push_back("%fc.b" + a + " = fmul fast float %fc.x" + second + ", %fc.y" + first);
        lines.push_back("%fc.c" + a + " = fsub fast float %fc.a" + a + ", %fc.b" + a);
        lines.push_back("%fc.n" + a + " = fmul fast float %fc.c" + a + ", " + std::string(orientation));
        lines.push_back("%fc.m" + a + " = call float @dx.op.unary.f32(i32 6, float %fc.n" + a + ")");
    }
    lines.emplace_back("%fc.s01 = fadd fast float %fc.m0, %fc.m1");
    lines.emplace_back("%fc.s = fadd fast float %fc.s01, %fc.m2");
    lines.emplace_back("%fc.l = call float @dx.op.binary.f32(i32 35, float %fc.s, float 0x3CD0000000000000)");
    for (int axis = 0; axis < 3; ++axis) {
        const auto a = std::to_string(axis);
        lines.push_back("%fc.p" + a + " = fdiv fast float %fc.n" + a + ", %fc.l");
    }
    for (const auto &[axis, other] : {std::pair{0, 1}, std::pair{1, 0}}) {
        const auto a = std::to_string(axis);
        const auto o = std::to_string(other);
        lines.push_back("%fc.q" + a + " = call float @dx.op.unary.f32(i32 6, float %fc.p" + o + ")");
        lines.push_back("%fc.r" + a + " = fsub fast float 1.000000e+00, %fc.q" + a);
        lines.push_back("%fc.g" + a + " = fcmp fast olt float %fc.p" + a + ", 0.000000e+00");
        lines.push_back("%fc.k" + a + " = select i1 %fc.g" + a + ", float -1.000000e+00, float 1.000000e+00");
        lines.push_back("%fc.f" + a + " = fmul fast float %fc.r" + a + ", %fc.k" + a);
    }
    lines.emplace_back("%fc.back = fcmp fast olt float %fc.p2, 0.000000e+00");
    for (int axis = 0; axis < 2; ++axis) {
        const auto a = std::to_string(axis);
        lines.push_back("%fc.o" + a + " = select i1 %fc.back, float %fc.f" + a + ", float %fc.p" + a);
        lines.push_back("%fc.h" + a + " = fmul fast float %fc.o" + a + ", 5.000000e-01");
        lines.push_back("%fc.e" + a + " = fadd fast float %fc.h" + a + ", 5.000000e-01");
    }
}

constexpr size_t fewest_overlay_targets = 2, most_overlay_targets = 4;

enum class Pass { gbuffer, overlay };

inline bool writes_overlay(const std::vector<Element> &outputs)
{
    if (outputs.size() < fewest_overlay_targets || outputs.size() > most_overlay_targets)
        return false;
    return std::all_of(outputs.begin(), outputs.end(), [](const Element &element) { return element.name == "SV_Target"; });
}

inline bool writes_gbuffer(const std::vector<Element> &outputs)
{
    if (outputs.size() < gbuffer_targets)
        return false;
    for (size_t index = 0; index < outputs.size(); ++index) {
        const auto expected = index < gbuffer_targets ? "SV_Target" : "SV_Depth";
        if (outputs[index].name != expected)
            return false;
    }
    return true;
}

inline std::optional<std::string> patch(std::string_view text, std::string_view orientation = "-1.000000e+00",
                                        Pass pass = Pass::gbuffer)
{
    const auto inputs = signature(text, "Input");
    const auto world = std::find_if(inputs.begin(), inputs.end(),
                                    [](const Element &element) { return element.name == "TEXCOORD" && element.index == "15"; });
    const auto outputs = signature(text, "Output");
    const bool writes = pass == Pass::overlay ? writes_overlay(outputs) : writes_gbuffer(outputs);
    if (world == inputs.end() || !writes)
        return std::nullopt;
    const auto stores = normal_stores(text);
    if (!stores || text.find("%fc.") != std::string_view::npos)
        return std::nullopt;
    std::vector<std::string> block;
    face_block(block, world - inputs.begin(), orientation);
    const std::array<std::string_view, 4> results{"%fc.e0", "%fc.e1", "1.000000e+00", "0.000000e+00"};
    std::array<int, 4> order{0, 1, 2, 3};
    std::sort(order.begin(), order.end(), [&](int left, int right) { return (*stores)[left].start < (*stores)[right].start; });
    std::string output;
    output.reserve(text.size() + 8192);
    size_t cursor = 0;
    const auto copy_until = [&](size_t end) {
        output.append(text.substr(cursor, end - cursor));
        cursor = end;
    };
    copy_until((*stores)[order[0]].start);
    for (const auto &line : block)
        output += "  " + line + "\n";
    for (const int channel : order) {
        const auto &store = (*stores)[channel];
        copy_until(store.start);
        const auto original = text.substr(store.start, store.size);
        const bool keeps_value = pass == Pass::overlay && channel >= 2;
        if (keeps_value)
            continue;
        output.append(original.substr(0, original.size() - 1 - store.value.size()));
        output += results[channel];
        output += ')';
        cursor = store.start + store.size;
    }
    copy_until(text.size());
    constexpr std::array<std::pair<std::string_view, std::string_view>, 3> declarations{{
        {"@dx.op.unary.f32", "declare float @dx.op.unary.f32(i32, float) #0"},
        {"@dx.op.binary.f32", "declare float @dx.op.binary.f32(i32, float, float) #0"},
        {"@dx.op.loadInput.f32", "declare float @dx.op.loadInput.f32(i32, i32, i32, i8, i32) #0"},
    }};
    for (const auto &[name, declaration] : declarations) {
        if (output.find("declare float " + std::string(name) + "(") != std::string::npos)
            continue;
        const auto anchor = output.find("\nattributes #0");
        if (anchor != std::string::npos)
            output.insert(anchor + 1, std::string(declaration) + "\n\n");
    }
    return output;
}
}
