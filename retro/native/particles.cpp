#include "particle_signature.hpp"
#include "particle_update.hpp"
#include <d3d12.h>
#include <reshade.hpp>
#include "mod_order.hpp"
#include "mod_settings.hpp"
#include "dxc_runtime.hpp"
#include "hud_mode.hpp"
#include "particle_dither.hpp"
#include "pipeline_recipe.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace api = reshade::api;
using reshade::addon_event;

extern "C" uint64_t retro_resource_from_view(api::device *device, uint64_t view);
extern "C" void retro_resource_desc(api::device *device, uint64_t resource, api::resource_desc *desc);
extern "C" uint32_t retro_view_format(api::device *device, uint64_t view);
extern "C" uint64_t retro_uniform(api::effect_runtime *runtime, const char *effect, const char *name);
using type = api::pipeline_subobject_type;

namespace {
alignas(8) constexpr uint8_t key[16] = {0x9a, 0x8e, 0xb2, 0xc2, 0x54, 0x28, 0x49, 0xaa,
                                      0x87, 0x62, 0x4d, 0x0e, 0x55, 0x28, 0xa2, 0xc1};
alignas(8) constexpr uint8_t hidden_key[16] = {0x3c, 0x51, 0x0e, 0x7a, 0x92, 0x44, 0x4b, 0x18,
                                             0xa5, 0x6f, 0x21, 0xd3, 0x0b, 0x9e, 0x47, 0x62};
alignas(8) constexpr uint8_t state_key[16] = {0x2c, 0x84, 0x6d, 0xf1, 0x39, 0x0e, 0x4a, 0x77,
                                            0xb5, 0x1d, 0x93, 0x60, 0xca, 0x28, 0x5f, 0x0b};
alignas(8) constexpr uint8_t target_key[16] = {0x5e, 0x27, 0xc1, 0x93, 0x0f, 0x6a, 0x4d, 0x2b,
                                             0x91, 0x38, 0x7c, 0xe4, 0x16, 0xb0, 0x53, 0xa9};
constexpr uint64_t hidden_flag = 1, gui_flag = 2;

enum class Kind { effect, fire, water };
using particles::Pattern;
particles::Control controls[3];

particles::Control &control(Kind kind)
{
    return controls[static_cast<unsigned>(kind)];
}

unsigned cell_for(Kind kind)
{
    return control(kind).get().cell;
}

struct Recipe : retro::PipelineRecipe {
    bool additive = false, large_rates = false;
    Kind kind = Kind::effect;
    particles::Usage usage;

    bool wants(Pattern pattern) const { return usage.current(pattern) && control(kind).get() == pattern; }
};

struct Pipeline {
    api::device *device;
    uint64_t handle;
    D3D12_SHADING_RATE rate;
    api::pipeline alternate;
    bool hidden;
    bool gui = false;
    std::shared_ptr<Recipe> recipe{};
    Pattern applied{};
    Kind kind = Kind::effect;
    bool large_rates = false;
};

struct Retired {
    api::device *device;
    api::pipeline pipeline;
    uint64_t frame;
};

struct Binding {
    D3D12_SHADING_RATE rate = D3D12_SHADING_RATE_1X1;
    api::pipeline alternate = {};
    bool hidden = false;
    bool gui = false;
    Pattern applied{};
    Kind kind = Kind::effect;
};

struct Bucket {
    SRWLOCK mutex = SRWLOCK_INIT;
    std::atomic<bool> used{false};
    std::vector<Pipeline> pipelines;
};

Bucket buckets[1024];
std::atomic<api::device *> active_device{nullptr};
std::atomic<unsigned> distortions{0}, skipped_draws{0}, effects{0}, waters{0}, matched{0}, coarse{0}, fine{0}, restored{0}, discarded{0}, dithered{0}, undithered{0};
std::atomic_flag unsupported;
dxc::Patcher patcher;
bool patcher_ready = false;
SRWLOCK rejected_lock = SRWLOCK_INIT;
std::vector<uint64_t> rejected;
constexpr char settings_section[] = "RetroEffects";
constexpr unsigned default_fire_cell = 4, default_effect_cell = 8, default_water_cell = 8, default_opacity_floor = 25, retire_after_frames = 8;
constexpr unsigned default_transparency_grid = 50;
constexpr ULONGLONG summary_interval_ms = 60000;
struct Cells {
    unsigned fire, effect, water, floor, grid;
};
Cells ini_cells{};
std::atomic<bool> refresh_pending{false};
thread_local bool creating_alternate = false;
enum class Technique : uint8_t { as_preset, enabled, disabled };
std::atomic<bool> pixel_effects{true};
std::atomic<Technique> palette_dither{Technique::as_preset};
retro::SettingsPoll mod_settings;
std::atomic<unsigned> loading_fallbacks{0};
std::atomic<unsigned> rebuilds_waiting{0}, rebuilds_swapped{0};
std::atomic<uint64_t> frames{0};
std::atomic<ULONGLONG> next_summary{0};
SRWLOCK recipes_lock = SRWLOCK_INIT, retired_lock = SRWLOCK_INIT, device_lock = SRWLOCK_INIT;
std::vector<std::shared_ptr<Recipe>> recipes;
std::vector<Retired> retired;

struct TargetViews {
    api::device *device = nullptr;
    api::resource resource = {};
    api::resource_view rtv = {}, rtv_srgb = {};
};

struct GuiCopy {
    api::device *device = nullptr;
    api::resource texture = {};
    api::resource_view view = {};
    uint32_t width = 0, height = 0;
};

constexpr char before_gui_semantic[] = "RETRO_BEFORE_GUI";
std::atomic<hud::Mode> hud_mode{hud::default_mode};
std::atomic<api::effect_runtime *> hud_runtime{nullptr};
std::atomic<uint64_t> claimed_frame{0}, copied_frame{0};
std::atomic<unsigned> frame_mid_passes{0}, frame_present_passes{0}, gui_pipelines{0}, foreign_claims{0}, other_targets{0},
    presenting_claims{0}, claims_in_flight{0}, overlapped_presents{0}, released_targets{0};
std::atomic<size_t> cached_target_count{0};
std::atomic<bool> presenting{false};
constexpr auto claim_drain_limit = std::chrono::milliseconds(4);
std::atomic<DWORD> present_thread{0}, mid_frame_thread{0};
std::atomic<ULONGLONG> next_hud_summary{0};
std::atomic_flag gui_target_logged, other_target_logged;
SRWLOCK hud_lock = SRWLOCK_INIT;
std::vector<TargetViews> target_views;
GuiCopy gui_copy;
api::resource_view bound_gui_view = {};
hud::Ledger ledger, reported_ledger;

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

void destroy_retired(api::device *device, uint64_t before)
{
    std::vector<Retired> expired;
    AcquireSRWLockExclusive(&retired_lock);
    std::erase_if(retired, [&](const Retired &item) {
        const bool due = (!device || item.device == device) && item.frame < before;
        if (due)
            expired.push_back(item);
        return due;
    });
    ReleaseSRWLockExclusive(&retired_lock);
    for (const auto &item : expired)
        item.device->destroy_pipeline(item.pipeline);
}

void log_info(const char *message)
{
    reshade::log::message(reshade::log::level::info, message);
}

void summarize_queue()
{
    patcher.presented();
    if (patcher_ready)
        patcher.watch();
    const auto now = GetTickCount64();
    auto due = next_summary.load(std::memory_order_relaxed);
    if (!patcher_ready || now < due || !next_summary.compare_exchange_strong(due, now + summary_interval_ms))
        return;
    if (due)
        patcher.summarize();
}

void settle_hud(api::effect_runtime *runtime, bool enabled);
void poll_settings();

void settle_dither(api::effect_runtime *runtime)
{
    const auto wanted = palette_dither.load(std::memory_order_relaxed);
    if (wanted == Technique::as_preset)
        return;
    const bool enabled = wanted == Technique::enabled;
    runtime->enumerate_techniques("PaletteDither.fx", [&](api::effect_runtime *effects, api::effect_technique technique) {
        if (effects->get_technique_state(technique) != enabled)
            effects->set_technique_state(technique, enabled);
    });
}

void presented(api::effect_runtime *runtime)
{
    summarize_queue();
    poll_settings();
    const auto frame = ++frames;
    if (frame > retire_after_frames)
        destroy_retired(nullptr, frame - retire_after_frames);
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
    if (particles_only)
        settle_dither(runtime);
    const bool enabled = particles_only && runtime->get_effects_state();
    settle_hud(runtime, enabled);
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

bool water_surface(api::format format, const api::blend_desc &blend, const api::depth_stencil_desc &depth)
{
    const bool hdr = format == api::format::r11g11b10_float || format == api::format::r16g16b16a16_float;
    const auto source = blend.source_color_blend_factor[0], destination = blend.dest_color_blend_factor[0];
    const bool premultiplied_or_straight = source == api::blend_factor::one || source == api::blend_factor::source_alpha;
    const bool alpha_or_additive = destination == api::blend_factor::one_minus_source_alpha || destination == api::blend_factor::one;
    return hdr && depth.depth_enable && !blend.logic_op_enable[0] && blend.blend_enable[0] &&
           blend.color_blend_op[0] == api::blend_op::add && premultiplied_or_straight && alpha_or_additive;
}

void report_water(api::format format, const api::blend_desc &blend, const api::depth_stencil_desc &depth, bool accepted)
{
    const auto key = (uint64_t(1) << 63) | (uint64_t(accepted) << 62) | (uint64_t(format) << 32) |
                     (uint64_t(blend.source_color_blend_factor[0]) << 16) | (uint64_t(blend.dest_color_blend_factor[0]) << 8) |
                     (uint64_t(depth.depth_enable) << 1) | uint64_t(depth.depth_write_mask);
    AcquireSRWLockExclusive(&rejected_lock);
    const bool fresh = std::find(rejected.begin(), rejected.end(), key) == rejected.end();
    if (fresh)
        rejected.push_back(key);
    ReleaseSRWLockExclusive(&rejected_lock);
    if (!fresh)
        return;
    char row[160];
    std::snprintf(row, sizeof(row), "vfx_water accepted=%u format=%u blend=%u source=%u destination=%u depth=%u write=%u",
        unsigned(accepted), unsigned(format), unsigned(blend.blend_enable[0]), unsigned(blend.source_color_blend_factor[0]),
        unsigned(blend.dest_color_blend_factor[0]), unsigned(depth.depth_enable), unsigned(depth.depth_write_mask));
    reshade::log::message(reshade::log::level::info, row);
}

bool distortion(api::format format, const api::depth_stencil_desc &depth)
{
    return format == api::format::r16g16_float && depth.depth_enable && !depth.depth_write_mask;
}

void remember_distortion(api::device *device, api::pipeline pipeline)
{
    auto &slot = bucket(pipeline.handle);
    AcquireSRWLockExclusive(&slot.mutex);
    slot.pipelines.push_back({device, pipeline.handle, D3D12_SHADING_RATE_1X1, {}, true});
    slot.used.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&slot.mutex);
    if (++distortions == 1)
        reshade::log::message(reshade::log::level::info, "vfx_distortion hidden");
}

void remember_gui(api::device *device, api::pipeline pipeline)
{
    auto &slot = bucket(pipeline.handle);
    AcquireSRWLockExclusive(&slot.mutex);
    slot.pipelines.push_back({device, pipeline.handle, D3D12_SHADING_RATE_1X1, {}, false, true});
    slot.used.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&slot.mutex);
    if (++gui_pipelines == 1)
        log_info("retro_hud gui_pipeline found");
}

