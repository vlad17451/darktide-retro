#pragma once

#include <windows.h>
#include "fingerprint.hpp"
#include "patch_backlog.hpp"
#include "quiet_gate.hpp"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace dxc {
using Create = HRESULT(WINAPI *)(REFCLSID, REFIID, void **);
constexpr GUID library_class = {0x6245d6af, 0x66e0, 0x48fd, {0x80, 0xb4, 0x4d, 0x27, 0x17, 0x96, 0x74, 0x8c}};
constexpr GUID library_interface = {0xe5204dc7, 0xd18c, 0x4c3c, {0xbd, 0xfb, 0x85, 0x16, 0x73, 0x98, 0x0f, 0xe7}};
constexpr GUID compiler_class = {0x73e22d93, 0xe6ce, 0x47f3, {0xb5, 0xbf, 0xf0, 0x66, 0x4f, 0x39, 0xc1, 0xb0}};
constexpr GUID compiler_interface = {0x8c210bf3, 0x011f, 0x4422, {0x8d, 0x70, 0x6f, 0x9a, 0xcb, 0x8d, 0xb6, 0x17}};
constexpr GUID assembler_class = {0xd728db68, 0xf903, 0x4f80, {0x94, 0xcd, 0xdc, 0xcf, 0x76, 0xec, 0x71, 0x51}};
constexpr GUID assembler_interface = {0x091f7a26, 0x1c1f, 0x4948, {0x90, 0x4b, 0xe6, 0xe3, 0xa8, 0xa7, 0x71, 0xd5}};
constexpr GUID validator_class = {0x8ca3e215, 0xf728, 0x4cf3, {0x8c, 0xdd, 0x88, 0xaf, 0x91, 0x75, 0x87, 0xa1}};
constexpr GUID validator_interface = {0xa6e82bd2, 0x1fd7, 0x4826, {0x98, 0x11, 0x28, 0x57, 0xe7, 0x97, 0xf4, 0x9a}};
constexpr UINT32 in_place_edit = 1;
constexpr UINT32 utf8 = 65001;

template <typename Result, typename... Arguments>
Result call(void *object, unsigned index, Arguments... arguments)
{
    const auto table = *static_cast<void ***>(object);
    return reinterpret_cast<Result(WINAPI *)(void *, Arguments...)>(table[index])(object, arguments...);
}

inline void release(void *object)
{
    if (object)
        call<ULONG>(object, 2);
}

struct Held {
    void *object = nullptr;
    Held() = default;
    Held(const Held &) = delete;
    Held &operator=(const Held &) = delete;
    ~Held() { release(object); }
    void **out() { return &object; }
};

inline std::string_view bytes(void *blob)
{
    const auto data = call<void *>(blob, 3);
    const auto size = call<SIZE_T>(blob, 4);
    return {static_cast<const char *>(data), size};
}

using Shader = std::shared_ptr<const std::vector<uint8_t>>;
using Transform = std::function<std::optional<std::string>(std::string_view)>;
using Completion = std::function<void(const Shader &)>;
using StillWanted = std::function<bool()>;
using Log = void (*)(const char *);
constexpr uint64_t stall_after_ms = 30000, slow_after_ms = 2000;

struct Counts {
    unsigned pending, built, loaded, skipped, failed, slow, refused;
};

