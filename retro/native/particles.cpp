#include "particle_signature.hpp"
#include <d3d12.h>
#include <reshade.hpp>
#include "mod_order.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <vector>

namespace api = reshade::api;
using reshade::addon_event;
using type = api::pipeline_subobject_type;

namespace {
alignas(8) constexpr uint8_t key[16] = {0x9a, 0x8e, 0xb2, 0xc2, 0x54, 0x28, 0x49, 0xaa,
                                      0x87, 0x62, 0x4d, 0x0e, 0x55, 0x28, 0xa2, 0xc1};

struct Pipeline {
    api::device *device;
    uint64_t handle;
    D3D12_SHADING_RATE rate;
};

struct Bucket {
    SRWLOCK mutex = SRWLOCK_INIT;
    std::atomic<bool> used{false};
    std::vector<Pipeline> pipelines;
};

Bucket buckets[1024];
std::atomic<api::device *> active_device{nullptr};
std::atomic<unsigned> matched{0}, coarse{0}, fine{0}, restored{0}, discarded{0};
std::atomic_flag unsupported;

Bucket &bucket(uint64_t handle)
{
    return buckets[((handle >> 4) ^ (handle >> 14) ^ (handle >> 24)) % std::size(buckets)];
}

void disable_effects(api::effect_runtime *runtime)
{
    runtime->set_effects_state(false);
}

bool prevent_activation(api::effect_runtime *, bool enabled)
{
    return enabled;
}

bool particle_preset(api::effect_runtime *runtime)
{
    char path[1024];
    size_t length = sizeof(path);
    runtime->get_current_preset_path(path, &length);
    const std::string_view preset(path, length);
    return preset.substr(preset.find_last_of("\\/") + 1) == "Particles.ini";
}

void presented(api::effect_runtime *runtime)
{
    auto device = runtime->get_device();
    if (device->get_api() != api::device_api::d3d12)
        return;
    bool found = false, particles_only = false;
    runtime->enumerate_techniques("Foundry.fx", [&](api::effect_runtime *effects, api::effect_technique technique) {
        found = true;
        particles_only = !effects->get_technique_state(technique);
    });
    if (!found)
        particles_only = particle_preset(runtime);
    const bool enabled = particles_only && runtime->get_effects_state();
    const auto next = enabled ? device : nullptr;
    if (active_device.exchange(next) != next)
        reshade::log::message(reshade::log::level::info, enabled ? "vfx_enabled 1" : "vfx_enabled 0");
}

bool transparent(api::format format, const api::blend_desc &blend, const api::depth_stencil_desc &depth)
{
    const bool hdr = format == api::format::r11g11b10_float || format == api::format::r16g16b16a16_float;
    const auto destination = blend.dest_color_blend_factor[0];
    const bool alpha_or_additive = destination == api::blend_factor::one_minus_source_alpha || destination == api::blend_factor::one;
    return hdr && depth.depth_enable && !depth.depth_write_mask && !blend.logic_op_enable[0] && blend.blend_enable[0] &&
           blend.color_blend_op[0] == api::blend_op::add && blend.source_color_blend_factor[0] == api::blend_factor::one &&
           alpha_or_additive;
}

void initialized(api::device *device, api::pipeline_layout, uint32_t count, const api::pipeline_subobject *items,
                 api::pipeline pipeline)
{
    if (!pipeline.handle || !items || device->get_api() != api::device_api::d3d12)
        return;
    particles::Bytes vs, ps;
    const api::blend_desc *blend = nullptr;
    const api::depth_stencil_desc *depth = nullptr;
    auto format = api::format::unknown;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &item = items[i];
        if (!item.data)
            continue;
        if (item.type == type::render_target_formats) {
            if (item.count != 1)
                return;
            format = *static_cast<const api::format *>(item.data);
        }
        if (item.count != 1)
            continue;
        if (item.type == type::blend_state)
            blend = static_cast<const api::blend_desc *>(item.data);
        if (item.type == type::depth_stencil_state)
            depth = static_cast<const api::depth_stencil_desc *>(item.data);
        if (item.type == type::vertex_shader || item.type == type::pixel_shader) {
            const auto &shader = *static_cast<const api::shader_desc *>(item.data);
            if (!shader.code || shader.code_size > 1u << 20)
                return;
            (item.type == type::vertex_shader ? vs : ps) = {static_cast<const uint8_t *>(shader.code), shader.code_size};
        }
    }
    if (!blend || !depth || !transparent(format, *blend, *depth) || !particles::sprite(vs, ps))
        return;
    auto native = reinterpret_cast<ID3D12Device *>(device->get_native());
    D3D12_FEATURE_DATA_D3D12_OPTIONS6 caps = {};
    const auto result = native->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &caps, sizeof(caps));
    if (FAILED(result) || !caps.VariableShadingRateTier) {
        if (!unsupported.test_and_set())
            reshade::log::message(reshade::log::level::warning, "VRS unavailable. Keeping particles at full resolution.");
        return;
    }
    auto &slot = bucket(pipeline.handle);
    const bool large = caps.AdditionalShadingRatesSupported && !particles::flame(ps);
    const auto rate = large ? D3D12_SHADING_RATE_4X4 : D3D12_SHADING_RATE_2X2;
    AcquireSRWLockExclusive(&slot.mutex);
    slot.pipelines.push_back({device, pipeline.handle, rate});
    slot.used.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&slot.mutex);
    ++matched;
}

