#pragma once

#include "hud_mode.hpp"
#include <optional>
#include <string_view>

namespace retro {
inline constexpr unsigned effect_settings_poll_ms = 100;

struct ModSettings {
    bool found = false;
    std::optional<bool> facets, pixel_textures, effects, dither, facet_everything;
    std::optional<unsigned> fire_cell, effect_cell, water_cell, opacity_floor, transparency_grid;
    std::optional<hud::Mode> hud;
};

namespace sjson {
inline bool blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',';
}

inline bool punctuation(char c)
{
    return c == '{' || c == '}' || c == '[' || c == ']' || c == '=';
}

struct Cursor {
    std::string_view text;
    size_t at = 0;
    bool broken = false;

    std::string_view next()
    {
        skip();
        if (broken || at >= text.size())
            return {};
        const auto start = at;
        if (punctuation(text[at]))
            return text.substr(at++, 1);
        if (text[at] == '"')
            return quoted(start);
        while (at < text.size() && !blank(text[at]) && !punctuation(text[at]) && text[at] != '"' && text[at] != '/')
            ++at;
        broken = at == start;
        return broken ? std::string_view() : text.substr(start, at - start);
    }

private:
    std::string_view quoted(size_t start)
    {
        for (++at; at < text.size(); ++at) {
            if (text[at] == '\\') {
                ++at;
                continue;
            }
            if (text[at] == '"')
                return text.substr(start, ++at - start);
        }
        broken = true;
        return {};
    }

    void skip()
    {
        while (at < text.size()) {
            const auto rest = text.substr(at);
            if (blank(rest[0])) {
                ++at;
            } else if (rest.starts_with("\xef\xbb\xbf")) {
                at += 3;
            } else if (rest.starts_with("//")) {
                const auto end = text.find('\n', at);
                at = end == text.npos ? text.size() : end;
            } else if (rest.starts_with("/*")) {
                const auto end = text.find("*/", at + 2);
                if (end == text.npos) {
                    broken = true;
                    return;
                }
                at = end + 2;
            } else {
                return;
            }
        }
    }
};

inline bool opens(std::string_view token)
{
    return token == "{" || token == "[";
}

inline bool closes(std::string_view token)
{
    return token == "}" || token == "]";
}

inline bool skip_value(Cursor &cursor, std::string_view first)
{
    if (!opens(first))
        return !first.empty() && !closes(first) && first != "=";
    unsigned depth = 1;
    while (depth) {
        const auto token = cursor.next();
        if (token.empty())
            return false;
        if (opens(token))
            ++depth;
        else if (closes(token))
            --depth;
    }
    return true;
}

inline std::string_view unquoted(std::string_view token)
{
    const bool is_quoted = token.size() >= 2 && token.front() == '"' && token.back() == '"';
    return is_quoted ? token.substr(1, token.size() - 2) : token;
}

template <typename Visit>
bool members(Cursor &cursor, bool top_level, Visit &&visit)
{
    for (;;) {
        const auto key = cursor.next();
        if (key.empty())
            return top_level && !cursor.broken;
        if (key == "}")
            return !top_level;
        if (punctuation(key[0]) || cursor.next() != "=")
            return false;
        const auto value = cursor.next();
        if (!visit(unquoted(key), value, cursor) && !skip_value(cursor, value))
            return false;
        if (cursor.broken)
            return false;
    }
}

inline std::optional<bool> boolean(std::string_view value)
{
    if (value == "true")
        return true;
    if (value == "false")
        return false;
    return std::nullopt;
}

inline std::optional<unsigned> whole(std::string_view value)
{
    constexpr unsigned limit = 1000000;
    const bool negative = value.starts_with('-');
    if (negative)
        value.remove_prefix(1);
    size_t at = 0;
    unsigned result = 0;
    while (at < value.size() && value[at] >= '0' && value[at] <= '9') {
        result = result >= limit ? limit : result * 10 + unsigned(value[at] - '0');
        ++at;
    }
    if (!at)
        return std::nullopt;
    if (at < value.size() && value[at] == '.') {
        const auto fraction = ++at;
        const bool rounds_up = at < value.size() && value[at] >= '5' && value[at] <= '9';
        while (at < value.size() && value[at] >= '0' && value[at] <= '9')
            ++at;
        if (at == fraction)
            return std::nullopt;
        result += rounds_up;
    }
    if (at != value.size())
        return std::nullopt;
    return negative ? 0 : result;
}

inline std::optional<std::string_view> text(std::string_view value)
{
    const bool plain = value.size() >= 2 && value.front() == '"' && value.back() == '"' &&
                       value.find('\\') == value.npos;
    if (!plain)
        return std::nullopt;
    return value.substr(1, value.size() - 2);
}
}

