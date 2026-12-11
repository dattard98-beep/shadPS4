// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <fmt/format.h>
#include "common/logging/log.h"
#include "common/thread.h"
#include "mt_watchdog.h"

#ifdef _WIN32
#include <windows.h>
// clang-format off
#include <tlhelp32.h>
// clang-format on
#endif

namespace MtWatchdog {
std::atomic<std::uint64_t> progress{0};

#ifdef _WIN32
namespace {
constexpr int MaxFrames = 24;

struct Stack {
    DWORD id;
    std::string name;
    std::array<std::uint64_t, MaxFrames> frames;
    int count;
};

std::string Describe(std::uint64_t address) {
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(address), &module)) {
        return fmt::format("guest 0x{:x}", address);
    }
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(module, path, MAX_PATH);
    std::wstring file{path};
    file = file.substr(file.find_last_of(L"\\/") + 1);
    return fmt::format("{}+0x{:x}", std::string(file.begin(), file.end()),
                       address - reinterpret_cast<std::uint64_t>(module));
}

std::string ThreadName(HANDLE thread) {
    PWSTR text{};
    std::string name;
    if (SUCCEEDED(GetThreadDescription(thread, &text)) && text) {
        for (const wchar_t* c = text; *c; ++c) {
            name.push_back(*c < 128 ? static_cast<char>(*c) : '?');
        }
        LocalFree(text);
    }
    return name;
}

void Dump(int round) {
    const DWORD self = GetCurrentThreadId();
    const DWORD pid = GetCurrentProcessId();
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return;
    }
    std::vector<Stack> stacks;
    stacks.reserve(512);
    THREADENTRY32 entry{.dwSize = sizeof(entry)};
    for (bool ok = Thread32First(snapshot, &entry); ok; ok = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != pid || entry.th32ThreadID == self) {
            continue;
        }
        const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT |
                                             THREAD_QUERY_LIMITED_INFORMATION,
                                         FALSE, entry.th32ThreadID);
        if (!thread) {
            continue;
        }
        Stack stack{.id = entry.th32ThreadID, .name = ThreadName(thread), .frames = {}, .count = 0};
        if (SuspendThread(thread) != static_cast<DWORD>(-1)) {
            CONTEXT context{};
            context.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(thread, &context)) {
                while (stack.count < MaxFrames && context.Rip) {
                    stack.frames[stack.count++] = context.Rip;
                    DWORD64 base{};
                    const auto* function = RtlLookupFunctionEntry(context.Rip, &base, nullptr);
                    if (!function) {
                        break;
                    }
                    void* handler{};
                    DWORD64 frame{};
                    RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip,
                                     const_cast<PRUNTIME_FUNCTION>(function), &context, &handler,
                                     &frame, nullptr);
                }
            }
            ResumeThread(thread);
        }
        CloseHandle(thread);
        stacks.push_back(std::move(stack));
    }
    CloseHandle(snapshot);
    LOG_WARNING(Loader, "Watchdog: no frame for a while (dump {}), {} threads", round,
                stacks.size());
    for (const auto& stack : stacks) {
        std::string line;
        for (int i = 0; i < stack.count; ++i) {
            line += fmt::format(" {}", Describe(stack.frames[i]));
        }
        LOG_WARNING(Loader, "Watchdog: thread {} '{}':{}", stack.id, stack.name, line);
    }
}
} // namespace
#endif

void Start() {
#ifdef _WIN32
    static std::once_flag once;
    std::call_once(once, [] {
        std::thread([] {
            using namespace std::chrono;
            Common::SetCurrentThreadName("minustwo:Watchdog");
            std::uint64_t seen = progress.load();
            auto since = steady_clock::now();
            int round = 0;
            for (;;) {
                std::this_thread::sleep_for(seconds(2));
                const std::uint64_t now = progress.load();
                if (now != seen) {
                    seen = now;
                    since = steady_clock::now();
                    round = 0;
                    continue;
                }
                const auto stalled = steady_clock::now() - since;
                if (round < 3 && stalled > seconds(20) * (1 << round)) {
                    Dump(++round);
                }
            }
        }).detach();
    });
#endif
}
} // namespace MtWatchdog