D3D12_SHADING_RATE lookup(api::command_list *commands, api::pipeline pipeline)
{
    auto &slot = bucket(pipeline.handle);
    if (!slot.used.load(std::memory_order_acquire))
        return D3D12_SHADING_RATE_1X1;
    const auto device = active_device.load();
    if (!device || commands->get_device() != device)
        return D3D12_SHADING_RATE_1X1;
    auto rate = D3D12_SHADING_RATE_1X1;
    AcquireSRWLockShared(&slot.mutex);
    for (const auto &entry : slot.pipelines)
        if (entry.device == device && entry.handle == pipeline.handle)
            rate = entry.rate;
    ReleaseSRWLockShared(&slot.mutex);
    return rate;
}

uint64_t current_rate(api::command_list *commands)
{
    uint64_t rate = 0;
    commands->get_private_data(key, &rate);
    return rate;
}

void apply(api::command_list *commands, D3D12_SHADING_RATE rate)
{
    const auto previous = current_rate(commands);
    if (rate == previous)
        return;
    auto native = reinterpret_cast<ID3D12GraphicsCommandList *>(commands->get_native());
    if (native->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT)
        return;
    ID3D12GraphicsCommandList5 *active = nullptr;
    if (FAILED(native->QueryInterface(IID_PPV_ARGS(&active))))
        return;
    active->RSSetShadingRate(rate, nullptr);
    active->Release();
    commands->set_private_data(key, rate);
    if (previous != D3D12_SHADING_RATE_1X1)
        ++restored;
    if (rate == D3D12_SHADING_RATE_1X1)
        return;
    const bool large = rate == D3D12_SHADING_RATE_4X4;
    if (++(large ? coarse : fine) == 1)
        reshade::log::message(reshade::log::level::info, large ? "vfx_rate 4x4" : "vfx_rate 2x2");
}

void bound(api::command_list *commands, api::pipeline_stage, api::pipeline pipeline)
{
    apply(commands, lookup(commands, pipeline));
}

void clear(api::command_list *commands)
{
    apply(commands, D3D12_SHADING_RATE_1X1);
}

void discard(api::command_list *commands)
{
    if (current_rate(commands) != D3D12_SHADING_RATE_1X1) {
        commands->set_private_data(key, 0);
        ++discarded;
    }
}

void remove(Bucket &slot, api::device *device, uint64_t handle)
{
    if (!slot.used.load(std::memory_order_acquire))
        return;
    AcquireSRWLockExclusive(&slot.mutex);
    std::erase_if(slot.pipelines, [=](const Pipeline &item) {
        return item.device == device && (!handle || handle == item.handle);
    });
    slot.used.store(!slot.pipelines.empty(), std::memory_order_release);
    ReleaseSRWLockExclusive(&slot.mutex);
}

void destroyed(api::device *device, api::pipeline pipeline)
{
    remove(bucket(pipeline.handle), device, pipeline.handle);
}

void released(api::device *device)
{
    for (auto &slot : buckets)
        remove(slot, device, 0);
    active_device.compare_exchange_strong(device, nullptr);
}
}

extern "C" __declspec(dllexport) void RetroSnapshot(const char *phase)
{
    char row[192];
    std::snprintf(row, sizeof(row), "retro_particles phase=%s enabled=%u matched=%u coarse=%u fine=%u restored=%u discarded=%u",
        phase, unsigned(active_device.load() != nullptr), matched.load(), coarse.load(), fine.load(), restored.load(), discarded.load());
    reshade::log::message(reshade::log::level::info, row);
}

extern "C" __declspec(dllexport) bool AddonInit(HMODULE addon, HMODULE host)
{
    if (!reshade::register_addon(addon, host))
        return false;
    const bool enabled = retro::enabled();
    reshade::log::message(reshade::log::level::info, enabled ? "retro_order particles=1" : "retro_order particles=0");
    if (!enabled) {
        reshade::register_event<addon_event::init_effect_runtime>(disable_effects);
        reshade::register_event<addon_event::reshade_set_effects_state>(prevent_activation);
        return true;
    }
    reshade::register_event<addon_event::reshade_present>(presented);
    reshade::register_event<addon_event::init_pipeline>(initialized);
    reshade::register_event<addon_event::bind_pipeline>(bound);
    reshade::register_event<addon_event::destroy_pipeline>(destroyed);
    reshade::register_event<addon_event::destroy_device>(released);
    reshade::register_event<addon_event::reset_command_list>(discard);
    reshade::register_event<addon_event::close_command_list>(clear);
    reshade::register_event<addon_event::destroy_command_list>(discard);
    return true;
}

extern "C" __declspec(dllexport) void AddonUninit(HMODULE addon, HMODULE)
{
    reshade::unregister_event<addon_event::init_effect_runtime>(disable_effects);
    reshade::unregister_event<addon_event::reshade_set_effects_state>(prevent_activation);
    reshade::unregister_event<addon_event::destroy_command_list>(discard);
    reshade::unregister_event<addon_event::close_command_list>(clear);
    reshade::unregister_event<addon_event::reset_command_list>(discard);
    reshade::unregister_event<addon_event::destroy_device>(released);
    reshade::unregister_event<addon_event::destroy_pipeline>(destroyed);
    reshade::unregister_event<addon_event::bind_pipeline>(bound);
    reshade::unregister_event<addon_event::init_pipeline>(initialized);
    reshade::unregister_event<addon_event::reshade_present>(presented);
    reshade::unregister_addon(addon);
}
