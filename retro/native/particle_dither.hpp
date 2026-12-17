#pragma once

#include <algorithm>
#include <array>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace dither {
enum class Mode { premultiplied, additive };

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

inline std::vector<std::string_view> elements(std::string_view text, std::string_view section)
{
    std::vector<std::string_view> names;
    const std::string header = "; " + std::string(section) + " signature:";
    const auto found = text.find(header);
    if (found == std::string_view::npos)
        return names;
    const auto lines = lines_of(text.substr(found + header.size()));
    size_t index = 1;
    while (index < lines.size() && !lines[index].starts_with("; ---"))
        ++index;
    for (++index; index < lines.size() && lines[index].starts_with("; "); ++index) {
        auto name = lines[index].substr(2);
        name = name.substr(0, name.find_first_of(" \t"));
        names.push_back(name);
    }
    return names;
}

inline bool digits(std::string_view text)
{
    if (text.empty())
        return false;
    for (const char character : text)
        if (character < '0' || character > '9')
            return false;
    return true;
}

inline std::optional<std::array<Store, 4>> colour_stores(std::string_view text, bool &duplicate)
{
    constexpr std::string_view prefix = "  call void @dx.op.storeOutput.f32(i32 5, i32 ";
    std::array<Store, 4> stores{};
    std::array<bool, 4> seen{};
    unsigned count = 0;
    duplicate = false;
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
        const auto rest = line.substr(prefix.size());
        const auto comma = rest.find(", i32 0, i8 ");
        if (comma == std::string_view::npos || !digits(rest.substr(0, comma)))
            continue;
        const auto after = rest.substr(comma + 12);
        if (after.size() < 10 || after[0] < '0' || after[0] > '3' || !after.substr(1).starts_with(", float "))
            continue;
        const auto value_text = after.substr(9);
        const auto close = value_text.find(')');
        if (close == std::string_view::npos || close == 0)
            continue;
        if (rest.substr(0, comma) != "0")
            continue;
        const unsigned channel = after[0] - '0';
        ++count;
        if (seen[channel])
            duplicate = true;
        seen[channel] = true;
        const auto size = prefix.size() + comma + 12 + 9 + close + 1;
        stores[channel] = {line_start, size, value_text.substr(0, close)};
    }
    if (count != 4 || duplicate)
        return std::nullopt;
    return stores;
}

inline void position_block(std::vector<std::string> &lines, size_t position)
{
    const auto index = std::to_string(position);
    lines.push_back("%rd.px = call float @dx.op.loadInput.f32(i32 4, i32 " + index + ", i32 0, i8 0, i32 undef)");
    lines.push_back("%rd.py = call float @dx.op.loadInput.f32(i32 4, i32 " + index + ", i32 0, i8 1, i32 undef)");
    for (const char *line : {
             "%rd.dx = call float @dx.op.unary.f32(i32 83, float %rd.px)",
             "%rd.dy = call float @dx.op.unary.f32(i32 84, float %rd.py)",
             "%rd.adx = call float @dx.op.unary.f32(i32 6, float %rd.dx)",
             "%rd.ady = call float @dx.op.unary.f32(i32 6, float %rd.dy)",
             "%rd.wx = call float @dx.op.binary.f32(i32 35, float %rd.adx, float 1.000000e+00)",
             "%rd.wy = call float @dx.op.binary.f32(i32 35, float %rd.ady, float 1.000000e+00)",
         })
        lines.emplace_back(line);
}

inline void shading_block_cells(std::vector<std::string> &lines)
{
    for (const char *line : {
             "%rd.qx = fdiv fast float %rd.px, %rd.wx",
             "%rd.qy = fdiv fast float %rd.py, %rd.wy",
             "%rd.fx = call float @dx.op.unary.f32(i32 27, float %rd.qx)",
             "%rd.fy = call float @dx.op.unary.f32(i32 27, float %rd.qy)",
             "%rd.x = fptosi float %rd.fx to i32",
             "%rd.y = fptosi float %rd.fy to i32",
         })
        lines.emplace_back(line);
}

