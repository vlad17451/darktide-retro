#pragma once

#include "fingerprint.hpp"
#define RESHADE_API_LIBRARY 1
#include <reshade.hpp>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <memory>
#include <span>
#include <vector>
#include "programs.h"
#include "dxc_runtime.hpp"
#include "facet_patch.hpp"
#include "mod_settings.hpp"
#include "nearest.hpp"
#include "pipeline_recipe.hpp"

namespace api = reshade::api;
using reshade::addon_event;
using element = api::pipeline_subobject;
using type = api::pipeline_subobject_type;

namespace {
struct Program {
    const void *code;
    size_t size;
};

struct Material {
    const char *name, *pixel, *vertex;
    unsigned targets, pixel_bytes, vertex_bytes;
    Program active;
    Program pixels{};
    std::span<const nearest::Read> reads{};
    std::atomic<unsigned> created{0}, binds{0}, failed{0};
    std::atomic<unsigned> point_created{0}, combined_created{0}, pixel_binds{0};
};

#include "materials.inc"

constinit std::span<Material> materials;
Material skinned{"skinned", "*", "*", 7, 0, 0, {}};
Material rigid{"rigid", "*", "*", 7, 0, 0, {}};
Material overlay{"overlay", "*", "*", 3, 0, 0, {}};
bool facet_everything = false;
std::atomic<unsigned> material_mode{nearest::facets};
retro::SettingsPoll mod_settings;
constexpr char settings_section[] = "RetroEffects", scope_key[] = "FacetScope";
dxc::Patcher patcher;
bool patcher_ready = false;
constexpr char facet_variant[] = "facet-1";
constexpr char overlay_variant[] = "facet-overlay-1";
constexpr char pixel_variant[] = "pixel-textures-1";
SRWLOCK pending_lock = SRWLOCK_INIT, device_lock = SRWLOCK_INIT;
std::vector<std::shared_ptr<retro::PipelineRecipe>> pending;

using Variants = nearest::Variants<api::pipeline>;

struct Replacement {
    uint64_t original;
    api::device *device;
    Variants alternates;
    Material *material;
    Replacement *next;
};

struct Bucket {
    SRWLOCK lock = SRWLOCK_INIT;
    std::atomic<bool> active{false};
    Replacement *head = nullptr;
};

constinit Bucket buckets[512];
const char *stage;
constexpr ULONGLONG summary_interval_ms = 60000;
constinit std::atomic<ULONGLONG> next_summary{0};

struct Events {
    HMODULE addon;
    decltype(&ReShadeRegisterAddon) add;
    decltype(&ReShadeUnregisterAddon) remove;
    decltype(&ReShadeRegisterEventForAddon) listen;
    decltype(&ReShadeUnregisterEventForAddon) forget;
    decltype(&ReShadeLogMessage) log;
    decltype(&ReShadeGetConfigValue) read;
    decltype(&ReShadeSetConfigValue) write;
};

constinit Events events{};

void report(reshade::log::level level, const char *message)
{
    events.log(events.addon, static_cast<int>(level), message);
}

void report_info(const char *message)
{
    report(reshade::log::level::info, message);
}

Bucket &bucket(api::pipeline pipeline)
{
    const auto key = (pipeline.handle >> 4) ^ (pipeline.handle >> 13) ^ (pipeline.handle >> 22);
    return buckets[key % std::size(buckets)];
}

bool matches(const api::shader_desc &shader, const char *expected)
{
    char digest[65];
    return fingerprint_hex(shader.code, shader.code_size, digest) && std::strcmp(digest, expected) == 0;
}

bool remember(api::device *device, api::pipeline pipeline, Variants alternates, Material &material)
{
    auto &slot = bucket(pipeline);
    auto *record = static_cast<Replacement *>(std::malloc(sizeof(Replacement)));
    if (!record)
        return false;
    AcquireSRWLockExclusive(&slot.lock);
    for (auto *item = slot.head; item; item = item->next) {
        if (item->original != pipeline.handle)
            continue;
        ReleaseSRWLockExclusive(&slot.lock);
        std::free(record);
        return false;
    }
    *record = {pipeline.handle, device, alternates, &material, slot.head};
    slot.head = record;
    slot.active.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&slot.lock);
    return true;
}

bool has_bone_weights(const element &item)
{
    const auto *inputs = static_cast<const api::input_element *>(item.data);
    for (uint32_t i = 0; i < item.count; ++i)
        if (inputs[i].semantic && std::strcmp(inputs[i].semantic, "BLENDINDICES") == 0)
            return true;
    return false;
}