void report_rejected(api::format format, const api::blend_desc &blend, const api::depth_stencil_desc &depth)
{
    const auto key = (uint64_t(format) << 32) | (uint64_t(blend.blend_enable[0]) << 24) |
                     (uint64_t(blend.source_color_blend_factor[0]) << 16) | (uint64_t(blend.dest_color_blend_factor[0]) << 8) |
                     (uint64_t(depth.depth_enable) << 1) | uint64_t(depth.depth_write_mask);
    AcquireSRWLockExclusive(&rejected_lock);
    const bool fresh = std::find(rejected.begin(), rejected.end(), key) == rejected.end();
    if (fresh)
        rejected.push_back(key);
    ReleaseSRWLockExclusive(&rejected_lock);
    if (!fresh)
        return;
    char row[160];
    std::snprintf(row, sizeof(row), "vfx_rejected format=%u blend=%u source=%u destination=%u depth=%u write=%u",
        unsigned(format), unsigned(blend.blend_enable[0]), unsigned(blend.source_color_blend_factor[0]),
        unsigned(blend.dest_color_blend_factor[0]), unsigned(depth.depth_enable), unsigned(depth.depth_write_mask));
    reshade::log::message(reshade::log::level::info, row);
}

D3D12_SHADING_RATE native_rate(unsigned size)
{
    if (size == 4)
        return D3D12_SHADING_RATE_4X4;
    return size == 2 ? D3D12_SHADING_RATE_2X2 : D3D12_SHADING_RATE_1X1;
}

std::shared_ptr<Recipe> remember_recipe(api::device *device, uint64_t handle, api::pipeline_layout layout, uint32_t count,
                                        const api::pipeline_subobject *items, uint32_t pixel, bool additive, Kind kind,
                                        bool large_rates)
{
    if (!patcher_ready || pixel == count || !layout.handle)
        return nullptr;
    auto recipe = std::make_shared<Recipe>();
    if (!recipe->record(device, handle, layout, count, items, pixel))
        return nullptr;
    recipe->additive = additive;
    recipe->kind = kind;
    recipe->large_rates = large_rates;
    AcquireSRWLockExclusive(&recipes_lock);
    recipes.push_back(recipe);
    ReleaseSRWLockExclusive(&recipes_lock);
    return recipe;
}

bool recorded(const std::shared_ptr<Recipe> &recipe)
{
    AcquireSRWLockShared(&recipes_lock);
    const bool found = std::find(recipes.begin(), recipes.end(), recipe) != recipes.end();
    ReleaseSRWLockShared(&recipes_lock);
    return found;
}