inline void rank_block(std::vector<std::string> &lines)
{
    for (int bit = 0; bit < 3; ++bit) {
        const auto b = std::to_string(bit);
        lines.push_back("%rd.x" + b + " = lshr i32 %rd.x, " + b);
        lines.push_back("%rd.y" + b + " = lshr i32 %rd.y, " + b);
        lines.push_back("%rd.xor" + b + " = xor i32 %rd.x" + b + ", %rd.y" + b);
        lines.push_back("%rd.a" + b + " = and i32 %rd.xor" + b + ", 1");
        lines.push_back("%rd.b" + b + " = and i32 %rd.y" + b + ", 1");
        lines.push_back("%rd.a2" + b + " = shl i32 %rd.a" + b + ", 1");
        lines.push_back("%rd.q" + b + " = or i32 %rd.a2" + b + ", %rd.b" + b);
        lines.push_back("%rd.s" + b + " = shl i32 %rd.q" + b + ", " + std::to_string(4 - 2 * bit));
    }
    for (const char *line : {
             "%rd.r01 = or i32 %rd.s0, %rd.s1",
             "%rd.rank = or i32 %rd.r01, %rd.s2",
             "%rd.rf = uitofp i32 %rd.rank to float",
             "%rd.t0 = fadd fast float %rd.rf, 5.000000e-01",
             "%rd.t = fmul fast float %rd.t0, 1.562500e-02",
         })
        lines.emplace_back(line);
}

inline void common_block(std::vector<std::string> &lines, size_t position)
{
    position_block(lines, position);
    shading_block_cells(lines);
    rank_block(lines);
}

constexpr unsigned floor_limit = 90;
constexpr unsigned full_grid = 100;

inline std::string percent_literal(unsigned percent)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.6e", double(percent));
    return text;
}

inline std::array<std::string, 4> mode_block(std::vector<std::string> &lines, Mode mode,
                                             const std::array<std::string, 4> &values, unsigned floor, unsigned grid)
{
    if (!floor && !grid)
        return values;
    const std::string zero = "0.000000e+00";
    for (int index = 0; index < 3; ++index) {
        const auto i = std::to_string(index);
        lines.push_back("%rd.l" + i + " = call float @dx.op.binary.f32(i32 35, float " + values[index] + ", float " + zero + ")");
    }
    lines.emplace_back("%rd.p01 = call float @dx.op.binary.f32(i32 35, float %rd.l0, float %rd.l1)");
    lines.emplace_back("%rd.peak = call float @dx.op.binary.f32(i32 35, float %rd.p01, float %rd.l2)");
    lines.emplace_back("%rd.p1 = fadd fast float %rd.peak, 1.000000e+00");
    lines.emplace_back("%rd.glow = fdiv fast float %rd.peak, %rd.p1");
    if (mode == Mode::premultiplied)
        lines.push_back("%rd.cover = call float @dx.op.binary.f32(i32 35, float " + values[3] + ", float %rd.glow)");
    else
        lines.emplace_back("%rd.cover = fadd fast float %rd.glow, 0.000000e+00");
    if (floor) {
        if (grid)
            lines.emplace_back("%rd.lit = fcmp fast ogt float %rd.cover, %rd.t");
        lines.emplace_back("%rd.pc = fmul fast float %rd.cover, 1.000000e+02");
        lines.push_back("%rd.dense = fcmp fast oge float %rd.pc, " + percent_literal(floor));
        if (grid)
            lines.emplace_back("%rd.on = and i1 %rd.lit, %rd.dense");
    } else {
        lines.emplace_back("%rd.on = fcmp fast ogt float %rd.cover, %rd.t");
    }
    const unsigned channels = mode == Mode::premultiplied ? 4 : 3;
    auto smooth = values;
    if (floor && grid < full_grid)
        for (unsigned index = 0; index < channels; ++index) {
            const auto i = std::to_string(index);
            lines.push_back("%rd.mix.s" + i + " = select i1 %rd.dense, float " + values[index] + ", float " + zero);
            smooth[index] = "%rd.mix.s" + i;
        }
    if (!grid)
        return smooth;
    if (grid == full_grid) {
        lines.emplace_back("%rd.gain = fdiv fast float 1.000000e+00, %rd.cover");
    } else {
        lines.emplace_back("%rd.divisor = select i1 %rd.on, float %rd.cover, float 1.000000e+00");
        lines.emplace_back("%rd.gain = fdiv fast float 1.000000e+00, %rd.divisor");
    }
    auto results = values;
    for (int index = 0; index < 3; ++index) {
        const auto i = std::to_string(index);
        lines.push_back("%rd.g" + i + " = fmul fast float %rd.l" + i + ", %rd.gain");
        lines.push_back("%rd.o" + i + " = select i1 %rd.on, float %rd.g" + i + ", float " + zero);
        results[index] = "%rd.o" + i;
    }
    if (mode == Mode::premultiplied) {
        lines.push_back("%rd.a = fmul fast float " + values[3] + ", %rd.gain");
        lines.push_back("%rd.o3 = select i1 %rd.on, float %rd.a, float " + zero);
        results[3] = "%rd.o3";
    }
    if (grid == full_grid)
        return results;
    const auto kept = percent_literal(full_grid - grid), weight = percent_literal(grid);
    for (unsigned index = 0; index < channels; ++index) {
        const auto i = std::to_string(index);
        lines.push_back("%rd.mix.k" + i + " = fmul fast float " + smooth[index] + ", " + kept);
        lines.push_back("%rd.mix.d" + i + " = fmul fast float " + results[index] + ", " + weight);
        lines.push_back("%rd.mix.t" + i + " = fadd fast float %rd.mix.k" + i + ", %rd.mix.d" + i);
        lines.push_back("%rd.mix.o" + i + " = fdiv fast float %rd.mix.t" + i + ", " + percent_literal(full_grid));
        results[index] = "%rd.mix.o" + i;
    }
    return results;
}

