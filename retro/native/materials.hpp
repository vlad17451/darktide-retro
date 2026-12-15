#pragma once

#include "fingerprint.hpp"
#define RESHADE_API_LIBRARY 1
#include <reshade.hpp>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <span>
#include "programs.h"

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
    std::atomic<unsigned> created{0}, binds{0}, failed{0};
};

#include "materials.inc"

constinit std::span<Material> materials;

struct Replacement {
    uint64_t original;
    api::device *device;
    api::pipeline alternate;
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

struct Events {
    HMODULE addon;
    decltype(&ReShadeRegisterAddon) add;
    decltype(&ReShadeUnregisterAddon) remove;
    decltype(&ReShadeRegisterEventForAddon) listen;
    decltype(&ReShadeUnregisterEventForAddon) forget;
    decltype(&ReShadeLogMessage) log;
};

constinit Events events{};

void report(reshade::log::level level, const char *message)
{
    events.log(events.addon, static_cast<int>(level), message);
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

bool remember(api::device *device, api::pipeline pipeline, api::pipeline alternate, Material &material)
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
    *record = {pipeline.handle, device, alternate, &material, slot.head};
    slot.head = record;
    slot.active.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&slot.lock);
    return true;
}

void initialized(api::device *device, api::pipeline_layout layout, uint32_t count, const element *items,
                 api::pipeline pipeline)
{
    if (!pipeline.handle || !layout.handle || !items || device->get_api() != api::device_api::d3d12)
        return;
    const api::shader_desc *vertex = nullptr;
    uint32_t pixel = count, targets = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &item = items[i];
        if (!item.data)
            continue;
        if (item.type == type::render_target_formats)
            targets = item.count;
        if (item.count != 1)
            continue;
        if (item.type == type::pixel_shader)
            pixel = i;
        if (item.type == type::vertex_shader)
            vertex = static_cast<const api::shader_desc *>(item.data);
    }
    if (!targets || !vertex || pixel == count)
        return;
    auto shader = *static_cast<const api::shader_desc *>(items[pixel].data);
    for (auto &material : materials) {
        if (targets != material.targets)
            continue;
        if (shader.code_size != material.pixel_bytes || vertex->code_size != material.vertex_bytes)
            continue;
        if (!matches(shader, material.pixel) || !matches(*vertex, material.vertex))
            continue;
        auto *copy = static_cast<element *>(std::calloc(count, sizeof(element)));
        if (!copy) {
            ++material.failed;
            return;
        }
        std::memcpy(copy, items, sizeof(element) * count);
        shader.code = material.active.code;
        shader.code_size = material.active.size;
        copy[pixel].data = &shader;
        api::pipeline alternate = {};
        const bool created = device->create_pipeline(layout, count, copy, &alternate);
        std::free(copy);
        if (!created || !alternate.handle) {
            ++material.failed;
            report(reshade::log::level::error, "Material pipeline creation failed");
            return;
        }
        if (!remember(device, pipeline, alternate, material)) {
            ++material.failed;
            device->destroy_pipeline(alternate);
            return;
        }
        if (material.created.fetch_add(1) == 0) {
            char event[96];
            std::snprintf(event, sizeof(event), "retro_pipeline mode=%s name=%s", stage, material.name);
            report(reshade::log::level::info, event);
        }
        return;
    }
}

void bound(api::command_list *commands, api::pipeline_stage stages, api::pipeline pipeline)
{
    if (stages != api::pipeline_stage::all && stages != api::pipeline_stage::all_graphics)
        return;
    auto &slot = bucket(pipeline);
    if (!slot.active.load(std::memory_order_acquire))
        return;
    AcquireSRWLockShared(&slot.lock);
    for (auto *item = slot.head; item; item = item->next) {
        if (item->original != pipeline.handle)
            continue;
        commands->bind_pipeline(api::pipeline_stage::all, item->alternate);
        item->material->binds.fetch_add(1, std::memory_order_relaxed);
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
        removed->device->destroy_pipeline(removed->alternate);
        std::free(removed);
        removed = next;
    }
}

void destroyed(api::device *device, api::pipeline pipeline)
{
    if (pipeline.handle)
        release_replacements(bucket(pipeline), device, pipeline.handle);
}

void release_device(api::device *device)
{
    for (auto &slot : buckets)
        release_replacements(slot, device, 0);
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
}
}

extern "C" __declspec(dllexport) void RetroSnapshot(const char *phase)
{
    for (auto &material : materials) {
        char row[384];
        std::snprintf(row, sizeof(row),
            "retro_material phase=%s mode=%s name=%s ps=%s vs=%s created=%u binds=%u failed=%u",
            phase, stage, material.name, material.pixel, material.vertex,
            material.created.load(), material.binds.load(), material.failed.load());
        report(reshade::log::level::info, row);
    }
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
    subscribe_all(true);
    return true;
}

extern "C" __declspec(dllexport) void AddonUninit(HMODULE addon, HMODULE)
{
    if (!materials.empty()) {
        subscribe_all(false);
        release_device(nullptr);
    }
    events.remove(addon);
}