bool swap_alternate(const std::shared_ptr<Recipe> &recipe, api::pipeline alternate, unsigned rate, Pattern pattern)
{
    auto &slot = bucket(recipe->handle);
    api::pipeline previous = {};
    bool found = false;
    AcquireSRWLockShared(&recipes_lock);
    AcquireSRWLockExclusive(&slot.mutex);
    for (auto &entry : slot.pipelines)
        if (entry.recipe == recipe && recipe->wants(pattern)) {
            previous = entry.alternate;
            entry.alternate = alternate;
            entry.rate = native_rate(rate);
            const bool complete = alternate.handle || !pattern.needs_shader(rate);
            entry.applied = complete ? pattern : Pattern{};
            found = true;
        }
    ReleaseSRWLockExclusive(&slot.mutex);
    ReleaseSRWLockShared(&recipes_lock);
    if (!found) {
        if (alternate.handle)
            recipe->device->destroy_pipeline(alternate);
        return false;
    }
    if (previous.handle) {
        AcquireSRWLockExclusive(&retired_lock);
        retired.push_back({recipe->device, previous, frames.load()});
        ReleaseSRWLockExclusive(&retired_lock);
    }
    return true;
}

void settle_rebuild(bool swapped)
{
    if (swapped)
        ++rebuilds_swapped;
    const bool last = --rebuilds_waiting == 0;
    if (!last)
        return;
    const auto count = rebuilds_swapped.exchange(0);
    if (!count)
        return;
    char row[64];
    std::snprintf(row, sizeof(row), "retro_dither rebuilt pipelines=%u", count);
    log_info(row);
}

bool install(const std::shared_ptr<Recipe> &recipe, Pattern pattern, unsigned rate, const dxc::Shader &patched)
{
    if (!recorded(recipe))
        return false;
    api::pipeline alternate = {};
    if (patched) {
        creating_alternate = true;
        alternate = recipe->create(patched->data(), patched->size());
        creating_alternate = false;
        if (!alternate.handle)
            reshade::log::message(reshade::log::level::error, "Dithered particle pipeline creation failed");
    }
    if (!swap_alternate(recipe, alternate, rate, pattern))
        return false;
    if (!alternate.handle)
        ++undithered;
    else if (++dithered == 1)
        log_info("vfx_dither screen-door");
    return true;
}

void publish_screen_door(const std::shared_ptr<Recipe> &recipe, Pattern pattern, unsigned rate, const dxc::Shader &patched,
                         bool visible)
{
    AcquireSRWLockShared(&device_lock);
    const bool swapped = !patcher.stopped() && recipe->wants(pattern) && install(recipe, pattern, rate, patched);
    ReleaseSRWLockShared(&device_lock);
    if (visible)
        settle_rebuild(swapped);
}

void request_screen_door(const std::shared_ptr<Recipe> &recipe, Pattern pattern, bool visible)
{
    const auto rate = dither::shading_rate(pattern.cell, recipe->large_rates);
    if (visible)
        ++rebuilds_waiting;
    if (!pattern.needs_shader(rate)) {
        publish_screen_door(recipe, pattern, rate, {}, visible);
        return;
    }
    const auto mode = recipe->additive ? dither::Mode::additive : dither::Mode::premultiplied;
    const auto patch_cell = dither::patch_cell(pattern.cell, rate);
    const auto &shader = recipe->pixel_shader();
    const bool queued = patcher.request(
        shader.code, shader.code_size, dither::variant(mode, pattern.cell, rate, pattern.floor, pattern.grid),
        [=](std::string_view text) { return dither::patch(text, mode, patch_cell, pattern.floor, pattern.grid); },
        [=](const dxc::Shader &patched) { publish_screen_door(recipe, pattern, rate, patched, visible); },
        visible, [=] { return recipe->wants(pattern); });
    if (queued)
        return;
    recipe->usage.cancel(pattern);
    ++undithered;
    if (visible)
        settle_rebuild(false);
}

void refresh_visible()
{
    if (!pixel_effects.load() || !refresh_pending.exchange(false))
        return;
    if (!patcher.accepting()) {
        refresh_pending.store(!patcher.stopped());
        return;
    }
    const auto frame = frames.load();
    std::vector<std::pair<std::shared_ptr<Recipe>, Pattern>> pending;
    AcquireSRWLockShared(&recipes_lock);
    for (const auto &recipe : recipes) {
        if (!recipe->usage.recent(frame))
            continue;
        const auto pattern = control(recipe->kind).get();
        if (recipe->usage.request(pattern))
            pending.emplace_back(recipe, pattern);
    }
    ReleaseSRWLockShared(&recipes_lock);
    if (pending.empty())
        return;
    ++rebuilds_waiting;
    for (const auto &[recipe, pattern] : pending)
        request_screen_door(recipe, pattern, true);
    settle_rebuild(false);
}

void log_cells(const char *event)
{
    const auto effect = control(Kind::effect).get();
    char row[192];
    std::snprintf(row, sizeof(row),
                  "retro_dither %s fire_cell=%u effect_cell=%u water_cell=%u opacity_floor=%u transparency_grid=%u",
                  event, cell_for(Kind::fire), unsigned(effect.cell), cell_for(Kind::water), unsigned(effect.floor), unsigned(effect.grid));
    log_info(row);
}

void report_bind(Kind kind, Pattern pattern)
{
    if (!control(kind).first_bind(pattern))
        return;
    const auto name = kind == Kind::fire ? "fire" : kind == Kind::water ? "water" : "effect";
    char row[192];
    std::snprintf(row, sizeof(row), "retro_dither applied kind=%s cell=%u opacity_floor=%u transparency_grid=%u first_bind_ms=%lu",
                  name, unsigned(pattern.cell), unsigned(pattern.floor), unsigned(pattern.grid), GetTickCount() - pattern.since);
    log_info(row);
}

unsigned configured_cell(const char *key, unsigned fallback)
{
    int value = int(fallback);
    if (!reshade::get_config_value(nullptr, settings_section, key, value))
        reshade::set_config_value(nullptr, settings_section, key, value);
    return dither::clamped_cell(value);
}

unsigned configured_percent(const char *key, unsigned fallback, unsigned limit)
{
    int value = int(fallback);
    if (!reshade::get_config_value(nullptr, settings_section, key, value))
        reshade::set_config_value(nullptr, settings_section, key, value);
    return unsigned(std::clamp(value, 0, int(limit)));
}

const char *technique_name(Technique technique)
{
    if (technique == Technique::as_preset)
        return "preset";
    return technique == Technique::enabled ? "1" : "0";
}

void log_settings(const char *event, bool found)
{
    char row[128];
    std::snprintf(row, sizeof(row), "retro_settings %s source=%s pixel_effects=%u palette_dither=%s", event,
                  found ? "mod_options" : "ini", unsigned(pixel_effects.load()), technique_name(palette_dither.load()));
    log_info(row);
}

void apply_settings(const retro::ModSettings &settings, bool live)
{
    const auto fire = settings.fire_cell ? dither::clamped_cell(*settings.fire_cell) : ini_cells.fire;
    const auto effect = settings.effect_cell ? dither::clamped_cell(*settings.effect_cell) : ini_cells.effect;
    const auto water = settings.water_cell ? dither::clamped_cell(*settings.water_cell) : ini_cells.water;
    const auto floor = settings.opacity_floor ? std::min(*settings.opacity_floor, dither::floor_limit) : ini_cells.floor;
    const auto grid = std::min(settings.transparency_grid.value_or(ini_cells.grid), dither::full_grid);
    const auto technique = !settings.dither ? Technique::as_preset : *settings.dither ? Technique::enabled : Technique::disabled;
    const bool effects = settings.effects.value_or(true);
    const bool effects_changed = pixel_effects.exchange(effects) != effects;
    const bool technique_changed = palette_dither.exchange(technique) != technique;
    if (!live || effects_changed || technique_changed)
        log_settings(live ? "changed" : "configured", settings.found);
    const auto now = live ? std::max(1ul, GetTickCount()) : 0;
    AcquireSRWLockExclusive(&recipes_lock);
    const bool fire_changed = control(Kind::fire).change(fire, floor, grid, now);
    const bool effect_changed = control(Kind::effect).change(effect, floor, grid, now);
    const bool water_changed = control(Kind::water).change(water, 0, grid, now);
    ReleaseSRWLockExclusive(&recipes_lock);
    if (!live || !(fire_changed || effect_changed || water_changed))
        return;
    log_cells("cells");
    refresh_pending.store(true);
}