constexpr unsigned shading_block = 0;
constexpr unsigned smallest_cell = 2;
constexpr unsigned largest_cell = 16;

inline std::string float_literal(unsigned cell)
{
    if (cell < 10)
        return std::to_string(cell) + ".000000e+00";
    return "1." + std::to_string(cell - 10) + "00000e+01";
}

inline void cell_block(std::vector<std::string> &lines, size_t position, unsigned cell)
{
    const auto size = float_literal(cell);
    position_block(lines, position);
    for (const std::string axis : {"x", "y"}) {
        lines.push_back("%rd.cq" + axis + " = fdiv fast float %rd.p" + axis + ", " + size);
        lines.push_back("%rd.cf" + axis + " = call float @dx.op.unary.f32(i32 27, float %rd.cq" + axis + ")");
        lines.push_back("%rd." + axis + " = fptosi float %rd.cf" + axis + " to i32");
        lines.push_back("%rd.ch" + axis + " = fadd fast float %rd.cf" + axis + ", 5.000000e-01");
        lines.push_back("%rd.cc" + axis + " = fmul fast float %rd.ch" + axis + ", " + size);
        lines.push_back("%rd.ce" + axis + " = fsub fast float %rd.cc" + axis + ", %rd.p" + axis);
        lines.push_back("%rd.o" + axis + " = fdiv fast float %rd.ce" + axis + ", %rd.w" + axis);
        lines.push_back("%rd.k" + axis + " = fdiv fast float " + size + ", %rd.w" + axis);
    }
}

inline void snapped_input(std::vector<std::string> &lines, std::string_view name, std::string_view call)
{
    const std::string token(name.substr(1));
    lines.push_back("%rd.v." + token + " = " + std::string(call));
    lines.push_back("%rd.dx." + token + " = call float @dx.op.unary.f32(i32 85, float %rd.v." + token + ")");
    lines.push_back("%rd.dy." + token + " = call float @dx.op.unary.f32(i32 86, float %rd.v." + token + ")");
    lines.push_back("%rd.mx." + token + " = fmul fast float %rd.dx." + token + ", %rd.ox");
    lines.push_back("%rd.my." + token + " = fmul fast float %rd.dy." + token + ", %rd.oy");
    lines.push_back("%rd.sx." + token + " = fadd fast float %rd.v." + token + ", %rd.mx." + token);
    lines.push_back(std::string(name) + " = fadd fast float %rd.sx." + token + ", %rd.my." + token);
}

inline bool word_character(char character)
{
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '_';
}

