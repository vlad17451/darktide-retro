#include "particle_signature.hpp"
#include <cassert>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

using Block = std::vector<uint8_t>;
using Field = std::pair<std::string, uint32_t>;

void set(Block &data, size_t offset, uint32_t value)
{
    std::memcpy(data.data() + offset, &value, sizeof(value));
}

Block fields(std::initializer_list<Field> entries)
{
    Block data(8 + 32 * entries.size());
    set(data, 0, entries.size());
    set(data, 4, 8);
    unsigned offset = 8;
    for (const auto &[name, index] : entries) {
        set(data, offset + 4, data.size());
        set(data, offset + 8, index);
        data.insert(data.end(), name.begin(), name.end());
        data.push_back(0);
        offset += 32;
    }
    return data;
}

void append(Block &data, const char *tag, const Block &contents)
{
    const size_t start = data.size();
    data.resize(start + 8);
    std::memcpy(data.data() + start, tag, 4);
    set(data, start + 4, contents.size());
    data.insert(data.end(), contents.begin(), contents.end());
    set(data, 24, data.size());
}

Block shader(const Block &inputs, const Block &outputs, const Block &streams = {})
{
    Block data(streams.empty() ? 40 : 44);
    std::memcpy(data.data(), "DXBC", 4);
    set(data, 28, streams.empty() ? 2 : 3);
    set(data, 32, data.size());
    append(data, "ISG1", inputs);
    set(data, 36, data.size());
    append(data, "OSG1", outputs);
    if (!streams.empty()) {
        set(data, 40, data.size());
        append(data, "PSV0", streams);
    }
    return data;
}

Block stream_table(unsigned first, unsigned count)
{
    Block data(60 + 24 * count);
    set(data, 0, 48);
    set(data, 52, count);
    set(data, 56, 24);
    for (unsigned i = 0; i < count; ++i) {
        const unsigned offset = 60 + 24 * i;
        set(data, offset, 4);
        set(data, offset + 8, first + i);
        set(data, offset + 12, first + i);
        set(data, offset + 16, 11);
    }
    return data;
}

