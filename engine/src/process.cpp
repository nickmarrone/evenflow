// SPDX-License-Identifier: AGPL-3.0-or-later

#include "process.hpp"

#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#endif
#endif

#if !defined(_WIN32) && !defined(__APPLE__)
extern char** environ;
#endif

namespace evenflow::engine::detail {

#ifdef _WIN32

std::wstring quote_argument(const std::wstring& argument)
{
    std::wstring result = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        if (c == L'"') {
            result.append(backslashes * 2 + 1, L'\\');
        } else {
            result.append(backslashes, L'\\');
        }
        backslashes = 0;
        result.push_back(c);
    }
    result.append(backslashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

StartedChild start_child(const std::filesystem::path& executable, std::wstring command_line)
{
    // The child's standard handles all go to NUL.
    SECURITY_ATTRIBUTES inheritable{};
    inheritable.nLength = sizeof inheritable;
    inheritable.bInheritHandle = TRUE;
    HANDLE null_device = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    // Without the list a child gets every inheritable handle there is, and the C++
    // library's files are: one that is open now would stay open, and could not be renamed
    // or replaced, for as long as the child runs.
    std::vector<unsigned char> memory;
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
    if (null_device != INVALID_HANDLE_VALUE) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size); // says how much it takes
        memory.resize(size);
        auto* const made = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        if (InitializeProcThreadAttributeList(made, 1, 0, &size)) {
            list = made;
        }
    }
    const bool passes_null =
        list != nullptr
        && UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &null_device,
                                     sizeof null_device, nullptr, nullptr);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb =
        static_cast<DWORD>(passes_null ? sizeof startup : sizeof startup.StartupInfo);
    if (passes_null) {
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = null_device;
        startup.StartupInfo.hStdOutput = null_device;
        startup.StartupInfo.hStdError = null_device;
        startup.lpAttributeList = list;
    }
    const DWORD flags = CREATE_NO_WINDOW | (passes_null ? EXTENDED_STARTUPINFO_PRESENT : 0UL);
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(executable.c_str(), command_line.data(), nullptr, nullptr,
                                        passes_null ? TRUE : FALSE, flags, nullptr, nullptr,
                                        &startup.StartupInfo, &process);
    const DWORD error = GetLastError();
    if (list != nullptr) {
        DeleteProcThreadAttributeList(list);
    }
    if (null_device != INVALID_HANDLE_VALUE) {
        CloseHandle(null_device);
    }
    if (!started) {
        return {.process = nullptr, .id = 0, .error = error};
    }
    CloseHandle(process.hThread);
    return {.process = process.hProcess, .id = process.dwProcessId, .error = 0};
}

ProcessOutcome run_process(const std::filesystem::path& executable,
                           const std::vector<std::filesystem::path>& arguments,
                           std::chrono::milliseconds timeout, const std::atomic<bool>* cancel)
{
    ProcessOutcome outcome;

    std::wstring command_line = quote_argument(executable.native());
    for (const auto& argument : arguments) {
        command_line += L' ';
        command_line += quote_argument(argument.native());
    }

    const StartedChild child = start_child(executable, std::move(command_line));
    if (child.process == nullptr) {
        outcome.state = ProcessOutcome::State::not_started;
        outcome.detail =
            "cannot start " + utf8(executable) + ": error " + std::to_string(child.error);
        return outcome;
    }
    const HANDLE process = child.process;

    // Waits in short slices, so a cancel is noticed promptly.
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        const auto slice = static_cast<DWORD>(
            std::clamp<std::chrono::milliseconds::rep>(left.count(), 0, 10));
        if (WaitForSingleObject(process, slice) != WAIT_TIMEOUT) {
            break;
        }
        const bool cancelled = cancel != nullptr && cancel->load();
        if (cancelled || left.count() <= 0) {
            TerminateProcess(process, 1);
            WaitForSingleObject(process, INFINITE);
            outcome.state = cancelled ? ProcessOutcome::State::cancelled
                                      : ProcessOutcome::State::timed_out;
            CloseHandle(process);
            return outcome;
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(process, &code);
    CloseHandle(process);
    // Fatal exceptions (access violation, stack overflow, ...) end a process
    // with a code whose top bits are 0xC0000000.
    if ((code & 0xF0000000u) == 0xC0000000u) {
        outcome.state = ProcessOutcome::State::killed;
        outcome.detail = "ended by exception " + std::to_string(code);
    } else {
        outcome.state = ProcessOutcome::State::exited;
        outcome.exit_code = static_cast<int>(code);
    }
    return outcome;
}

#else

namespace {

char** process_environment()
{
#ifdef __APPLE__
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

} // namespace

ProcessOutcome run_process(const std::filesystem::path& executable,
                           const std::vector<std::filesystem::path>& arguments,
                           std::chrono::milliseconds timeout, const std::atomic<bool>* cancel)
{
    ProcessOutcome outcome;

    std::vector<std::string> storage;
    storage.push_back(executable.string());
    for (const auto& argument : arguments) {
        storage.push_back(argument.string());
    }
    std::vector<char*> argv;
    for (std::string& text : storage) {
        argv.push_back(text.data());
    }
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

    pid_t child = 0;
    const int error = posix_spawn(&child, storage[0].c_str(), &actions, nullptr, argv.data(),
                                  process_environment());
    posix_spawn_file_actions_destroy(&actions);
    if (error != 0) {
        outcome.state = ProcessOutcome::State::not_started;
        outcome.detail = "cannot start " + storage[0] + ": " + std::strerror(error);
        return outcome;
    }

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    auto pause = std::chrono::milliseconds(1);
    int status = 0;
    for (;;) {
        const pid_t finished = waitpid(child, &status, WNOHANG);
        if (finished == child) {
            break;
        }
        if (finished < 0 && errno != EINTR) {
            outcome.state = ProcessOutcome::State::not_started;
            outcome.detail = std::string{"cannot wait for the process: "} + std::strerror(errno);
            return outcome;
        }
        const bool cancelled = cancel != nullptr && cancel->load();
        if (cancelled || std::chrono::steady_clock::now() >= deadline) {
            kill(child, SIGKILL);
            while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
            }
            outcome.state = cancelled ? ProcessOutcome::State::cancelled
                                      : ProcessOutcome::State::timed_out;
            return outcome;
        }
        std::this_thread::sleep_for(pause);
        pause = std::min(pause * 2, std::chrono::milliseconds(20));
    }

    if (WIFEXITED(status)) {
        outcome.state = ProcessOutcome::State::exited;
        outcome.exit_code = WEXITSTATUS(status);
    } else {
        outcome.state = ProcessOutcome::State::killed;
        outcome.detail = WIFSIGNALED(status) ? "ended by signal " + std::to_string(WTERMSIG(status))
                                             : "ended abnormally";
    }
    return outcome;
}

#endif

} // namespace evenflow::engine::detail