inline size_t value_end(std::string_view text, size_t start)
{
    auto end = start + 1;
    while (end < text.size() && (word_character(text[end]) || text[end] == '.'))
        ++end;
    return end;
}

inline std::vector<std::string_view> values_in(std::string_view text)
{
    std::vector<std::string_view> values;
    for (auto found = text.find('%'); found != std::string_view::npos; found = text.find('%', found + 1)) {
        const auto end = value_end(text, found);
        if (end == found + 1)
            continue;
        values.push_back(text.substr(found, end - found));
        found = end - 1;
    }
    return values;
}

inline std::string_view without_comment(std::string_view text)
{
    text = text.substr(0, text.find(';'));
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        text.remove_suffix(1);
    return text;
}

struct Instruction {
    std::string_view name, right;
};

inline std::optional<Instruction> instruction(std::string_view line)
{
    if (!line.starts_with("  %"))
        return std::nullopt;
    const auto end = value_end(line, 2);
    if (end == 3 || line.substr(end, 3) != " = ")
        return std::nullopt;
    return Instruction{line.substr(2, end - 2), line.substr(end + 3)};
}

struct Operation {
    std::string_view type, family;
    std::vector<std::string_view> arguments;
};

inline std::vector<std::string_view> split_arguments(std::string_view text)
{
    std::vector<std::string_view> parts;
    size_t start = 0;
    for (auto found = text.find(", "); found != std::string_view::npos; found = text.find(", ", start)) {
        parts.push_back(text.substr(start, found - start));
        start = found + 2;
    }
    parts.push_back(text.substr(start));
    return parts;
}

inline std::optional<Operation> operation(std::string_view right)
{
    constexpr std::string_view call = "call ", prefix = " @dx.op.";
    if (!right.starts_with(call) || !right.ends_with(')'))
        return std::nullopt;
    const auto rest = right.substr(call.size());
    const auto space = rest.find(' ');
    if (space == 0 || space == std::string_view::npos || rest.substr(space, prefix.size()) != prefix)
        return std::nullopt;
    const auto name = rest.substr(space + prefix.size());
    size_t dot = 0;
    while (dot < name.size() && word_character(name[dot]))
        ++dot;
    if (!dot || dot >= name.size() || name[dot] != '.')
        return std::nullopt;
    auto open = dot + 1;
    while (open < name.size() && word_character(name[open]))
        ++open;
    if (open == dot + 1 || open >= name.size() || name[open] != '(')
        return std::nullopt;
    return Operation{rest.substr(0, space), name.substr(0, dot), split_arguments(name.substr(open + 1, name.size() - open - 2))};
}

inline std::string_view last_word(std::string_view argument)
{
    const auto space = argument.rfind(' ');
    return space == std::string_view::npos ? argument : argument.substr(space + 1);
}

inline std::string_view after_type(std::string_view argument)
{
    const auto space = argument.find(' ');
    return space == std::string_view::npos ? std::string_view{} : argument.substr(space + 1);
}

inline bool cloneable(std::string_view right)
{
    for (const std::string_view start : {"alloca ", "load ", "getelementptr ", "atomicrmw ", "cmpxchg ", "store "})
        if (right.starts_with(start))
            return false;
    if (!right.starts_with("call "))
        return true;
    const auto found = operation(right);
    if (!found)
        return false;
    for (const std::string_view family : {"unary", "binary", "tertiary", "quaternary", "dot2", "dot3", "dot4", "unaryBits",
                                          "legacyF16ToF32", "legacyF32ToF16", "cbufferLoadLegacy", "bufferLoad",
                                          "rawBufferLoad", "textureLoad", "sample", "sampleBias", "sampleLevel", "sampleGrad",
                                          "sampleCmpLevelZero", "calculateLOD", "quadOp", "createHandle"})
        if (found->family == family)
            return true;
    return false;
}

struct Site {
    std::string_view family;
    std::vector<std::string_view> arguments;
    std::vector<size_t> coordinates;
};