int main()
{
    Block flame(12560);
    assert(!particles::flame(flame));
    const uint8_t digest[] = {0x41, 0x93, 0x74, 0x6f, 0x53, 0xfe, 0xc4, 0x41,
                              0x59, 0xb2, 0xc4, 0xea, 0x08, 0x48, 0xaf, 0x15};
    std::memcpy(flame.data() + 4, digest, sizeof(digest));
    assert(particles::flame(flame));
    flame.pop_back();
    assert(!particles::flame(flame));
    const Block billboard = fields({{"SV_Position", 0}, {"CUSTOM", 0}, {"TEXCOORD", 16}});
    const Block uv = fields({{"SV_Position", 0}, {"CUSTOM", 0}, {"TEXCOORD", 0}});
    const Block target = fields({{"SV_Target", 0}});
    const Block pixel = shader(billboard, target);
    const Block vertex = fields({{"SV_VertexID", 0}});
    const Block sprite = shader(vertex, billboard);
    const Block instance = fields({{"SV_VertexID", 0}, {"SV_InstanceID", 0}});
    assert(particles::sprite(sprite, pixel));
    assert(particles::sprite(shader(instance, billboard), pixel));
    assert(!particles::sprite(shader(vertex, uv), pixel));
    assert(!particles::sprite(sprite, shader(uv, target)));
    assert(!particles::sprite(shader(fields({{"POSITION", 0}, {"SV_InstanceID", 0}}), billboard), pixel));
    assert(!particles::sprite(shader(fields({{"SV_VertexID", 0}, {"COLOR", 0}}), billboard), pixel));
    assert(!particles::sprite(shader(fields({{"SV_VertexID", 0}, {"SV_InstanceID", 0}, {"NORMAL", 0}}), billboard), pixel));
    assert(!particles::sprite(shader(vertex, fields({{"TEXCOORD", 16}})), pixel));
    const Block unpositioned = fields({{"CUSTOM", 0}, {"TEXCOORD", 16}});
    assert(!particles::sprite(shader(vertex, unpositioned), pixel));
    assert(!particles::sprite(sprite, shader(unpositioned, target)));
    assert(!particles::sprite(sprite, shader(billboard, fields({{"SV_Depth", 0}}))));
    assert(!particles::sprite(sprite, shader(billboard, fields({{"SV_Target", 0}, {"SV_Target", 1}}))));
    const Block unlit = fields({{"SV_Position", 0}, {"CUSTOM", 0}, {"CUSTOM", 1}, {"TEXCOORD", 15}});
    const Block atlas = fields({{"SV_Position", 0}, {"TEXCOORD", 14}, {"TEXCOORD", 15}, {"TEXCOORD", 16}});
    const Block custom = fields({{"SV_Position", 0}, {"CUSTOM", 0}, {"CUSTOM", 1}, {"CUSTOM", 2}});
    const Block streams = stream_table(0, 3);
    assert(particles::sprite(shader(instance, unlit, streams), shader(unlit, target)));
    assert(particles::sprite(shader(instance, custom, streams), shader(custom, target)));
    assert(particles::sprite(shader(instance, atlas, stream_table(3, 2)), shader(atlas, target)));
    assert(!particles::sprite(shader(instance, unlit), shader(unlit, target)));
    assert(!particles::sprite(shader(instance, atlas, streams), shader(atlas, target)));
    assert(!particles::sprite(shader(vertex, unlit, streams), shader(unlit, target)));
    assert(!particles::sprite(shader(instance, unlit, streams), shader(custom, target)));
    for (unsigned offset : {0, 52, 56, 60, 64, 68, 72, 76, 84, 124}) {
        Block invalid = streams;
        set(invalid, offset, UINT32_MAX);
        assert(!particles::sprite(shader(instance, unlit, invalid), shader(unlit, target)));
    }
    for (size_t size = 0; size < streams.size(); ++size) {
        Block truncated(streams.begin(), streams.begin() + size);
        assert(!particles::sprite(shader(instance, unlit, truncated), shader(unlit, target)));
    }
    const Block surface = fields({{"POSITION", 0}, {"NORMAL", 0}, {"TEXCOORD", 0}});
    const Block lit_pixel = shader(uv, target);
    assert(particles::lit_surface(shader(surface, uv), lit_pixel));
    assert(!particles::unlit_effect(shader(surface, uv), lit_pixel));
    assert(!particles::lit_surface(shader(fields({{"POSITION", 0}, {"TEXCOORD", 0}}), uv), lit_pixel));
    assert(!particles::lit_surface(shader(fields({{"POSITION", 0}, {"NORMAL", 0}, {"BLENDINDICES", 0}}), uv), lit_pixel));
    assert(!particles::lit_surface(shader(fields({{"SV_VertexID", 0}, {"POSITION", 0}, {"NORMAL", 0}}), uv), lit_pixel));
    assert(!particles::lit_surface(shader(surface, uv), shader(uv, fields({{"SV_Target", 0}, {"SV_Target", 1}}))));
    assert(!particles::lit_surface(shader(surface, uv), shader(fields({{"TEXCOORD", 0}}), target)));
    assert(!particles::lit_surface(sprite, pixel));
    const Block glyphs = fields({{"SV_Position", 0}, {"COLOR", 0}, {"GLYPH", 0}, {"TEXCCORD", 0}});
    assert(particles::gui(shader(glyphs, target)));
    assert(!particles::gui(shader(fields({{"SV_Position", 0}, {"GLYPH", 1}}), target)));
    assert(!particles::gui(shader(fields({{"SV_Position", 0}, {"GLYPHS", 0}}), target)));
    assert(!particles::gui(shader(glyphs, fields({{"SV_Target", 0}, {"SV_Target", 1}}))));
    assert(!particles::gui(pixel));
    assert(!particles::gui(lit_pixel));
    for (size_t size = 0; size < sprite.size(); ++size)
        assert(!particles::sprite(particles::Bytes(sprite).first(size), pixel));
    for (size_t size = 0; size < pixel.size(); ++size)
        assert(!particles::sprite(sprite, particles::Bytes(pixel).first(size)));
    for (unsigned offset : {0, 24, 28, 32, 36, 44, 48, 52, 60, 64}) {
        Block damaged = sprite;
        set(damaged, offset, UINT32_MAX);
        assert(!particles::sprite(damaged, pixel));
    }
}
