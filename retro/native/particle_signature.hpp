#pragma once

#include <cstdint>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <span>
#include <string_view>

namespace particles {
using Bytes = std::span<const uint8_t>;

inline uint32_t word(Bytes bytes, size_t offset)
{
    uint32_t value;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

inline Bytes signature(Bytes shader, std::string_view tag)
{
    if (shader.size() < 32 || std::memcmp(shader.data(), "DXBC", 4) || word(shader, 24) != shader.size())
        return {};
    const unsigned count = word(shader, 28);
    if (count > (shader.size() - 32) / 4 || tag.size() != 4)
        return {};
    for (unsigned i = 0; i < count; ++i) {
        const size_t start = word(shader, 32 + 4 * i);
        if (start > shader.size() - 8)
            return {};
        const size_t size = word(shader, start + 4);
        if (size > shader.size() - start - 8)
            return {};
        if (!std::memcmp(shader.data() + start, tag.data(), 4))
            return shader.subspan(start + 8, size);
    }
    return {};
}

inline bool has(Bytes fields, std::string_view semantic, unsigned index)
{
    if (fields.size() < 8 || word(fields, 4) != 8)
        return false;
    const auto count = word(fields, 0);
    if (count > (fields.size() - 8) / 32)
        return false;
    for (unsigned i = 0; i < count; ++i) {
        const auto field = 8 + 32 * i;
        const size_t name = word(fields, field + 4);
        if (word(fields, field + 8) != index || name >= fields.size() || fields.size() - name <= semantic.size())
            continue;
        if (!fields[name + semantic.size()] && !std::memcmp(fields.data() + name, semantic.data(), semantic.size()))
            return true;
    }
    return false;
}

inline bool particle_streams(Bytes vertex, unsigned first, unsigned count)
{
    const auto validation = signature(vertex, "PSV0");
    constexpr size_t runtime_bytes = 48;
    constexpr size_t binding_bytes = 24;
    constexpr size_t table = 4 + runtime_bytes + 8;
    constexpr uint32_t raw_srv = 4;
    constexpr uint32_t raw_buffer = 11;
    if (validation.size() < table || word(validation, 0) != runtime_bytes || word(validation, table - 4) != binding_bytes)
        return false;
    const auto bindings = word(validation, table - 8);
    if (bindings > (validation.size() - table) / binding_bytes)
        return false;
    unsigned stream = first;
    for (unsigned i = 0; i < bindings; ++i) {
        const auto slot = table + i * binding_bytes;
        if (word(validation, slot) != raw_srv || word(validation, slot + 4) != 0 || word(validation, slot + 16) != raw_buffer)
            continue;
        if (word(validation, slot + 8) != stream || word(validation, slot + 12) != stream)
            return false;
        if (++stream - first == count)
            return true;
    }
    return false;
}

inline bool flame(Bytes pixel)
{
    constexpr uint8_t lingering[] = {0x41, 0x93, 0x74, 0x6f, 0x53, 0xfe, 0xc4, 0x41,
                                     0x59, 0xb2, 0xc4, 0xea, 0x08, 0x48, 0xaf, 0x15};
    return pixel.size() == 12560 && !std::memcmp(pixel.data() + 4, lingering, sizeof(lingering));
}

inline bool unlit_effect(Bytes vertex, Bytes pixel)
{
    constexpr std::string_view allowed[] = {"SV_VertexID", "SV_InstanceID", "POSITION", "COLOR", "TEXCOORD"};
    const Bytes inputs = signature(vertex, "ISG1");
    if (inputs.size() < 8 || word(inputs, 4) != 8)
        return false;
    const auto count = word(inputs, 0);
    if (!count || count > (inputs.size() - 8) / 32)
        return false;
    for (unsigned i = 0; i < count; ++i) {
        const size_t name = word(inputs, 8 + 32 * i + 4);
        if (name >= inputs.size())
            return false;
        const auto rest = std::string_view(reinterpret_cast<const char *>(inputs.data() + name), inputs.size() - name);
        const auto semantic = rest.substr(0, rest.find('\0'));
        if (std::find(std::begin(allowed), std::end(allowed), semantic) == std::end(allowed))
            return false;
    }
    const Bytes target = signature(pixel, "OSG1");
    return has(target, "SV_Target", 0) && word(target, 0) == 1 && has(signature(pixel, "ISG1"), "SV_Position", 0);
}

inline bool lit_surface(Bytes vertex, Bytes pixel)
{
    const Bytes inputs = signature(vertex, "ISG1");
    const bool rigid_mesh = has(inputs, "POSITION", 0) && has(inputs, "NORMAL", 0) && !has(inputs, "BLENDINDICES", 0);
    if (!rigid_mesh || has(inputs, "SV_VertexID", 0))
        return false;
    const Bytes target = signature(pixel, "OSG1");
    return has(target, "SV_Target", 0) && word(target, 0) == 1 && has(signature(pixel, "ISG1"), "SV_Position", 0);
}

inline bool gui(Bytes pixel)
{
    const Bytes target = signature(pixel, "OSG1");
    return has(signature(pixel, "ISG1"), "GLYPH", 0) && has(target, "SV_Target", 0) && word(target, 0) == 1;
}

inline bool sprite(Bytes vertex, Bytes pixel)
{
    const Bytes inputs = signature(vertex, "ISG1");
    if (!has(inputs, "SV_VertexID", 0))
        return false;
    const unsigned count = word(inputs, 0);
    if (count != 1 && (count != 2 || !has(inputs, "SV_InstanceID", 0)))
        return false;
    const Bytes outputs = signature(vertex, "OSG1");
    const Bytes interpolants = signature(pixel, "ISG1");
    const Bytes target = signature(pixel, "OSG1");
    const auto shared = [&](std::string_view name, unsigned index) {
        return has(outputs, name, index) && has(interpolants, name, index);
    };
    if (!has(target, "SV_Target", 0) || word(target, 0) != 1 || !shared("SV_Position", 0))
        return false;
    const bool lit = shared("TEXCOORD", 16);
    if (lit && shared("CUSTOM", 0))
        return true;
    if (count != 2)
        return false;
    if (lit)
        return shared("TEXCOORD", 14) && shared("TEXCOORD", 15) && particle_streams(vertex, 3, 2);
    const bool unlit = shared("CUSTOM", 0) && shared("CUSTOM", 1) && (shared("TEXCOORD", 15) || shared("CUSTOM", 2));
    return unlit && particle_streams(vertex, 0, 3);
}
}