inline std::optional<Site> derivative_coordinates(std::string_view right)
{
    auto found = operation(right);
    if (!found || found->arguments.empty())
        return std::nullopt;
    const auto opcode = found->arguments[0];
    const bool derivative = opcode == "i32 83" || opcode == "i32 84" || opcode == "i32 85" || opcode == "i32 86";
    if (found->family == "unary" && derivative && found->arguments.size() > 1)
        return Site{found->family, std::move(found->arguments), {1}};
    const bool implicit = (found->family == "sample" && opcode == "i32 60") || (found->family == "sampleBias" && opcode == "i32 61") ||
                          (found->family == "calculateLOD" && opcode == "i32 81");
    const size_t needed = found->family == "sample" ? 11 : found->family == "sampleBias" ? 12 : 7;
    if (implicit && found->arguments.size() == needed)
        return Site{found->family, std::move(found->arguments), {3, 4, 5}};
    return std::nullopt;
}

inline std::string joined(const std::vector<std::string> &parts)
{
    std::string text;
    for (size_t index = 0; index < parts.size(); ++index)
        text += (index ? ", " : "") + parts[index];
    return text;
}

class Snapper {
public:
    Snapper(const std::vector<std::string_view> &lines, size_t begin, size_t end, std::unordered_set<std::string_view> inputs)
        : snapped(std::move(inputs)), depends(snapped)
    {
        for (size_t index = begin; index < end; ++index)
            if (const auto found = instruction(lines[index])) {
                order.push_back(found->name);
                definitions[found->name] = without_comment(found->right);
            }
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto name : order) {
                if (depends.contains(name))
                    continue;
                for (const auto value : values_in(definitions[name]))
                    if (depends.contains(value)) {
                        depends.insert(name);
                        changed = true;
                        break;
                    }
            }
        }
        std::vector<std::string_view> pending;
        for (const auto name : order) {
            auto found = derivative_coordinates(definitions[name]);
            if (!found)
                continue;
            bool dependent = false;
            for (const auto index : found->coordinates)
                dependent = dependent || depends.contains(last_word(found->arguments[index]));
            if (!dependent)
                continue;
            for (const auto index : found->coordinates)
                pending.push_back(last_word(found->arguments[index]));
            sites.emplace(name, std::move(*found));
        }
        while (!pending.empty()) {
            const auto value = pending.back();
            pending.pop_back();
            if (snapped.contains(value) || !depends.contains(value) || shadowed.contains(value))
                continue;
            const auto right = definitions[value];
            if (!cloneable(right)) {
                valid = false;
                return;
            }
            shadowed.insert(value);
            for (const auto found : values_in(right))
                if (definitions.contains(found))
                    pending.push_back(found);
        }
    }

    std::string unsnapped(std::string_view value) const
    {
        if (snapped.contains(value))
            return "%rd.v." + std::string(value.substr(1));
        if (shadowed.contains(value))
            return "%rd.u." + std::string(value.substr(1));
        return std::string(value);
    }

    std::string shadow(std::string_view name)
    {
        const auto right = definitions[name];
        std::string rewritten;
        size_t cursor = 0;
        for (auto found = right.find('%'); found != std::string_view::npos; found = right.find('%', cursor)) {
            const auto end = value_end(right, found);
            rewritten.append(right.substr(cursor, found - cursor));
            rewritten += end == found + 1 ? std::string("%") : unsnapped(right.substr(found, end - found));
            cursor = end;
        }
        rewritten.append(right.substr(cursor));
        return unsnapped(name) + " = " + rewritten;
    }

    std::vector<std::string> rewrite(std::string_view name, unsigned site) const
    {
        const auto &found = sites.at(name);
        const auto &arguments = found.arguments;
        const auto number = std::to_string(site);
        const std::string target(name);
        std::vector<std::string> emitted;
        std::unordered_map<size_t, std::string> unsnapped_at;
        for (const auto index : found.coordinates)
            unsnapped_at[index] = unsnapped(after_type(arguments[index]));
        const std::string opcode(arguments[0]);
        if (found.family == "unary") {
            const std::string axis = opcode == "i32 83" || opcode == "i32 85" ? "x" : "y";
            emitted.push_back("%rd.deriv" + number + " = call float @dx.op.unary.f32(" + opcode + ", float " + unsnapped_at[1] + ")");
            emitted.push_back(target + " = fmul fast float %rd.deriv" + number + ", %rd.k" + axis);
            return emitted;
        }
        if (found.family == "calculateLOD") {
            std::vector<std::string> changed(arguments.begin(), arguments.end());
            for (const auto index : found.coordinates)
                changed[index] = "float " + unsnapped_at[index];
            emitted.push_back("%rd.lod" + number + " = call float @dx.op.calculateLOD.f32(" + joined(changed) + ")");
            emitted.push_back(target + " = fadd fast float %rd.lod" + number + ", %rd.lk");
            return emitted;
        }
        const auto prefix = "%rd.grad" + number;
        std::array<std::string, 2> scale{"%rd.kx", "%rd.ky"};
        constexpr std::array<const char *, 2> axes{"x", "y"};
        if (found.family == "sampleBias") {
            emitted.push_back(prefix + ".e = call float @dx.op.unary.f32(i32 21, " + std::string(arguments[10]) + ")");
            for (int axis = 0; axis < 2; ++axis) {
                emitted.push_back(prefix + ".k" + axes[axis] + " = fmul fast float %rd.k" + axes[axis] + ", " + prefix + ".e");
                scale[axis] = prefix + ".k" + axes[axis];
            }
        }
        std::array<std::vector<std::string>, 2> gradients;
        for (const auto index : found.coordinates)
            for (int axis = 0; axis < 2; ++axis) {
                const auto &value = unsnapped_at[index];
                if (value == "undef") {
                    gradients[axis].emplace_back("float undef");
                    continue;
                }
                const auto component = prefix + "." + std::to_string(index - 3);
                std::string derivative;
                if (value.starts_with("%rd.v.")) {
                    derivative = "%rd.d" + std::string(axes[axis]) + "." + value.substr(6);
                } else if (!value.starts_with("%")) {
                    derivative = "0.000000e+00";
                } else {
                    derivative = component + ".d" + axes[axis];
                    emitted.push_back(derivative + " = call float @dx.op.unary.f32(i32 " + (axis ? "86" : "85") + ", float " + value + ")");
                }
                emitted.push_back(component + ".s" + axes[axis] + " = fmul fast float " + derivative + ", " + scale[axis]);
                gradients[axis].push_back("float " + component + ".s" + axes[axis]);
            }
        std::vector<std::string> changed{"i32 63"};
        changed.insert(changed.end(), arguments.begin() + 1, arguments.begin() + 10);
        changed.insert(changed.end(), gradients[0].begin(), gradients[0].end());
        changed.insert(changed.end(), gradients[1].begin(), gradients[1].end());
        changed.emplace_back(arguments.back());
        emitted.push_back(target + " = call %dx.types.ResRet.f32 @dx.op.sampleGrad.f32(" + joined(changed) + ")");
        return emitted;
    }

    std::unordered_set<std::string_view> snapped, depends, shadowed;
    std::unordered_map<std::string_view, Site> sites;
    bool valid = true;

