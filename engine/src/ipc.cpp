// SPDX-License-Identifier: AGPL-3.0-or-later

// The part of ipc.hpp that is the same on every system.

#include <evenflow/engine/ipc.hpp>

#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace evenflow::engine::ipc {

namespace {

constexpr int orphaned_exit_code = 1;

[[noreturn]] void end_this_process() noexcept
{
#ifdef _WIN32
    // Not ExitProcess or _Exit: they wait for the loader's lock, which a plugin
    // that hangs while it loads holds.
    TerminateProcess(GetCurrentProcess(), orphaned_exit_code);
    for (;;) {
        Sleep(INFINITE);
    }
#else
    ::_exit(orphaned_exit_code);
#endif
}

} // namespace

void end_with_parent(std::int64_t parent, std::chrono::milliseconds grace)
{
    std::thread([parent, grace] {
        const ParentWatch watch(parent);
        while (watch.alive()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        std::this_thread::sleep_for(grace);
        end_this_process();
    }).detach();
}

} // namespace evenflow::engine::ipc