void discard(api::device *device, Variants alternates)
{
    for (const auto shader : {alternates.flat, alternates.point, alternates.combined})
        if (shader.handle)
            device->destroy_pipeline(shader);
}

bool adopt(api::device *device, api::pipeline pipeline, Variants alternates, Material &material)
{
    if (!alternates.flat.handle) {
        ++material.failed;
        report(reshade::log::level::error, "Material pipeline creation failed");
        if (!alternates.point.handle && !alternates.combined.handle)
            return false;
    }
    if (!remember(device, pipeline, alternates, material)) {
        ++material.failed;
        discard(device, alternates);
        return false;
    }
    if (material.pixels.code) {
        if (alternates.point.handle)
            ++material.point_created;
        if (alternates.combined.handle)
            ++material.combined_created;
        if (!alternates.point.handle || !alternates.combined.handle)
            report(reshade::log::level::warning, "Pixel textures partially unavailable");
    }
    if (alternates.flat.handle && material.created.fetch_add(1) == 0) {
        char event[96];
        std::snprintf(event, sizeof(event), "retro_pipeline mode=%s name=%s", stage, material.name);
        report(reshade::log::level::info, event);
    }
    return true;
}

bool replace(api::device *device, api::pipeline_layout layout, uint32_t count, const element *items, uint32_t pixel,
             api::pipeline pipeline, Material &material)
{
    auto *copy = static_cast<element *>(std::calloc(count, sizeof(element)));
    if (!copy) {
        ++material.failed;
        return false;
    }
    std::memcpy(copy, items, sizeof(element) * count);
    auto shader = *static_cast<const api::shader_desc *>(items[pixel].data);
    copy[pixel].data = &shader;
    const auto create = [&](Program program) {
        shader.code = program.code;
        shader.code_size = program.size;
        api::pipeline alternate{};
        return device->create_pipeline(layout, count, copy, &alternate) ? alternate : api::pipeline{};
    };
    Variants alternates{create(material.active)};
    if (material.pixels.code)
        alternates.combined = create(material.pixels);
    std::free(copy);
    return adopt(device, pipeline, alternates, material);
}

bool awaiting(const std::shared_ptr<retro::PipelineRecipe> &recipe)
{
    return std::find(pending.begin(), pending.end(), recipe) != pending.end();
}

bool still_awaiting(const std::shared_ptr<retro::PipelineRecipe> &recipe)
{
    AcquireSRWLockShared(&pending_lock);
    const bool found = awaiting(recipe);
    ReleaseSRWLockShared(&pending_lock);
    return found;
}

template <typename Match>
void forget_pending(Match match)
{
    std::vector<std::shared_ptr<retro::PipelineRecipe>> forgotten;
    AcquireSRWLockExclusive(&pending_lock);
    std::erase_if(pending, [&](const std::shared_ptr<retro::PipelineRecipe> &recipe) {
        const bool matched = match(*recipe);
        if (matched)
            forgotten.push_back(recipe);
        return matched;
    });
    ReleaseSRWLockExclusive(&pending_lock);
}

void forget_recipe(const std::shared_ptr<retro::PipelineRecipe> &recipe)
{
    forget_pending([&](const retro::PipelineRecipe &item) { return &item == recipe.get(); });
}

void forget_pipelines(api::device *device, uint64_t handle)
{
    forget_pending([&](const retro::PipelineRecipe &item) {
        return (!device || item.device == device) && (!handle || item.handle == handle);
    });
}

void adopt_alternate(const std::shared_ptr<retro::PipelineRecipe> &recipe, Variants alternates, Material &material)
{
    AcquireSRWLockShared(&pending_lock);
    const bool live = awaiting(recipe);
    if (live)
        adopt(recipe->device, api::pipeline{recipe->handle}, alternates, material);
    ReleaseSRWLockShared(&pending_lock);
    if (!live)
        discard(recipe->device, alternates);
}

void publish_alternate(const std::shared_ptr<retro::PipelineRecipe> &recipe, const dxc::Shader &patched, Material &material)
{
    AcquireSRWLockShared(&device_lock);
    const bool has_variants = material.pixels.code != nullptr;
    if ((patched || has_variants) && !patcher.stopped() && still_awaiting(recipe)) {
        Variants alternates{};
        if (has_variants) {
            alternates.flat = recipe->create(material.active.code, material.active.size);
            alternates.combined = recipe->create(material.pixels.code, material.pixels.size);
            if (patched)
                alternates.point = recipe->create(patched->data(), patched->size());
        } else {
            alternates.flat = recipe->create(patched->data(), patched->size());
        }
        adopt_alternate(recipe, alternates, material);
    }
    ReleaseSRWLockShared(&device_lock);
    forget_recipe(recipe);
}