void poll_settings()
{
    mod_settings.tick(retro::effect_settings_poll_ms);
    retro::ModSettings settings;
    if (mod_settings.take(settings))
        apply_settings(settings, true);
    refresh_visible();
}

void initialized(api::device *device, api::pipeline_layout layout, uint32_t count, const api::pipeline_subobject *items,
                 api::pipeline pipeline)
{
    if (creating_alternate)
        return;
    patcher.busy();
    if (!pipeline.handle || !items || device->get_api() != api::device_api::d3d12)
        return;
    particles::Bytes vs, ps;
    const api::blend_desc *blend = nullptr;
    const api::depth_stencil_desc *depth = nullptr;
    auto format = api::format::unknown;
    uint32_t pixel = count;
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
            if (item.type == type::pixel_shader)
                pixel = i;
        }
    }
    if (particles::gui(ps)) {
        remember_gui(device, pipeline);
        return;
    }
    if (!blend || !depth)
        return;
    const bool sprite = particles::sprite(vs, ps);
    const bool effect = sprite || particles::unlit_effect(vs, ps);
    const bool water = !effect && particles::lit_surface(vs, ps);
    if (!effect && !water)
        return;
    if (distortion(format, *depth)) {
        remember_distortion(device, pipeline);
        return;
    }
    if (water) {
        const bool accepted = water_surface(format, *blend, *depth);
        report_water(format, *blend, *depth, accepted);
        if (!accepted)
            return;
    } else if (!transparent(format, *blend, *depth)) {
        report_rejected(format, *blend, *depth);
        return;
    }
    auto native = reinterpret_cast<ID3D12Device *>(device->get_native());
    D3D12_FEATURE_DATA_D3D12_OPTIONS6 caps = {};
    const auto result = native->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &caps, sizeof(caps));
    if (FAILED(result) || !caps.VariableShadingRateTier) {
        if (!unsupported.test_and_set())
            reshade::log::message(reshade::log::level::warning, "VRS unavailable. Keeping particles at full resolution.");
        return;
    }
    auto &slot = bucket(pipeline.handle);
    const auto kind = water ? Kind::water : particles::flame(ps) ? Kind::fire : Kind::effect;
    const bool large_rates = caps.AdditionalShadingRatesSupported;
    const bool additive = blend->dest_color_blend_factor[0] == api::blend_factor::one;
    const bool straight = blend->source_color_blend_factor[0] == api::blend_factor::source_alpha;
    const auto pattern = control(kind).get();
    const auto rate = dither::shading_rate(pattern.cell, large_rates);
    const auto recipe = straight ? nullptr : remember_recipe(device, pipeline.handle, layout, count, items, pixel, additive, kind, large_rates);
    const bool warm_up = recipe && !pattern.edited_within(GetTickCount(), dxc::quiet_after_ms);
    if (warm_up)
        recipe->usage.request(pattern);
    AcquireSRWLockExclusive(&slot.mutex);
    slot.pipelines.push_back({device, pipeline.handle, native_rate(rate), {}, false, false, recipe, {}, kind, large_rates});
    slot.used.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&slot.mutex);
    ++(water ? waters : sprite ? matched : effects);
    if (warm_up)
        request_screen_door(recipe, pattern, false);
    else if (!recipe && (straight || patcher_ready))
        ++undithered;
}

bool tracking_state = false;

enum class Root : uint8_t { none, table, constant_buffer, shader_resource, unordered_access, constants };

struct RootArgument {
    Root kind = Root::none;
    uint64_t value = 0;
    std::vector<uint32_t> constants;
};

struct GraphicsState {
    api::pipeline_layout layout = {};
    std::vector<RootArgument> arguments;
    api::pipeline pipeline = {};
    std::vector<api::resource_view> targets;
    api::resource_view depth = {};
    std::vector<api::viewport> viewports;
    std::vector<api::rect> scissors;
    std::vector<std::pair<api::dynamic_state, uint32_t>> dynamic;
};

GraphicsState *graphics_state(api::command_list *commands)
{
    uint64_t pointer = 0;
    commands->get_private_data(state_key, &pointer);
    if (pointer)
        return reinterpret_cast<GraphicsState *>(pointer);
    auto state = new GraphicsState;
    commands->set_private_data(state_key, reinterpret_cast<uint64_t>(state));
    return state;
}

RootArgument &root_argument(GraphicsState &state, api::pipeline_layout layout, uint32_t param)
{
    if (layout != state.layout) {
        state.layout = layout;
        state.arguments.clear();
    }
    if (state.arguments.size() <= param)
        state.arguments.resize(param + 1);
    return state.arguments[param];
}

bool graphics_stages(api::shader_stage stages)
{
    return (stages & api::shader_stage::all_graphics) != 0;
}

void state_tables(api::command_list *commands, api::shader_stage stages, api::pipeline_layout layout, uint32_t first,
                  uint32_t count, const api::descriptor_table *tables, uint32_t, const uint32_t *)
{
    if (!graphics_stages(stages))
        return;
    auto &state = *graphics_state(commands);
    if (layout != state.layout) {
        state.layout = layout;
        state.arguments.clear();
    }
    for (uint32_t i = 0; i < count; ++i) {
        auto &argument = root_argument(state, layout, first + i);
        argument.kind = Root::table;
        argument.value = tables[i].handle;
    }
}

void state_constants(api::command_list *commands, api::shader_stage stages, api::pipeline_layout layout, uint32_t param,
                     uint32_t first, uint32_t count, const void *values)
{
    if (!graphics_stages(stages))
        return;
    auto &argument = root_argument(*graphics_state(commands), layout, param);
    argument.kind = Root::constants;
    if (argument.constants.size() < first + count)
        argument.constants.resize(first + count);
    std::memcpy(argument.constants.data() + first, values, count * sizeof(uint32_t));
}

void state_descriptors(api::command_list *commands, api::shader_stage stages, api::pipeline_layout layout, uint32_t param,
                       const api::descriptor_table_update &update)
{
    if (!graphics_stages(stages) || update.count != 1 || !update.descriptors)
        return;
    auto &argument = root_argument(*graphics_state(commands), layout, param);
    if (update.type == api::descriptor_type::constant_buffer) {
        const auto &range = *static_cast<const api::buffer_range *>(update.descriptors);
        argument.kind = Root::constant_buffer;
        argument.value = reinterpret_cast<ID3D12Resource *>(range.buffer.handle)->GetGPUVirtualAddress() + range.offset;
        return;
    }
    const bool shader_resource = update.type == api::descriptor_type::buffer_shader_resource_view ||
                                 update.type == api::descriptor_type::acceleration_structure;
    if (!shader_resource && update.type != api::descriptor_type::buffer_unordered_access_view)
        return;
    argument.kind = shader_resource ? Root::shader_resource : Root::unordered_access;
    argument.value = *static_cast<const D3D12_GPU_VIRTUAL_ADDRESS *>(update.descriptors);
}