class Patcher {
public:
    bool load(HMODULE addon, const char *name, Log log)
    {
        std::wstring folder(MAX_PATH, L'\0');
        const auto length = GetModuleFileNameW(addon, folder.data(), static_cast<DWORD>(folder.size()));
        if (!length || length == folder.size())
            return false;
        folder.resize(length);
        folder.resize(folder.find_last_of(L"\\/") + 1);
        const auto signer_module = LoadLibraryExW((folder + L"dxil.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        const auto compiler_module = LoadLibraryExW((folder + L"dxcompiler.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!signer_module || !compiler_module)
            return false;
        const auto create = reinterpret_cast<Create>(GetProcAddress(compiler_module, "DxcCreateInstance"));
        const auto sign = reinterpret_cast<Create>(GetProcAddress(signer_module, "DxcCreateInstance"));
        if (!create || !sign)
            return false;
        CreateDirectoryW((folder + L"dither-cache\\").c_str(), nullptr);
        state = new State;
        state->create = create;
        state->sign = sign;
        state->cache = folder + L"dither-cache\\";
        state->name = name;
        state->log = log;
        state->gate = &gate;
        return true;
    }

    /// Queues the build of the signed shader produced by `transform` from the disassembled IR of `code` and returns at
    /// once. The dedicated worker thread looks the result up in memory and in `dither-cache` under the shader digest
    /// followed by `variant`, builds it with DXC when missing, and then calls `done` with the shader, or with null when
    /// the transform declines, the build fails or all requests expired. Identical requests share one build. Returns
    /// false, and never calls `done`, when the patcher is unavailable, stopped or stalled.
    bool request(const void *code, size_t size, std::string_view variant, Transform transform, Completion done,
                 bool visible = false, StillWanted current = {})
    {
        return enqueue(code, size, variant, std::move(transform), std::move(done), visible, std::move(current));
    }

    /// Queues `code` as a finished shader and returns at once. The worker thread calls `done` with a copy of it under
    /// the same quiet gate as `request`, without DXC and without the cache, one job per distinct `variant`. Returns false,
    /// and never calls `done`, when the patcher is unavailable, stopped or stalled.
    bool defer(const void *code, size_t size, std::string_view variant, Completion done)
    {
        return enqueue(code, size, variant, nullptr, std::move(done), false, {});
    }

    /// Marks pipeline creation activity. The worker starts no background job until none has been marked for 3 s
    /// and frames are presented again, so level loads keep the CPU and the driver to themselves.
    void busy() { gate.busy(GetTickCount64()); }

    /// Marks a presented frame for the quiet gate and the stall clock. Meant for every presented frame.
    void presented() { gate.presented(GetTickCount64()); }

    /// True when no pipeline was created for 3 s and frames are flowing, the condition for background work.
    bool settled() const { return gate.open(GetTickCount64()); }

    /// Names the running job once when it has been busy for more than 2 s of presented frames, even if it never
    /// returns. Never blocks: skips the check while the worker holds the queue lock. Meant for every presented frame.
    void watch()
    {
        if (!state || !TryAcquireSRWLockExclusive(&state->lock))
            return;
        const auto now = gate.clock();
        const bool slow = state->backlog.notice_slow(now, slow_after_ms);
        const auto key = slow ? state->backlog.stalled_key() : std::string();
        const auto elapsed = state->backlog.running_for(now);
        ReleaseSRWLockExclusive(&state->lock);
        if (slow)
            state->say("running key=" + key + " ms=" + std::to_string(elapsed));
    }

    /// Logs the queue counters and reports a stall once. Safe on any thread.
    void summarize()
    {
        if (!state)
            return;
        AcquireSRWLockExclusive(&state->lock);
        const auto stall = state->backlog.notice_stall(gate.clock()) ? state->backlog.stalled_key() : std::string();
        ReleaseSRWLockExclusive(&state->lock);
        if (!stall.empty())
            state->say("stalled key=" + stall);
        const auto now = counts();
        char row[192];
        std::snprintf(row, sizeof(row), "queue pending=%u built=%u loaded=%u skipped=%u failed=%u slow=%u refused=%u",
                      now.pending, now.built, now.loaded, now.skipped, now.failed, now.slow, now.refused);
        state->say(row);
    }

    Counts counts() const
    {
        if (!state)
            return {};
        AcquireSRWLockShared(&state->lock);
        const auto pending = state->backlog.pending();
        ReleaseSRWLockShared(&state->lock);
        return {pending, state->built.load(), state->loaded.load(), state->skipped.load(), state->failed.load(),
                state->slow.load(), state->refused.load()};
    }

    /// Asks the worker to drop its queue and exit after the job it runs. Never waits for it.
    void stop()
    {
        if (!state)
            return;
        state->stopping.store(true);
        WakeAllConditionVariable(&state->wake);
    }

    bool stopped() const { return !state || state->stopping.load(); }

    bool accepting() const
    {
        if (stopped() || !TryAcquireSRWLockShared(&state->lock))
            return false;
        const bool available = !state->backlog.stalled(gate.clock());
        ReleaseSRWLockShared(&state->lock);
        return available;
    }

private:
    bool enqueue(const void *code, size_t size, std::string_view variant, Transform transform, Completion done,
                 bool visible, StillWanted current)
    {
        if (!state || state->stopping.load())
            return false;
        if (!visible)
            busy();
        auto key = fingerprint(code, size) + "-" + std::string(variant);
        if (key.size() < 64)
            return false;
        const auto data = static_cast<const uint8_t *>(code);
        Work work{std::vector<uint8_t>(data, data + size), std::move(transform)};
        AcquireSRWLockExclusive(&state->lock);
        const auto now = gate.clock();
        const auto admission = state->backlog.admit(std::move(key), std::move(work), {std::move(done), std::move(current)}, now, visible);
        const bool refused = admission == Admission::stalled;
        const auto stall = refused && state->backlog.notice_stall(now) ? state->backlog.stalled_key() : std::string();
        const bool running = !refused && state->launch();
        if (admission == Admission::queued || visible)
            WakeConditionVariable(&state->wake);
        ReleaseSRWLockExclusive(&state->lock);
        if (!stall.empty())
            state->say("stalled key=" + stall);
        if (refused)
            ++state->refused;
        return running;
    }

    struct Work {
        std::vector<uint8_t> code;
        Transform transform;
    };
    struct Waiter {
        Completion done;
        StillWanted current;
    };
    using Queue = Backlog<Work, Waiter>;
    using Admission = Queue::Admission;

    struct State {
        Create create = nullptr, sign = nullptr;
        void *library = nullptr, *compiler = nullptr, *assembler = nullptr, *validator = nullptr;
        std::wstring cache;
        std::string name;
        Log log = nullptr;
        mutable SRWLOCK lock = SRWLOCK_INIT;
        CONDITION_VARIABLE wake = CONDITION_VARIABLE_INIT;
        Queue backlog{stall_after_ms};
        std::unordered_map<std::string, Shader> shaders;
        std::atomic<unsigned> built{0}, loaded{0}, skipped{0}, failed{0}, slow{0}, refused{0};
        std::atomic<bool> stopping{false};
        const QuietGate *gate = nullptr;
        bool started = false;

        void say(const std::string &message) const
        {
            const auto line = name + " " + message;
            log(line.c_str());
        }

        bool launch()
        {
            if (started)
                return true;
            HMODULE module = nullptr;
            const auto anchor = reinterpret_cast<LPCWSTR>(&State::run);
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, anchor, &module))
                return refuse_all();
            worker_module = module;
            const auto thread = CreateThread(nullptr, 0, &State::run, this, 0, nullptr);
            if (!thread) {
                FreeLibrary(module);
                return refuse_all();
            }
            CloseHandle(thread);
            return started = true;
        }