inline void assign(ModSettings &settings, std::string_view key, std::string_view value)
{
    if (key == "facets")
        settings.facets = sjson::boolean(value);
    else if (key == "pixel_textures")
        settings.pixel_textures = sjson::boolean(value);
    else if (key == "pixel_effects")
        settings.effects = sjson::boolean(value);
    else if (key == "palette_dither")
        settings.dither = sjson::boolean(value);
    else if (key == "fire_cell")
        settings.fire_cell = sjson::whole(value);
    else if (key == "effect_cell")
        settings.effect_cell = sjson::whole(value);
    else if (key == "water_cell")
        settings.water_cell = sjson::whole(value);
    else if (key == "opacity_floor")
        settings.opacity_floor = sjson::whole(value);
    else if (key == "transparency_grid")
        settings.transparency_grid = sjson::whole(value);
    else if (key == "facet_scope") {
        const auto scope = sjson::text(value);
        settings.facet_everything.reset();
        if (scope == "all" || scope == "characters")
            settings.facet_everything = scope == "all";
    } else if (key == "hud_mode") {
        const auto name = sjson::text(value);
        hud::Mode mode = hud::default_mode;
        settings.hud.reset();
        if (name && hud::parse(*name, mode))
            settings.hud = mode;
    }
}

/// Reads `mods_settings.retro` from the text of the game's `user_settings.config`. Returns false when the text is not
/// complete SJSON, for example while the game rewrites the file. A file without the block yields `found == false`.
inline bool read_mod_settings(std::string_view config, ModSettings &settings)
{
    settings = {};
    sjson::Cursor cursor{config};
    const auto in_retro = [&](std::string_view key, std::string_view value, sjson::Cursor &) {
        assign(settings, key, value);
        return false;
    };
    const auto in_mods = [&](std::string_view key, std::string_view value, sjson::Cursor &inner) {
        if (key != "retro" || value != "{")
            return false;
        settings = {};
        settings.found = true;
        inner.broken = !sjson::members(inner, false, in_retro);
        return true;
    };
    const auto at_root = [&](std::string_view key, std::string_view value, sjson::Cursor &inner) {
        if (key != "mods_settings" || value != "{")
            return false;
        inner.broken = !sjson::members(inner, false, in_mods);
        return true;
    };
    const bool complete = sjson::members(cursor, true, at_root);
    if (!complete)
        settings = {};
    return complete;
}
}

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#include <atomic>
#include <string>

namespace retro {
class SettingsFile {
public:
    /// Rereads the settings when the file's size or last-write time changed since the last successful read. Returns
    /// true with the new settings; a missing file yields empty settings. Meant for one thread at a time.
    bool update(ModSettings &settings)
    {
        Stamp before;
        if (!locate() || !stamp(before) || (known && before == last))
            return false;
        ModSettings fresh;
        if (before.exists && !load(fresh))
            return false;
        Stamp after;
        if (!stamp(after) || after != before)
            return false;
        last = before;
        known = true;
        settings = fresh;
        return true;
    }

private:
    struct Stamp {
        bool exists = false;
        ULONGLONG time = 0, size = 0;
        bool operator==(const Stamp &) const = default;
    };