void state_pipeline_states(api::command_list *commands, uint32_t count, const api::dynamic_state *states, const uint32_t *values)
{
    auto &dynamic = graphics_state(commands)->dynamic;
    for (uint32_t i = 0; i < count; ++i) {
        const auto known = std::find_if(dynamic.begin(), dynamic.end(), [&](const auto &entry) { return entry.first == states[i]; });
        if (known == dynamic.end())
            dynamic.emplace_back(states[i], values[i]);
        else
            known->second = values[i];
    }
}

void state_viewports(api::command_list *commands, uint32_t first, uint32_t count, const api::viewport *viewports)
{
    auto &stored = graphics_state(commands)->viewports;
    if (stored.size() < first + count)
        stored.resize(first + count);
    std::copy_n(viewports, count, stored.begin() + first);
}

void state_scissors(api::command_list *commands, uint32_t first, uint32_t count, const api::rect *rects)
{
    auto &stored = graphics_state(commands)->scissors;
    if (stored.size() < first + count)
        stored.resize(first + count);
    std::copy_n(rects, count, stored.begin() + first);
}

bool state_render_pass(api::command_list *commands, uint32_t count, const api::render_pass_render_target_desc *targets,
                       const api::render_pass_depth_stencil_desc *depth, api::render_pass_flags)
{
    auto &state = *graphics_state(commands);
    state.targets.clear();
    for (uint32_t i = 0; i < count; ++i)
        state.targets.push_back(targets[i].view);
    state.depth = depth ? depth->view : api::resource_view{};
    return false;
}

void state_targets(api::command_list *commands, uint32_t count, const api::resource_view *views, api::resource_view depth)
{
    auto &state = *graphics_state(commands);
    state.targets.assign(views, views + count);
    state.depth = depth;
}

void state_reset(api::command_list *commands)
{
    uint64_t pointer = 0;
    commands->get_private_data(state_key, &pointer);
    if (pointer)
        *reinterpret_cast<GraphicsState *>(pointer) = {};
}

void state_destroyed(api::command_list *commands)
{
    uint64_t pointer = 0;
    commands->get_private_data(state_key, &pointer);
    commands->set_private_data(state_key, 0);
    delete reinterpret_cast<GraphicsState *>(pointer);
}

void restore_state(api::command_list *commands)
{
    const auto &state = *graphics_state(commands);
    auto native = reinterpret_cast<ID3D12GraphicsCommandList *>(commands->get_native());
    const auto graphics = api::shader_stage::all_graphics;
    if (state.layout.handle)
        commands->bind_descriptor_tables(graphics, state.layout, 0, 0, nullptr);
    for (uint32_t param = 0; param < state.arguments.size(); ++param) {
        const auto &argument = state.arguments[param];
        if (argument.kind == Root::table) {
            const api::descriptor_table table = {argument.value};
            commands->bind_descriptor_tables(graphics, state.layout, param, 1, &table);
        } else if (argument.kind == Root::constant_buffer) {
            native->SetGraphicsRootConstantBufferView(param, argument.value);
        } else if (argument.kind == Root::shader_resource) {
            native->SetGraphicsRootShaderResourceView(param, argument.value);
        } else if (argument.kind == Root::unordered_access) {
            native->SetGraphicsRootUnorderedAccessView(param, argument.value);
        } else if (argument.kind == Root::constants) {
            native->SetGraphicsRoot32BitConstants(param, UINT(argument.constants.size()), argument.constants.data(), 0);
        }
    }
    if (state.pipeline.handle)
        commands->bind_pipeline(api::pipeline_stage::all, state.pipeline);
    for (const auto &[dynamic_state, value] : state.dynamic)
        commands->bind_pipeline_state(dynamic_state, value);
    commands->bind_render_targets_and_depth_stencil(uint32_t(state.targets.size()), state.targets.data(), state.depth);
    if (!state.viewports.empty())
        commands->bind_viewports(0, uint32_t(state.viewports.size()), state.viewports.data());
    if (!state.scissors.empty())
        commands->bind_scissor_rects(0, uint32_t(state.scissors.size()), state.scissors.data());
}

void register_state_tracking()
{
    reshade::register_event<addon_event::bind_descriptor_tables>(state_tables);
    reshade::register_event<addon_event::push_constants>(state_constants);
    reshade::register_event<addon_event::push_descriptors>(state_descriptors);
    reshade::register_event<addon_event::bind_pipeline_states>(state_pipeline_states);
    reshade::register_event<addon_event::bind_viewports>(state_viewports);
    reshade::register_event<addon_event::bind_scissor_rects>(state_scissors);
    reshade::register_event<addon_event::bind_render_targets_and_depth_stencil>(state_targets);
    reshade::register_event<addon_event::begin_render_pass>(state_render_pass);
    reshade::register_event<addon_event::reset_command_list>(state_reset);
    reshade::register_event<addon_event::destroy_command_list>(state_destroyed);
}

void unregister_state_tracking()
{
    reshade::unregister_event<addon_event::destroy_command_list>(state_destroyed);
    reshade::unregister_event<addon_event::reset_command_list>(state_reset);
    reshade::unregister_event<addon_event::begin_render_pass>(state_render_pass);
    reshade::unregister_event<addon_event::bind_render_targets_and_depth_stencil>(state_targets);
    reshade::unregister_event<addon_event::bind_scissor_rects>(state_scissors);
    reshade::unregister_event<addon_event::bind_viewports>(state_viewports);
    reshade::unregister_event<addon_event::bind_pipeline_states>(state_pipeline_states);
    reshade::unregister_event<addon_event::push_descriptors>(state_descriptors);
    reshade::unregister_event<addon_event::push_constants>(state_constants);
    reshade::unregister_event<addon_event::bind_descriptor_tables>(state_tables);
}

bool hud_tracking()
{
    return hud_mode.load(std::memory_order_relaxed) != hud::Mode::dither && active_device.load(std::memory_order_relaxed);
}

void tracked_targets(api::command_list *commands, uint32_t count, const api::resource_view *views, api::resource_view)
{
    if (hud_tracking())
        commands->set_private_data(target_key, count && views ? views[0].handle : 0);
}

bool render_pass_began(api::command_list *commands, uint32_t count, const api::render_pass_render_target_desc *targets,
                       const api::render_pass_depth_stencil_desc *, api::render_pass_flags)
{
    if (hud_tracking())
        commands->set_private_data(target_key, count && targets ? targets[0].view.handle : 0);
    return false;
}

void log_target(std::atomic_flag &logged, const char *kind, api::device *device, api::resource target, uint64_t view)
{
    if (logged.test_and_set())
        return;
    api::resource_desc desc;
    retro_resource_desc(device, target.handle, &desc);
    const auto view_format = retro_view_format(device, view);
    char row[160];
    std::snprintf(row, sizeof(row), "retro_hud target=%s format=%u view_format=%u size=%ux%u samples=%u", kind,
                  unsigned(desc.texture.format), unsigned(view_format), desc.texture.width, desc.texture.height,
                  unsigned(desc.texture.samples));
    log_info(row);
}