std::shared_ptr<retro::PipelineRecipe> track(api::device *device, api::pipeline_layout layout, uint32_t count,
                                             const element *items, uint32_t pixel, api::pipeline pipeline)
{
    auto recipe = std::make_shared<retro::PipelineRecipe>();
    if (!recipe->record(device, pipeline.handle, layout, count, items, pixel))
        return nullptr;
    AcquireSRWLockExclusive(&pending_lock);
    pending.push_back(recipe);
    ReleaseSRWLockExclusive(&pending_lock);
    return recipe;
}

void request_material(api::device *device, api::pipeline_layout layout, uint32_t count, const element *items, uint32_t pixel,
                      api::pipeline pipeline, Material &material)
{
    auto recipe = track(device, layout, count, items, pixel, pipeline);
    if (!recipe) {
        ++material.failed;
        return;
    }
    const auto publish = [recipe, &material](const dxc::Shader &shader) { publish_alternate(recipe, shader, material); };
    if (material.pixels.code) {
        const auto &shader = recipe->pixel_shader();
        const auto patch = [reads = material.reads](std::string_view text) { return nearest::patch(text, reads); };
        if (patcher.request(shader.code, shader.code_size, pixel_variant, patch, publish))
            return;
    } else {
        char variant[48];
        std::snprintf(variant, sizeof(variant), "material-%llx", static_cast<unsigned long long>(pipeline.handle));
        if (patcher.defer(material.active.code, material.active.size, variant, publish))
            return;
    }
    ++material.failed;
    forget_recipe(recipe);
}

void request_facets(api::device *device, api::pipeline_layout layout, uint32_t count, const element *items, uint32_t pixel,
                    api::pipeline pipeline, Material &material)
{
    auto recipe = track(device, layout, count, items, pixel, pipeline);
    if (!recipe)
        return;
    const auto &shader = recipe->pixel_shader();
    const bool covers_body = &material == &overlay;
    const auto pass = covers_body ? facet::Pass::overlay : facet::Pass::gbuffer;
    const bool queued = patcher.request(shader.code, shader.code_size, covers_body ? overlay_variant : facet_variant,
                                        [pass](std::string_view text) { return facet::patch(text, "-1.000000e+00", pass); },
                                        [recipe, &material](const dxc::Shader &patched) { publish_alternate(recipe, patched, material); });
    if (!queued)
        forget_recipe(recipe);
}

void initialized(api::device *device, api::pipeline_layout layout, uint32_t count, const element *items,
                 api::pipeline pipeline)
{
    patcher.busy();
    if (!pipeline.handle || !layout.handle || !items || device->get_api() != api::device_api::d3d12)
        return;
    const api::shader_desc *vertex = nullptr;
    uint32_t pixel = count, targets = 0;
    bool skinned_mesh = false;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &item = items[i];
        if (!item.data)
            continue;
        if (item.type == type::render_target_formats)
            targets = item.count;
        if (item.type == type::input_layout)
            skinned_mesh = has_bone_weights(item);
        if (item.count != 1)
            continue;
        if (item.type == type::pixel_shader)
            pixel = i;
        if (item.type == type::vertex_shader)
            vertex = static_cast<const api::shader_desc *>(item.data);
    }
    if (!targets || !vertex || pixel == count)
        return;
    const auto &shader = *static_cast<const api::shader_desc *>(items[pixel].data);
    for (auto &material : materials) {
        if (targets != material.targets)
            continue;
        if (shader.code_size != material.pixel_bytes || vertex->code_size != material.vertex_bytes)
            continue;
        if (!matches(shader, material.pixel) || !matches(*vertex, material.vertex))
            continue;
        if (patcher_ready)
            request_material(device, layout, count, items, pixel, pipeline, material);
        else
            replace(device, layout, count, items, pixel, pipeline, material);
        return;
    }
    if (!patcher_ready)
        return;
    const bool skinned_overlay = skinned_mesh && targets >= facet::fewest_overlay_targets &&
                                 targets <= facet::most_overlay_targets;
    if (skinned_overlay) {
        request_facets(device, layout, count, items, pixel, pipeline, overlay);
        return;
    }
    if (targets != facet::gbuffer_targets || !(skinned_mesh || facet_everything))
        return;
    request_facets(device, layout, count, items, pixel, pipeline, skinned_mesh ? skinned : rigid);
}