    static constexpr GUID roaming_app_data = {0x3eb685db, 0x65f9, 0x4cf6, {0xa0, 0x3a, 0xe3, 0xef, 0x65, 0x72, 0x9f, 0x3d}};
    static constexpr DWORD size_limit = 16u << 20;

    std::wstring path;
    Stamp last;
    bool known = false;

    bool locate()
    {
        if (!path.empty())
            return true;
        PWSTR folder = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(roaming_app_data, 0, nullptr, &folder)) && folder)
            path = std::wstring(folder) + L"\\Fatshark\\Darktide\\user_settings.config";
        CoTaskMemFree(folder);
        return !path.empty();
    }

    bool stamp(Stamp &result) const
    {
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
            const auto error = GetLastError();
            result = {};
            return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        }
        result.exists = true;
        result.time = ULONGLONG(data.ftLastWriteTime.dwHighDateTime) << 32 | data.ftLastWriteTime.dwLowDateTime;
        result.size = ULONGLONG(data.nFileSizeHigh) << 32 | data.nFileSizeLow;
        return true;
    }

    bool load(ModSettings &settings) const
    {
        const DWORD sharing = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
        const auto file = CreateFileW(path.c_str(), GENERIC_READ, sharing, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        LARGE_INTEGER size;
        const bool fits = GetFileSizeEx(file, &size) && size.QuadPart <= LONGLONG(size_limit);
        std::string text(fits ? size_t(size.QuadPart) : 0, '\0');
        DWORD bytes = 0;
        const bool complete = fits && (text.empty() || (ReadFile(file, text.data(), DWORD(text.size()), &bytes, nullptr) &&
                                                        bytes == text.size()));
        CloseHandle(file);
        return complete && read_mod_settings(text, settings);
    }
};

/// Checks the game's settings file at most every `interval_ms` on a thread-pool thread, so the caller's
/// thread never touches the file. `tick` and `take` never block and are meant for every presented frame.
class SettingsPoll {
public:
    ModSettings start()
    {
        ModSettings settings;
        file.update(settings);
        return settings;
    }

    void tick(ULONGLONG interval_ms = 1000)
    {
        const auto now = GetTickCount64();
        auto due = next_check.load(std::memory_order_relaxed);
        if (now < due || stopped.load() || !next_check.compare_exchange_strong(due, now + interval_ms) || busy.exchange(true))
            return;
        const auto anchor = reinterpret_cast<LPCWSTR>(&SettingsPoll::check);
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, anchor, &module)) {
            busy.store(false);
            return;
        }
        if (TrySubmitThreadpoolCallback(&SettingsPoll::check, this, nullptr))
            return;
        FreeLibrary(module);
        busy.store(false);
    }

    bool take(ModSettings &settings)
    {
        if (!fresh.load(std::memory_order_relaxed) || !fresh.exchange(false))
            return false;
        AcquireSRWLockShared(&lock);
        settings = latest;
        ReleaseSRWLockShared(&lock);
        return true;
    }

    void stop() { stopped.store(true); }

private:
    SettingsFile file;
    HMODULE module = nullptr;
    std::atomic<ULONGLONG> next_check{0};
    std::atomic<bool> busy{false}, fresh{false}, stopped{false};
    SRWLOCK lock = SRWLOCK_INIT;
    ModSettings latest;

    static void CALLBACK check(PTP_CALLBACK_INSTANCE instance, void *context)
    {
        auto &poll = *static_cast<SettingsPoll *>(context);
        const auto held = poll.module;
        ModSettings settings;
        if (!poll.stopped.load() && poll.file.update(settings)) {
            AcquireSRWLockExclusive(&poll.lock);
            poll.latest = settings;
            ReleaseSRWLockExclusive(&poll.lock);
            poll.fresh.store(true);
        }
        poll.busy.store(false);
        FreeLibraryWhenCallbackReturns(instance, held);
    }
};
}
#endif