TargetViews views_for(api::device *device, api::resource target)
{
    TargetViews found;
    AcquireSRWLockShared(&hud_lock);
    for (const auto &entry : target_views)
        if (entry.device == device && entry.resource == target)
            found = entry;
    ReleaseSRWLockShared(&hud_lock);
    if (found.rtv.handle)
        return found;
    api::resource_desc desc;
    retro_resource_desc(device, target.handle, &desc);
    const auto format = desc.texture.format;
    TargetViews created{device, target};
    const auto usage = api::resource_usage::render_target;
    if (!device->create_resource_view(target, usage, api::resource_view_desc(api::format_to_default_typed(format, 0)), &created.rtv))
        return {};
    const bool typeless = api::format_to_typeless(format) == format;
    const api::resource_view_desc srgb(api::format_to_default_typed(format, 1));
    if (!typeless || !device->create_resource_view(target, usage, srgb, &created.rtv_srgb))
        created.rtv_srgb = created.rtv;
    AcquireSRWLockExclusive(&hud_lock);
    target_views.push_back(created);
    cached_target_count.store(target_views.size());
    ReleaseSRWLockExclusive(&hud_lock);
    return created;
}

bool copy_for(api::device *device, const api::resource_desc &source, GuiCopy &copy)
{
    AcquireSRWLockShared(&hud_lock);
    copy = gui_copy;
    ReleaseSRWLockShared(&hud_lock);
    if (copy.texture.handle)
        return copy.device == device && copy.width == source.texture.width && copy.height == source.texture.height;
    const auto format = source.texture.format;
    const api::resource_desc desc(source.texture.width, source.texture.height, 1, 1, api::format_to_typeless(format), 1,
                                  api::memory_heap::default_, api::resource_usage::shader_resource | api::resource_usage::copy_dest);
    GuiCopy created{device, {}, {}, source.texture.width, source.texture.height};
    if (!device->create_resource(desc, nullptr, api::resource_usage::shader_resource, &created.texture))
        return false;
    const api::resource_view_desc view(api::format_to_default_typed(format, 0));
    if (!device->create_resource_view(created.texture, api::resource_usage::shader_resource, view, &created.view)) {
        device->destroy_resource(created.texture);
        return false;
    }
    AcquireSRWLockExclusive(&hud_lock);
    const bool raced = gui_copy.texture.handle != 0;
    if (!raced)
        gui_copy = created;
    ReleaseSRWLockExclusive(&hud_lock);
    if (raced) {
        device->destroy_resource_view(created.view);
        device->destroy_resource(created.texture);
        return false;
    }
    copy = created;
    return true;
}

void copy_before_gui(api::command_list *commands, api::resource target, uint64_t frame)
{
    auto device = commands->get_device();
    GuiCopy copy;
    api::resource_desc desc;
    retro_resource_desc(device, target.handle, &desc);
    if (!copy_for(device, desc, copy))
        return;
    const api::resource resources[2] = {target, copy.texture};
    const api::resource_usage drawing[2] = {api::resource_usage::render_target, api::resource_usage::shader_resource};
    const api::resource_usage copying[2] = {api::resource_usage::copy_source, api::resource_usage::copy_dest};
    commands->barrier(2, resources, drawing, copying);
    commands->copy_resource(target, copy.texture);
    commands->barrier(2, resources, copying, drawing);
    copied_frame.store(frame);
}

void render_before_gui(api::effect_runtime *runtime, api::command_list *commands, api::resource target)
{
    const auto views = views_for(commands->get_device(), target);
    if (!views.rtv.handle)
        return;
    mid_frame_thread.store(GetCurrentThreadId());
    runtime->render_effects(commands, views.rtv, views.rtv_srgb);
    mid_frame_thread.store(0);
    restore_state(commands);
}

void process_gui_frame(api::effect_runtime *runtime, api::command_list *commands, api::resource target, uint64_t view,
                       uint64_t frame)
{
    auto device = commands->get_device();
    log_target(gui_target_logged, "accepted", device, target, view);
    if (GetCurrentThreadId() != present_thread.load())
        ++foreign_claims;
    if (hud_mode.load() == hud::Mode::clean)
        render_before_gui(runtime, commands, target);
    else
        copy_before_gui(commands, target, frame);
}

bool gui_target(api::effect_runtime *runtime, api::device *device, api::resource target)
{
    api::resource_desc desc;
    retro_resource_desc(device, target.handle, &desc);
    uint32_t width = 0, height = 0;
    runtime->get_screenshot_width_and_height(&width, &height);
    const auto typeless = api::format_to_typeless(desc.texture.format);
    const bool eight_bit = typeless == api::format::r8g8b8a8_typeless || typeless == api::format::b8g8r8a8_typeless;
    return eight_bit && desc.texture.width == width && desc.texture.height == height && desc.texture.samples == 1;
}

void before_gui(api::command_list *commands)
{
    const auto mode = hud_mode.load(std::memory_order_relaxed);
    const auto frame = frames.load() + 1;
    if (mode == hud::Mode::dither || claimed_frame.load() == frame)
        return;
    if (!patcher.settled()) {
        ++loading_fallbacks;
        return;
    }
    uint64_t view = 0;
    commands->get_private_data(target_key, &view);
    const auto runtime = hud_runtime.load();
    auto device = commands->get_device();
    if (!view || !runtime || runtime->get_device() != device)
        return;
    const api::resource target = {retro_resource_from_view(device, view)};
    if (!gui_target(runtime, device, target)) {
        ++other_targets;
        log_target(other_target_logged, "other", device, target, view);
        return;
    }
    ++claims_in_flight;
    if (presenting.load()) {
        ++presenting_claims;
        --claims_in_flight;
        return;
    }
    auto claimed = claimed_frame.load();
    if (claimed != frame && claimed_frame.compare_exchange_strong(claimed, frame))
        process_gui_frame(runtime, commands, target, view, frame);
    --claims_in_flight;
}

void present_started(api::command_queue *, api::swapchain *, const api::rect *, const api::rect *, uint32_t, const api::rect *)
{
    presenting.store(true);
    const auto deadline = std::chrono::steady_clock::now() + claim_drain_limit;
    while (claims_in_flight.load()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            ++overlapped_presents;
            return;
        }
        SwitchToThread();
    }
}

void mask_gui(api::effect_runtime *runtime, bool at_present)
{
    const bool masked = at_present && hud_mode.load() == hud::Mode::palette && copied_frame.load() == frames.load() + 1;
    if (masked) {
        AcquireSRWLockShared(&hud_lock);
        const auto view = gui_copy.view;
        ReleaseSRWLockShared(&hud_lock);
        if (view != bound_gui_view) {
            runtime->update_texture_bindings(before_gui_semantic, view, view);
            bound_gui_view = view;
        }
    }
    const api::effect_uniform_variable variable = {retro_uniform(runtime, "PaletteDither.fx", "RetroGuiMask")};
    if (variable.handle)
        runtime->set_uniform_value_bool(variable, masked);
}

void began_effects(api::effect_runtime *runtime, api::command_list *, api::resource_view, api::resource_view)
{
    const bool mid_frame = mid_frame_thread.load() == GetCurrentThreadId();
    ++(mid_frame ? frame_mid_passes : frame_present_passes);
    mask_gui(runtime, !mid_frame);
}

void destroy_views(api::device *device, const std::vector<TargetViews> &dropped)
{
    for (const auto &entry : dropped) {
        if (entry.rtv_srgb != entry.rtv)
            device->destroy_resource_view(entry.rtv_srgb);
        device->destroy_resource_view(entry.rtv);
    }
}