void bound(api::command_list *commands, api::pipeline_stage stages, api::pipeline pipeline)
{
    if (stages != api::pipeline_stage::all && stages != api::pipeline_stage::all_graphics)
        return;
    const auto mode = material_mode.load(std::memory_order_relaxed);
    if (!mode)
        return;
    auto &slot = bucket(pipeline);
    if (!slot.active.load(std::memory_order_acquire))
        return;
    AcquireSRWLockShared(&slot.lock);
    for (auto *item = slot.head; item; item = item->next) {
        if (item->original != pipeline.handle)
            continue;
        const auto selected = item->alternates.select(mode);
        if (!selected.handle)
            break;
        commands->bind_pipeline(api::pipeline_stage::all, selected);
        if (mode & nearest::facets)
            item->material->binds.fetch_add(1, std::memory_order_relaxed);
        if ((mode & nearest::pixels) && selected.handle != item->alternates.flat.handle)
            item->material->pixel_binds.fetch_add(1, std::memory_order_relaxed);
        break;
    }
    ReleaseSRWLockShared(&slot.lock);
}

void release_replacements(Bucket &slot, api::device *device, uint64_t original)
{
    if (!slot.active.load(std::memory_order_acquire))
        return;
    Replacement *removed = nullptr;
    AcquireSRWLockExclusive(&slot.lock);
    auto **link = &slot.head;
    while (*link) {
        auto *entry = *link;
        const bool keep = (device && entry->device != device) || (original && entry->original != original);
        if (keep) {
            link = &entry->next;
            continue;
        }
        *link = entry->next;
        entry->next = removed;
        removed = entry;
    }
    slot.active.store(slot.head != nullptr, std::memory_order_release);
    ReleaseSRWLockExclusive(&slot.lock);
    while (removed) {
        auto *next = removed->next;
        discard(removed->device, removed->alternates);
        std::free(removed);
        removed = next;
    }
}

void destroyed(api::device *device, api::pipeline pipeline)
{
    if (!pipeline.handle)
        return;
    forget_pipelines(device, pipeline.handle);
    release_replacements(bucket(pipeline), device, pipeline.handle);
}

void release_device(api::device *device)
{
    AcquireSRWLockExclusive(&device_lock);
    forget_pipelines(device, 0);
    for (auto &slot : buckets)
        release_replacements(slot, device, 0);
    ReleaseSRWLockExclusive(&device_lock);
}

std::vector<std::reference_wrapper<Material>> all_materials()
{
    std::vector<std::reference_wrapper<Material>> all(materials.begin(), materials.end());
    if (patcher_ready) {
        all.emplace_back(skinned);
        all.emplace_back(overlay);
    }
    if (patcher_ready && facet_everything)
        all.emplace_back(rigid);
    return all;
}

void summarize(const char *phase)
{
    const auto queue = patcher.counts();
    char counts[160];
    std::snprintf(counts, sizeof(counts), "retro_facet_patch phase=%s ready=%d built=%u loaded=%u skipped=%u failed=%u",
        phase, patcher_ready ? 1 : 0, queue.built, queue.loaded, queue.skipped, queue.failed);
    report(reshade::log::level::info, counts);
    patcher.summarize();
    for (Material &material : all_materials()) {
        char row[256];
        std::snprintf(row, sizeof(row), "retro_material_stats phase=%s mode=%s name=%s created=%u binds=%u failed=%u",
            phase, stage, material.name, material.created.load(), material.binds.load(), material.failed.load());
        report(reshade::log::level::info, row);
        if (!material.pixels.code)
            continue;
        std::snprintf(row, sizeof(row), "retro_texture_stats phase=%s name=%s point=%u combined=%u binds=%u",
            phase, material.name, material.point_created.load(), material.combined_created.load(), material.pixel_binds.load());
        report_info(row);
    }
}

void apply_materials(const retro::ModSettings &settings, bool live)
{
    const bool flat = settings.facets.value_or(true);
    const bool pixels = settings.pixel_textures.value_or(false);
    const auto mode = nearest::mode(flat, pixels);
    if (material_mode.exchange(mode) == mode && live)
        return;
    char row[128];
    std::snprintf(row, sizeof(row), "retro_settings %s source=%s facets=%u pixel_textures=%u", live ? "changed" : "configured",
                  settings.found ? "mod_options" : "ini", unsigned(flat), unsigned(pixels));
    report_info(row);
}

