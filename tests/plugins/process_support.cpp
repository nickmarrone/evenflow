// SPDX-License-Identifier: AGPL-3.0-or-later

#include "process_support.hpp"

#include <catch2/catch_test_macros.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <signal.h>
#include <sys/wait.h>
#endif

namespace evenflow::test {

#ifdef _WIN32

void kill_process(std::int64_t id)
{
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, static_cast<DWORD>(id));
    REQUIRE(process != nullptr);
    TerminateProcess(process, 9);
    WaitForSingleObject(process, 10'000);
    CloseHandle(process);
}

#else

namespace {

// A signal only asks: until the change is reported the process may still
// answer. WNOWAIT leaves the report for the engine's own checks on its process.
void signal_and_wait(std::int64_t id, int signal, int change)
{
    REQUIRE(::kill(static_cast<pid_t>(id), signal) == 0);
    siginfo_t reported{};
    const bool changed =
        ::waitid(P_PID, static_cast<id_t>(id), &reported, change | WNOWAIT) == 0;
    // A thread of the engine's may have taken the report of its end first: it is gone then.
    const bool taken = !changed && errno == ECHILD && signal == SIGKILL;
    REQUIRE((changed || taken));
}

} // namespace

void kill_process(std::int64_t id)
{
    signal_and_wait(id, SIGKILL, WEXITED);
}

void stop_process(std::int64_t id)
{
    signal_and_wait(id, SIGSTOP, WSTOPPED);
}

// Nothing to wait for: what it does next shows that it is going again.
void resume_process(std::int64_t id)
{
    REQUIRE(::kill(static_cast<pid_t>(id), SIGCONT) == 0);
}

#endif

} // namespace evenflow::test