void forget_targets(api::device *device)
{
    std::vector<TargetViews> dropped;
    GuiCopy copy;
    AcquireSRWLockExclusive(&hud_lock);
    std::erase_if(target_views, [&](const TargetViews &entry) {
        const bool match = entry.device == device;
        if (match)
            dropped.push_back(entry);
        return match;
    });
    cached_target_count.store(target_views.size());
    if (gui_copy.device == device)
        std::swap(copy, gui_copy);
    ReleaseSRWLockExclusive(&hud_lock);
    const auto runtime = hud_runtime.load();
    if (copy.view.handle && bound_gui_view == copy.view && runtime && runtime->get_device() == device) {
        runtime->update_texture_bindings(before_gui_semantic, {}, {});
        bound_gui_view = {};
    }
    if (copy.texture.handle) {
        device->destroy_resource_view(copy.view);
        device->destroy_resource(copy.texture);
    }
    destroy_views(device, dropped);
}

void target_released(api::device *device, api::resource resource)
{
    if (!cached_target_count.load(std::memory_order_relaxed))
        return;
    std::vector<TargetViews> dropped;
    AcquireSRWLockExclusive(&hud_lock);
    std::erase_if(target_views, [&](const TargetViews &entry) {
        const bool match = entry.device == device && entry.resource == resource;
        if (match)
            dropped.push_back(entry);
        return match;
    });
    cached_target_count.store(target_views.size());
    ReleaseSRWLockExclusive(&hud_lock);
    released_targets += static_cast<unsigned>(dropped.size());
    destroy_views(device, dropped);
}

void swapchain_destroyed(api::swapchain *swapchain, bool)
{
    forget_targets(swapchain->get_device());
}

void runtime_destroyed(api::effect_runtime *runtime)
{
    auto expected = runtime;
    if (hud_runtime.compare_exchange_strong(expected, nullptr))
        bound_gui_view = {};
}

void log_hud(const char *event)
{
    char row[96];
    std::snprintf(row, sizeof(row), "retro_hud %s mode=%s", event, hud::name(hud_mode.load()).data());
    log_info(row);
}

void settle_hud(api::effect_runtime *runtime, bool enabled)
{
    present_thread.store(GetCurrentThreadId());
    presenting.store(false);
    const auto mid_frame = frame_mid_passes.exchange(0), at_present = frame_present_passes.exchange(0);
    hud_runtime.store(enabled ? runtime : nullptr);
    if (!enabled)
        return;
    ledger.settle(mid_frame, at_present);
    const auto now = GetTickCount64();
    auto due = next_hud_summary.load();
    if (now < due || !next_hud_summary.compare_exchange_strong(due, now + summary_interval_ms) || !due)
        return;
    char row[320];
    std::snprintf(row, sizeof(row),
                  "retro_hud summary mode=%s frames=%llu mid_frame=%llu present=%llu unprocessed=%llu doubled=%llu "
                  "foreign=%u other_targets=%u presenting=%u overlapped=%u released_targets=%u loading=%u",
                  hud::name(hud_mode.load()).data(), ledger.frames - reported_ledger.frames,
                  ledger.mid_frame - reported_ledger.mid_frame, ledger.present - reported_ledger.present,
                  ledger.unprocessed - reported_ledger.unprocessed, ledger.doubled - reported_ledger.doubled,
                  foreign_claims.exchange(0), other_targets.exchange(0), presenting_claims.exchange(0),
                  overlapped_presents.exchange(0), released_targets.exchange(0), loading_fallbacks.exchange(0));
    log_info(row);
    reported_ledger = ledger;
}

hud::Mode configured_hud()
{
    char text[32] = {};
    size_t length = sizeof(text);
    auto mode = hud::default_mode;
    if (!reshade::get_config_value(nullptr, settings_section, "HudMode", text, &length))
        reshade::set_config_value(nullptr, settings_section, "HudMode", hud::name(mode).data());
    else if (!hud::parse(std::string_view(text, strnlen(text, sizeof(text))), mode))
        log_info("retro_hud invalid HudMode, using dither");
    return mode;
}

Binding lookup(api::command_list *commands, api::pipeline pipeline, bool binds_whole_pipeline)
{
    auto &slot = bucket(pipeline.handle);
    if (!slot.used.load(std::memory_order_acquire))
        return {};
    const auto device = active_device.load();
    if (!device || commands->get_device() != device)
        return {};
    Binding binding;
    const bool enabled = pixel_effects.load(std::memory_order_relaxed);
    AcquireSRWLockShared(&slot.mutex);
    for (const auto &entry : slot.pipelines) {
        if (entry.device != device || entry.handle != pipeline.handle)
            continue;
        binding.gui = entry.gui;
        if (!enabled)
            break;
        binding = {entry.rate, entry.alternate, entry.hidden, entry.gui, entry.applied, entry.kind};
        if (entry.hidden || entry.gui)
            break;
        const auto target = control(entry.kind).get();
        if (!entry.recipe)
            binding.rate = native_rate(dither::shading_rate(target.cell, entry.large_rates));
        else if (binds_whole_pipeline) {
            entry.recipe->usage.mark_bound(frames.load(std::memory_order_relaxed));
            if (!entry.recipe->usage.current(target))
                refresh_pending.store(true, std::memory_order_relaxed);
        }
        break;
    }
    ReleaseSRWLockShared(&slot.mutex);
    return binding;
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

void bound(api::command_list *commands, api::pipeline_stage stages, api::pipeline pipeline)
{
    const bool binds_whole_pipeline = stages == api::pipeline_stage::all || stages == api::pipeline_stage::all_graphics;
    const auto binding = lookup(commands, pipeline, binds_whole_pipeline);
    apply(commands, binding.rate);
    if (binding.alternate.handle && binds_whole_pipeline)
        commands->bind_pipeline(api::pipeline_stage::all, binding.alternate);
    if (binding.applied.since && binds_whole_pipeline)
        report_bind(binding.kind, binding.applied);
    if (tracking_state && stages == api::pipeline_stage::all)
        graphics_state(commands)->pipeline = binding.alternate.handle ? binding.alternate : pipeline;
    if (!binds_whole_pipeline && stages != api::pipeline_stage::pixel_shader)
        return;
    uint64_t was_hidden = 0;
    commands->get_private_data(hidden_key, &was_hidden);
    const uint64_t flags = (binding.hidden ? hidden_flag : 0) | (binding.gui ? gui_flag : 0);
    if (was_hidden != flags)
        commands->set_private_data(hidden_key, flags);
}

bool hidden(api::command_list *commands)
{
    uint64_t value = 0;
    commands->get_private_data(hidden_key, &value);
    if (!value)
        return false;
    if (value & gui_flag)
        before_gui(commands);
    if (!(value & hidden_flag))
        return false;
    ++skipped_draws;
    return true;
}

bool drawn(api::command_list *commands, uint32_t, uint32_t, uint32_t, uint32_t)
{
    return hidden(commands);
}

bool drawn_indexed(api::command_list *commands, uint32_t, uint32_t, uint32_t, int32_t, uint32_t)
{
    return hidden(commands);
}

bool drawn_indirect(api::command_list *commands, api::indirect_command type, api::resource, uint64_t, uint32_t, uint32_t)
{
    return type != api::indirect_command::dispatch && hidden(commands);
}

void clear(api::command_list *commands)
{
    apply(commands, D3D12_SHADING_RATE_1X1);
}

void discard(api::command_list *commands)
{
    commands->set_private_data(hidden_key, 0);
    commands->set_private_data(target_key, 0);
    if (current_rate(commands) != D3D12_SHADING_RATE_1X1) {
        commands->set_private_data(key, 0);
        ++discarded;
    }
}

void remove(Bucket &slot, api::device *device, uint64_t handle)
{
    if (!slot.used.load(std::memory_order_acquire))
        return;
    std::vector<Pipeline> removed;
    AcquireSRWLockExclusive(&slot.mutex);
    std::erase_if(slot.pipelines, [&](const Pipeline &item) {
        const bool match = item.device == device && (!handle || handle == item.handle);
        if (match && (item.alternate.handle || item.recipe))
            removed.push_back(item);
        return match;
    });
    slot.used.store(!slot.pipelines.empty(), std::memory_order_release);
    ReleaseSRWLockExclusive(&slot.mutex);
    for (const auto &item : removed)
        if (item.alternate.handle)
            item.device->destroy_pipeline(item.alternate);
}

void forget_recipes(api::device *device, uint64_t handle)
{
    std::vector<std::shared_ptr<Recipe>> forgotten;
    AcquireSRWLockExclusive(&recipes_lock);
    std::erase_if(recipes, [&](const std::shared_ptr<Recipe> &recipe) {
        const bool match = recipe->device == device && (!handle || handle == recipe->handle);
        if (match) {
            recipe->usage.forget();
            forgotten.push_back(recipe);
        }
        return match;
    });
    ReleaseSRWLockExclusive(&recipes_lock);
}

void destroyed(api::device *device, api::pipeline pipeline)
{
    forget_recipes(device, pipeline.handle);
    remove(bucket(pipeline.handle), device, pipeline.handle);
}

void released(api::device *device)
{
    AcquireSRWLockExclusive(&device_lock);
    forget_recipes(device, 0);
    for (auto &slot : buckets)
        remove(slot, device, 0);
    destroy_retired(device, UINT64_MAX);
    ReleaseSRWLockExclusive(&device_lock);
    forget_targets(device);
    active_device.compare_exchange_strong(device, nullptr);
}
}

