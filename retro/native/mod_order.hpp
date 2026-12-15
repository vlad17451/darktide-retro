#pragma once

#include <string_view>

namespace retro {
inline bool listed(std::string_view order)
{
    if (order.starts_with("\xef\xbb\xbf"))
        order.remove_prefix(3);
    if (order.find('\0') != order.npos)
        return false;
    while (!order.empty()) {
        const auto end = order.find('\n');
        const std::string_view line(order.data(), end == order.npos ? order.size() : end);
        const auto first = line.find_first_not_of(" \t\r");
        const auto last = line.find_last_not_of(" \t\r");
        if (first != line.npos && std::string_view(line.data() + first, last - first + 1) == "retro")
            return true;
        if (end == order.npos)
            break;
        order.remove_prefix(end + 1);
    }
    return false;
}
}

#ifdef _WIN32
#include <windows.h>
#include <cstdlib>
#include <cstring>

namespace retro {
inline bool enabled()
{
    constexpr DWORD capacity = 32768;
    constexpr wchar_t order[] = L"mods\\mod_load_order.txt";
    auto path = static_cast<wchar_t *>(std::malloc(capacity * sizeof(wchar_t)));
    if (!path)
        return false;
    DWORD length = GetModuleFileNameW(nullptr, path, capacity);
    if (length == capacity)
        length = 0;
    for (int i = 0; i < 2 && length; ++i) {
        --length;
        while (length && path[length - 1] != L'\\' && path[length - 1] != L'/')
            --length;
    }
    if (!length || length * sizeof(wchar_t) + sizeof(order) > capacity * sizeof(wchar_t)) {
        std::free(path);
        return false;
    }
    std::memcpy(path + length, order, sizeof(order));
    const auto file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::free(path);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size;
    const bool valid = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 1024 * 1024;
    auto data = valid ? static_cast<char *>(std::malloc(size.LowPart)) : nullptr;
    DWORD bytes = 0;
    const bool complete = data && ReadFile(file, data, size.LowPart, &bytes, nullptr) && bytes == size.LowPart;
    CloseHandle(file);
    const bool active = complete && listed({data, bytes});
    std::free(data);
    return active;
}
}
#endif