private:
    std::vector<std::string_view> order;
    std::unordered_map<std::string_view, std::string_view> definitions;
};

inline std::optional<std::string> sample_grad_attributes(std::string_view text)
{
    for (const auto line : lines_of(text)) {
        if (!line.starts_with("declare %dx.types.ResRet.f32 @dx.op.sample.f32(") &&
            !line.starts_with("declare %dx.types.ResRet.f32 @dx.op.sampleBias.f32("))
            continue;
        const auto marker = line.rfind(") #");
        if (marker == std::string_view::npos || !digits(line.substr(marker + 3)))
            continue;
        return std::string(line.substr(marker + 2));
    }
    return std::nullopt;
}

inline void remove_unused_declaration(std::string &text, std::string_view name)
{
    if (text.find(std::string(name) + "(i32 ") != std::string::npos)
        return;
    const auto needle = " " + std::string(name) + "(";
    size_t start = 0;
    while (start < text.size()) {
        const auto end = text.find('\n', start);
        if (end == std::string::npos)
            return;
        const std::string_view line(text.data() + start, end - start);
        if (line.starts_with("declare ") && line.find(needle) != std::string_view::npos) {
            text.erase(start, end - start + 1);
            return;
        }
        start = end + 1;
    }
}

inline std::optional<std::string> snap(std::string_view text, const std::vector<std::string_view> &inputs, size_t position, unsigned cell)
{
    for (const std::string_view unsupported : {"@dx.op.sampleCmp.", "@dx.op.sampleCmpBias.", "@dx.op.sampleCmpGrad.", "@dx.op.evalSnapped.",
                                               "@dx.op.evalSampleIndex.", "@dx.op.evalCentroid.", "@dx.op.loadInput.f16("})
        if (text.find(unsupported) != std::string_view::npos)
            return std::nullopt;
    const auto lines = lines_of(text);
    size_t begin = lines.size(), end = lines.size(), entry_end = lines.size();
    for (size_t index = 0; index < lines.size() && begin == lines.size(); ++index)
        if (lines[index].starts_with("define void @"))
            begin = index + 1;
    for (size_t index = begin; index < lines.size() && end == lines.size(); ++index)
        if (lines[index] == "}")
            end = index;
    for (size_t index = begin; index < end && entry_end == lines.size(); ++index)
        for (const std::string_view terminator : {"  br ", "  ret ", "  switch ", "  unreachable"})
            if (lines[index].starts_with(terminator))
                entry_end = index;
    if (begin == lines.size() || end == lines.size() || entry_end == lines.size())
        return std::nullopt;
    std::unordered_set<std::string_view> snapped;
    for (size_t index = begin; index < end; ++index) {
        const auto found = instruction(lines[index]);
        const auto load = found ? operation(without_comment(found->right)) : std::nullopt;
        if (!load || load->family != "loadInput" || load->arguments.size() < 3 || load->arguments[0] != "i32 4" ||
            !load->arguments[1].starts_with("i32 ") || !digits(load->arguments[1].substr(4)))
            continue;
        if (index > entry_end)
            return std::nullopt;
        size_t element = 0;
        for (const char character : load->arguments[1].substr(4))
            element = std::min<size_t>(element * 10 + size_t(character - '0'), inputs.size());
        if (element >= inputs.size())
            return std::nullopt;
        if (load->type == "float" && !inputs[element].starts_with("SV_"))
            snapped.insert(found->name);
    }
    Snapper snapper(lines, begin, end, std::move(snapped));
    if (!snapper.valid)
        return std::nullopt;
    std::vector<std::string> prelude;
    cell_block(prelude, position, cell);
    for (const auto &[name, site] : snapper.sites)
        if (site.family == "calculateLOD") {
            prelude.emplace_back("%rd.lk = call float @dx.op.unary.f32(i32 23, float %rd.kx)");
            break;
        }
    std::string output;
    output.reserve(text.size() * 2);
    for (size_t index = 0; index < begin; ++index)
        output.append(lines[index]).append("\n");
    for (const auto &line : prelude)
        output.append("  ").append(line).append("\n");
    unsigned sites = 0;
    for (size_t index = begin; index < lines.size(); ++index) {
        const auto line = lines[index];
        const auto found = instruction(line);
        std::vector<std::string> block;
        if (found && snapper.snapped.contains(found->name)) {
            snapped_input(block, found->name, without_comment(found->right));
        } else if (found && snapper.sites.contains(found->name)) {
            block = snapper.rewrite(found->name, sites++);
        }
        if (found && snapper.shadowed.contains(found->name)) {
            if (block.empty())
                block.emplace_back(line.substr(2));
            block.push_back(snapper.shadow(found->name));
        }
        if (block.empty())
            output.append(line);
        for (size_t added = 0; added < block.size(); ++added)
            output.append(added ? "\n  " : "  ").append(block[added]);
        if (index + 1 < lines.size())
            output += '\n';
    }
    constexpr std::string_view sample_grad = "declare %dx.types.ResRet.f32 @dx.op.sampleGrad.f32(i32, %dx.types.Handle, %dx.types.Handle, "
                                             "float, float, float, float, i32, i32, i32, float, float, float, float, float, float, float)";
    if (output.find("@dx.op.sampleGrad.f32(i32 63") != std::string::npos && output.find("@dx.op.sampleGrad.f32(i32,") == std::string::npos) {
        const auto attributes = sample_grad_attributes(output);
        if (!attributes)
            return std::nullopt;
        const auto anchor = output.find("\nattributes #0");
        if (anchor != std::string::npos)
            output.insert(anchor + 1, std::string(sample_grad) + " " + *attributes + "\n\n");
    }
    remove_unused_declaration(output, "@dx.op.sample.f32");
    remove_unused_declaration(output, "@dx.op.sampleBias.f32");
    return output;
}