extern "C" __declspec(dllexport) void RetroSnapshot(const char *phase)
{
    const auto queue = patcher.counts();
    char row[768];
    std::snprintf(row, sizeof(row),
        "retro_particles phase=%s enabled=%u matched=%u coarse=%u fine=%u restored=%u discarded=%u dithered=%u undithered=%u "
        "dither_built=%u dither_cached=%u dither_skipped=%u dither_failed=%u effects=%u waters=%u distortions=%u hidden_draws=%u "
        "fire_cell=%u effect_cell=%u water_cell=%u dither_pending=%u dither_slow=%u hud=%s gui_pipelines=%u hud_frames=%llu "
        "hud_mid_frame=%llu hud_present=%llu hud_unprocessed=%llu hud_doubled=%llu",
        phase, unsigned(active_device.load() != nullptr), matched.load(), coarse.load(), fine.load(), restored.load(), discarded.load(),
        dithered.load(), undithered.load(), queue.built, queue.loaded, queue.skipped, queue.failed, effects.load(), waters.load(), distortions.load(),
        skipped_draws.load(), cell_for(Kind::fire), cell_for(Kind::effect), cell_for(Kind::water), queue.pending, queue.slow,
        hud::name(hud_mode.load()).data(), gui_pipelines.load(), ledger.frames, ledger.mid_frame, ledger.present, ledger.unprocessed,
        ledger.doubled);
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
    patcher_ready = patcher.load(addon, "retro_dither", log_info);
    ini_cells = {configured_cell("FireCell", default_fire_cell), configured_cell("EffectCell", default_effect_cell),
                 configured_cell("WaterCell", default_water_cell),
                 configured_percent("OpacityFloor", default_opacity_floor, dither::floor_limit),
                 configured_percent("TransparencyGrid", default_transparency_grid, dither::full_grid)};
    const auto settings = mod_settings.start();
    apply_settings(settings, false);
    log_cells(patcher_ready ? "ready=1" : "ready=0");
    hud_mode.store(settings.hud.value_or(configured_hud()));
    log_hud("configured");
    tracking_state = hud_mode.load() == hud::Mode::clean;
    if (tracking_state)
        register_state_tracking();
    reshade::register_event<addon_event::reshade_present>(presented);
    reshade::register_event<addon_event::init_pipeline>(initialized);
    reshade::register_event<addon_event::bind_pipeline>(bound);
    reshade::register_event<addon_event::draw>(drawn);
    reshade::register_event<addon_event::draw_indexed>(drawn_indexed);
    reshade::register_event<addon_event::draw_or_dispatch_indirect>(drawn_indirect);
    reshade::register_event<addon_event::destroy_pipeline>(destroyed);
    reshade::register_event<addon_event::destroy_device>(released);
    reshade::register_event<addon_event::reset_command_list>(discard);
    reshade::register_event<addon_event::close_command_list>(clear);
    reshade::register_event<addon_event::destroy_command_list>(discard);
    reshade::register_event<addon_event::bind_render_targets_and_depth_stencil>(tracked_targets);
    reshade::register_event<addon_event::begin_render_pass>(render_pass_began);
    reshade::register_event<addon_event::reshade_begin_effects>(began_effects);
    reshade::register_event<addon_event::present>(present_started);
    reshade::register_event<addon_event::destroy_swapchain>(swapchain_destroyed);
    reshade::register_event<addon_event::destroy_resource>(target_released);
    reshade::register_event<addon_event::destroy_effect_runtime>(runtime_destroyed);
    return true;
}

extern "C" __declspec(dllexport) void AddonUninit(HMODULE addon, HMODULE)
{
    patcher.stop();
    mod_settings.stop();
    reshade::unregister_event<addon_event::init_effect_runtime>(disable_effects);
    reshade::unregister_event<addon_event::reshade_set_effects_state>(prevent_activation);
    if (tracking_state)
        unregister_state_tracking();
    reshade::unregister_event<addon_event::destroy_effect_runtime>(runtime_destroyed);
    reshade::unregister_event<addon_event::destroy_resource>(target_released);
    reshade::unregister_event<addon_event::destroy_swapchain>(swapchain_destroyed);
    reshade::unregister_event<addon_event::present>(present_started);
    reshade::unregister_event<addon_event::reshade_begin_effects>(began_effects);
    reshade::unregister_event<addon_event::begin_render_pass>(render_pass_began);
    reshade::unregister_event<addon_event::bind_render_targets_and_depth_stencil>(tracked_targets);
    reshade::unregister_event<addon_event::destroy_command_list>(discard);
    reshade::unregister_event<addon_event::close_command_list>(clear);
    reshade::unregister_event<addon_event::reset_command_list>(discard);
    reshade::unregister_event<addon_event::destroy_device>(released);
    reshade::unregister_event<addon_event::destroy_pipeline>(destroyed);
    reshade::unregister_event<addon_event::draw_or_dispatch_indirect>(drawn_indirect);
    reshade::unregister_event<addon_event::draw_indexed>(drawn_indexed);
    reshade::unregister_event<addon_event::draw>(drawn);
    reshade::unregister_event<addon_event::bind_pipeline>(bound);
    reshade::unregister_event<addon_event::init_pipeline>(initialized);
    reshade::unregister_event<addon_event::reshade_present>(presented);
    reshade::unregister_addon(addon);
}