        bool refuse_all()
        {
            stopping.store(true);
            backlog.clear();
            return false;
        }

        HMODULE worker_module = nullptr;

        static DWORD WINAPI run(void *context)
        {
            auto &state = *static_cast<State *>(context);
            state.say("worker started");
            const bool tools = state.create_tools();
            for (;;) {
                AcquireSRWLockExclusive(&state.lock);
                while (!state.stopping.load() && state.backlog.idle())
                    SleepConditionVariableSRW(&state.wake, &state.lock, INFINITE, 0);
                if (state.stopping.load()) {
                    state.backlog.clear();
                    ReleaseSRWLockExclusive(&state.lock);
                    break;
                }
                if (const auto wait = state.gate->wait(GetTickCount64(), state.backlog.visible_pending())) {
                    SleepConditionVariableSRW(&state.wake, &state.lock, static_cast<DWORD>(wait), 0);
                    ReleaseSRWLockExclusive(&state.lock);
                    continue;
                }
                auto &job = *state.backlog.start(state.gate->clock());
                const bool needed = std::any_of(job.waiters.begin(), job.waiters.end(), [](const Waiter &waiter) {
                    return !waiter.current || waiter.current();
                });
                Shader shader;
                if (needed) {
                    const auto key = job.key;
                    const auto work = std::move(job.payload);
                    ReleaseSRWLockExclusive(&state.lock);
                    const auto started_at = GetTickCount64();
                    shader = work.transform ? state.produce(key, work, tools) : std::make_shared<const std::vector<uint8_t>>(work.code);
                    state.time(key, GetTickCount64() - started_at);
                    AcquireSRWLockExclusive(&state.lock);
                }
                const auto waiters = state.backlog.finish();
                ReleaseSRWLockExclusive(&state.lock);
                for (const auto &waiter : waiters) {
                    if (state.stopping.load())
                        break;
                    waiter.done(shader);
                }
                AcquireSRWLockExclusive(&state.lock);
                state.backlog.settle();
                ReleaseSRWLockExclusive(&state.lock);
            }
            FreeLibraryAndExitThread(state.worker_module, 0);
        }