inline unsigned clamped_cell(long long cell)
{
    return unsigned(std::clamp<long long>(cell, smallest_cell, largest_cell));
}

inline unsigned shading_rate(unsigned cell, bool large_rates)
{
    if (large_rates && cell % 4 == 0)
        return 4;
    return cell % 2 == 0 ? 2 : 1;
}

inline unsigned patch_cell(unsigned cell, unsigned rate)
{
    return cell == rate ? shading_block : cell;
}

inline std::string variant(Mode mode, unsigned cell, unsigned rate, unsigned floor = 0, unsigned grid = full_grid)
{
    std::string blend = mode == Mode::additive ? "add" : "pre";
    if (floor)
        blend += "-f" + std::to_string(floor);
    if (grid != full_grid)
        blend += "-g" + std::to_string(grid);
    if (patch_cell(cell, rate) == shading_block)
        return blend + "-screen-door-1";
    return blend + "-c" + std::to_string(cell) + "-screen-door-2";
}

inline std::optional<std::string> patch(std::string_view text, Mode mode, unsigned cell = shading_block, unsigned floor = 0,
                                        unsigned grid = full_grid)
{
    if (floor > floor_limit || grid > full_grid)
        return std::nullopt;
    if (cell != shading_block && (cell < smallest_cell || cell > largest_cell))
        return std::nullopt;
    const auto inputs = elements(text, "Input");
    const auto outputs = elements(text, "Output");
    size_t position = inputs.size();
    for (size_t i = 0; i < inputs.size(); ++i)
        if (inputs[i] == "SV_Position") {
            position = i;
            break;
        }
    if (position == inputs.size() || outputs.empty() || outputs[0] != "SV_Target")
        return std::nullopt;
    bool duplicate = false;
    auto stores = colour_stores(text, duplicate);
    if (!stores || text.find("%rd.") != std::string_view::npos)
        return std::nullopt;
    std::vector<std::string> block;
    std::string snapped;
    const bool ranked = grid != 0;
    if (cell == shading_block) {
        if (ranked)
            common_block(block, position);
    } else {
        auto result = snap(text, inputs, position, cell);
        if (!result)
            return std::nullopt;
        snapped = std::move(*result);
        text = snapped;
        stores = colour_stores(text, duplicate);
        if (!stores)
            return std::nullopt;
        if (ranked)
            rank_block(block);
    }
    std::array<std::string, 4> values;
    size_t first = text.size();
    for (int channel = 0; channel < 4; ++channel) {
        values[channel] = std::string((*stores)[channel].value);
        first = std::min(first, (*stores)[channel].start);
    }
    const auto results = mode_block(block, mode, values, floor, grid);
    std::string output;
    output.reserve(text.size() + 8192);
    size_t cursor = 0;
    const auto copy_until = [&](size_t end) {
        output.append(text.substr(cursor, end - cursor));
        cursor = end;
    };
    std::array<int, 4> order{0, 1, 2, 3};
    for (int i = 0; i < 4; ++i)
        for (int j = i + 1; j < 4; ++j)
            if ((*stores)[order[j]].start < (*stores)[order[i]].start)
                std::swap(order[i], order[j]);
    copy_until(first);
    for (const auto &line : block)
        output += "  " + line + "\n";
    for (const int channel : order) {
        const auto &store = (*stores)[channel];
        copy_until(store.start);
        const auto original = text.substr(store.start, store.size);
        const auto value_at = original.size() - 1 - store.value.size();
        output.append(original.substr(0, value_at));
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
        const bool declared = output.find("declare float " + std::string(name) + "(") != std::string::npos;
        if (declared || output.find(std::string(name) + "(i32 ") == std::string::npos)
            continue;
        const auto anchor = output.find("\nattributes #0");
        if (anchor != std::string::npos)
            output.insert(anchor + 1, std::string(declaration) + "\n\n");
    }
    return output;
}
}