void presented(api::command_queue *, api::swapchain *, const api::rect *, const api::rect *, uint32_t, const api::rect *)
{
    patcher.presented();
    if (patcher_ready)
        patcher.watch();
    mod_settings.tick();
    retro::ModSettings settings;
    if (mod_settings.take(settings))
        apply_materials(settings, true);
    const auto now = GetTickCount64();
    auto due = next_summary.load(std::memory_order_relaxed);
    if (now < due || !next_summary.compare_exchange_strong(due, now + summary_interval_ms))
        return;
    if (due)
        summarize("periodic");
}

template <addon_event event>
void subscribe(typename reshade::addon_event_traits<event>::decl handler, bool enable)
{
    auto change = enable ? events.listen : events.forget;
    change(events.addon, event, reinterpret_cast<void *>(handler));
}

void subscribe_all(bool enable)
{
    subscribe<addon_event::init_pipeline>(initialized, enable);
    subscribe<addon_event::bind_pipeline>(bound, enable);
    subscribe<addon_event::destroy_pipeline>(destroyed, enable);
    subscribe<addon_event::destroy_device>(release_device, enable);
    subscribe<addon_event::present>(presented, enable);
}
}

extern "C" __declspec(dllexport) void RetroSnapshot(const char *phase)
{
    for (Material &material : all_materials()) {
        char row[384];
        std::snprintf(row, sizeof(row),
            "retro_material phase=%s mode=%s name=%s ps=%s vs=%s created=%u binds=%u failed=%u",
            phase, stage, material.name, material.pixel, material.vertex,
            material.created.load(), material.binds.load(), material.failed.load());
        report(reshade::log::level::info, row);
    }
}

void read_scope(const retro::ModSettings &settings)
{
    if (!events.read || !events.write)
        return;
    char scope[32] = {};
    size_t size = sizeof(scope);
    const bool stored = events.read(nullptr, nullptr, settings_section, scope_key, scope, &size);
    if (!stored)
        events.write(nullptr, nullptr, settings_section, scope_key, "characters");
    facet_everything = settings.facet_everything.value_or(stored && std::strcmp(scope, "all") == 0);
    report_info(facet_everything ? "retro_facet_scope all" : "retro_facet_scope characters");
}

bool activate(HMODULE addon, HMODULE host, const char *mode, std::span<Material> selected, bool enabled = true)
{
    if (!host || !addon || selected.empty())
        return false;
    events = {
        addon,
        reinterpret_cast<decltype(events.add)>(GetProcAddress(host, "ReShadeRegisterAddon")),
        reinterpret_cast<decltype(events.remove)>(GetProcAddress(host, "ReShadeUnregisterAddon")),
        reinterpret_cast<decltype(events.listen)>(GetProcAddress(host, "ReShadeRegisterEventForAddon")),
        reinterpret_cast<decltype(events.forget)>(GetProcAddress(host, "ReShadeUnregisterEventForAddon")),
        reinterpret_cast<decltype(events.log)>(GetProcAddress(host, "ReShadeLogMessage")),
        reinterpret_cast<decltype(events.read)>(GetProcAddress(host, "ReShadeGetConfigValue")),
        reinterpret_cast<decltype(events.write)>(GetProcAddress(host, "ReShadeSetConfigValue")),
    };
    if (!events.add || !events.remove || !events.listen || !events.forget || !events.log)
        return false;
    if (!events.add(addon, RESHADE_API_VERSION))
        return false;
    report(reshade::log::level::info, enabled ? "retro_order materials=1" : "retro_order materials=0");
    if (!enabled)
        return true;
    stage = mode;
    materials = selected;
    patcher_ready = patcher.load(addon, "retro_facet_patch", report_info);
    report(reshade::log::level::info, patcher_ready ? "retro_facet_patch ready=1" : "retro_facet_patch ready=0");
    const auto settings = mod_settings.start();
    apply_materials(settings, false);
    read_scope(settings);
    subscribe_all(true);
    return true;
}

extern "C" __declspec(dllexport) void AddonUninit(HMODULE addon, HMODULE)
{
    if (!materials.empty()) {
        patcher.stop();
        mod_settings.stop();
        summarize("exit");
        subscribe_all(false);
        release_device(nullptr);
    }
    events.remove(addon);
}