        void time(const std::string &key, uint64_t elapsed)
        {
            if (elapsed <= slow_after_ms)
                return;
            ++slow;
            say("slow key=" + key + " ms=" + std::to_string(elapsed));
        }

        bool create_tools()
        {
            return SUCCEEDED(create(library_class, library_interface, &library)) &&
                   SUCCEEDED(create(compiler_class, compiler_interface, &compiler)) &&
                   SUCCEEDED(create(assembler_class, assembler_interface, &assembler)) &&
                   SUCCEEDED(sign(validator_class, validator_interface, &validator));
        }

        Shader produce(const std::string &key, const Work &work, bool tools)
        {
            const auto found = shaders.find(key);
            if (found != shaders.end())
                return found->second;
            const auto shader = fresh(key, work, tools);
            shaders.emplace(key, shader);
            return shader;
        }

        Shader fresh(const std::string &key, const Work &work, bool tools)
        {
            if (!tools) {
                ++failed;
                return nullptr;
            }
            if (auto shader = cached(key))
                return shader;
            auto shader = build(work);
            if (shader)
                store(key, *shader);
            return shader;
        }

        Shader build(const Work &work)
        {
            Held source, listing, result, container, outcome;
            auto pinned = [&](const void *data, size_t length, void **blob) {
                return SUCCEEDED(call<HRESULT>(library, 6, data, static_cast<UINT32>(length), utf8, blob));
            };
            if (!pinned(work.code.data(), work.code.size(), source.out()) ||
                FAILED(call<HRESULT>(compiler, 5, source.object, listing.out()))) {
                ++failed;
                return nullptr;
            }
            auto text = bytes(listing.object);
            while (!text.empty() && text.back() == '\0')
                text.remove_suffix(1);
            const auto ir = work.transform(text);
            if (!ir) {
                ++skipped;
                return nullptr;
            }
            Held assembled_source;
            if (!pinned(ir->data(), ir->size(), assembled_source.out()) ||
                FAILED(call<HRESULT>(assembler, 3, assembled_source.object, result.out())) || !succeeded(result.object) ||
                FAILED(call<HRESULT>(result.object, 4, container.out())) || !container.object) {
                ++failed;
                return nullptr;
            }
            const auto view = bytes(container.object);
            auto shader = std::make_shared<std::vector<uint8_t>>(view.begin(), view.end());
            Held signing;
            if (!pinned(shader->data(), shader->size(), signing.out()) ||
                FAILED(call<HRESULT>(validator, 3, signing.object, in_place_edit, outcome.out())) || !succeeded(outcome.object)) {
                ++failed;
                return nullptr;
            }
            ++built;
            return shader;
        }

        static bool succeeded(void *result)
        {
            HRESULT status = E_FAIL;
            return SUCCEEDED(call<HRESULT>(result, 3, &status)) && SUCCEEDED(status);
        }

        std::wstring path(const std::string &key) const
        {
            return cache + std::wstring(key.begin(), key.end()) + L".dxil";
        }

        Shader cached(const std::string &key)
        {
            const auto file = CreateFileW(path(key).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE)
                return nullptr;
            LARGE_INTEGER size{};
            Shader result;
            if (GetFileSizeEx(file, &size) && size.QuadPart > 32 && size.QuadPart < (1 << 20)) {
                auto data = std::make_shared<std::vector<uint8_t>>(size.LowPart);
                DWORD read = 0;
                const bool complete = ReadFile(file, data->data(), size.LowPart, &read, nullptr) && read == size.LowPart;
                if (complete && !std::memcmp(data->data(), "DXBC", 4))
                    result = std::move(data);
            }
            CloseHandle(file);
            if (result)
                ++loaded;
            return result;
        }

        void store(const std::string &key, const std::vector<uint8_t> &shader)
        {
            const auto target = path(key);
            const auto partial = target + L".part";
            const auto file = CreateFileW(partial.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE)
                return;
            DWORD written = 0;
            const bool complete = WriteFile(file, shader.data(), static_cast<DWORD>(shader.size()), &written, nullptr) &&
                                  written == shader.size();
            CloseHandle(file);
            if (!complete || !MoveFileExW(partial.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING))
                DeleteFileW(partial.c_str());
        }
    };

    State *state = nullptr;
    QuietGate gate;
};
}
