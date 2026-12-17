#pragma once

#include <windows.h>
#include <unknwn.h>
#include <reshade_api.hpp>
#include <cstring>
#include <memory>
#include <vector>

namespace retro {
namespace api = reshade::api;

inline size_t subobject_size(api::pipeline_subobject_type kind)
{
    using type = api::pipeline_subobject_type;
    switch (kind) {
    case type::input_layout:
        return sizeof(api::input_element);
    case type::stream_output_state:
        return sizeof(api::stream_output_desc);
    case type::blend_state:
        return sizeof(api::blend_desc);
    case type::rasterizer_state:
        return sizeof(api::rasterizer_desc);
    case type::depth_stencil_state:
        return sizeof(api::depth_stencil_desc);
    case type::primitive_topology:
        return sizeof(api::primitive_topology);
    case type::depth_stencil_format:
    case type::render_target_formats:
        return sizeof(api::format);
    case type::sample_mask:
    case type::sample_count:
    case type::viewport_count:
    case type::max_vertex_count:
        return sizeof(uint32_t);
    case type::dynamic_pipeline_states:
        return sizeof(api::dynamic_state);
    default:
        return 0;
    }
}

inline bool graphics_shader(api::pipeline_subobject_type kind)
{
    using type = api::pipeline_subobject_type;
    return kind == type::vertex_shader || kind == type::hull_shader || kind == type::domain_shader ||
           kind == type::geometry_shader || kind == type::pixel_shader || kind == type::amplification_shader ||
           kind == type::mesh_shader;
}

/// Deep copy of the description of a D3D12 graphics pipeline, so an alternate with another pixel shader can be created
/// later on any thread after the game has released its own description.
struct PipelineRecipe {
    api::device *device = nullptr;
    uint64_t handle = 0;
    api::pipeline_layout layout = {};
    std::vector<api::pipeline_subobject> items;
    std::vector<std::unique_ptr<uint8_t[]>> storage;
    uint32_t pixel = 0;

    PipelineRecipe() = default;
    PipelineRecipe(const PipelineRecipe &) = delete;
    PipelineRecipe &operator=(const PipelineRecipe &) = delete;
    ~PipelineRecipe()
    {
        if (layout.handle)
            reinterpret_cast<IUnknown *>(layout.handle)->Release();
    }

    /// Copies every subobject and holds a reference on the root signature. Returns false for subobjects it cannot copy.
    bool record(api::device *owner, uint64_t original, api::pipeline_layout root, uint32_t count,
                const api::pipeline_subobject *source, uint32_t pixel_index)
    {
        for (uint32_t i = 0; i < count; ++i)
            if (!keep(source[i]))
                return false;
        reinterpret_cast<IUnknown *>(root.handle)->AddRef();
        device = owner;
        handle = original;
        layout = root;
        pixel = pixel_index;
        return true;
    }

    const api::shader_desc &pixel_shader() const
    {
        return *static_cast<const api::shader_desc *>(items[pixel].data);
    }

    /// Creates a copy of the recorded pipeline whose pixel shader is `code`.
    api::pipeline create(const void *code, size_t size) const
    {
        auto copy = items;
        auto shader = pixel_shader();
        shader.code = code;
        shader.code_size = size;
        copy[pixel].data = &shader;
        api::pipeline alternate = {};
        if (!device->create_pipeline(layout, uint32_t(copy.size()), copy.data(), &alternate))
            return {};
        return alternate;
    }

private:
    const void *kept(const void *data, size_t size)
    {
        if (!data || !size)
            return data;
        storage.push_back(std::make_unique<uint8_t[]>(size));
        std::memcpy(storage.back().get(), data, size);
        return storage.back().get();
    }

    const char *kept(const char *text)
    {
        return text ? static_cast<const char *>(kept(text, std::strlen(text) + 1)) : nullptr;
    }

    bool keep(const api::pipeline_subobject &item)
    {
        auto copy = item;
        if (!item.data || !item.count) {
            items.push_back(copy);
            return true;
        }
        if (graphics_shader(item.type)) {
            if (item.count != 1)
                return false;
            auto shader = *static_cast<const api::shader_desc *>(item.data);
            shader.code = kept(shader.code, shader.code_size);
            shader.entry_point = kept(shader.entry_point);
            shader.spec_constant_ids = static_cast<const uint32_t *>(kept(shader.spec_constant_ids, shader.spec_constants * sizeof(uint32_t)));
            shader.spec_constant_values = static_cast<const uint32_t *>(kept(shader.spec_constant_values, shader.spec_constants * sizeof(uint32_t)));
            copy.data = const_cast<void *>(kept(&shader, sizeof(shader)));
            items.push_back(copy);
            return true;
        }
        const auto size = subobject_size(item.type);
        if (!size)
            return false;
        if (item.type == api::pipeline_subobject_type::input_layout) {
            std::vector<api::input_element> elements(static_cast<const api::input_element *>(item.data),
                                                     static_cast<const api::input_element *>(item.data) + item.count);
            for (auto &element : elements)
                element.semantic = kept(element.semantic);
            copy.data = const_cast<void *>(kept(elements.data(), elements.size() * size));
        } else {
            copy.data = const_cast<void *>(kept(item.data, item.count * size));
        }
        items.push_back(copy);
        return true;
    }
};
}
