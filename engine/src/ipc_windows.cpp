// SPDX-License-Identifier: AGPL-3.0-or-later

// The Windows side of <evenflow/engine/ipc.hpp> (ADR 0014).
//
// Shared memory is a named file mapping backed by the paging file; a signal is
// a named semaphore; children are started with CreateProcessW. Names live in
// the session's Local\ namespace and go when the last handle to them closes.

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/path_text.hpp>

#include "process.hpp"

#include <algorithm>
#include <atomic>
#include <climits>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace evenflow::engine::ipc {

namespace {

std::string error_text(DWORD error)
{
    return "error " + std::to_string(error);
}

std::wstring wide(const std::string& ascii)
{
    return std::wstring(ascii.begin(), ascii.end());
}

} // namespace

// ---- SharedMemory ------------------------------------------------------------

SharedMemory::~SharedMemory()
{
    close();
}

SharedMemory::SharedMemory(SharedMemory&& other) noexcept
    : data_(other.data_), size_(other.size_), name_(std::move(other.name_)), owner_(other.owner_),
      handle_(other.handle_)
{
    other.data_ = nullptr;
    other.size_ = 0;
    other.owner_ = false;
    other.handle_ = nullptr;
}

SharedMemory& SharedMemory::operator=(SharedMemory&& other) noexcept
{
    if (this != &other) {
        close();
        data_ = other.data_;
        size_ = other.size_;
        name_ = std::move(other.name_);
        owner_ = other.owner_;
        handle_ = other.handle_;
        other.data_ = nullptr;
        other.size_ = 0;
        other.owner_ = false;
        other.handle_ = nullptr;
    }
    return *this;
}

SharedMemory SharedMemory::create(std::size_t size)
{
    static std::atomic<std::uint32_t> counter{0};
    const auto size64 = static_cast<std::uint64_t>(size);
    for (int attempt = 0; attempt < 100; ++attempt) {
        const std::string name = "Local\\evenflow-" + std::to_string(GetCurrentProcessId()) + "-" +
                                 std::to_string(counter.fetch_add(1));
        HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                            static_cast<DWORD>(size64 >> 32),
                                            static_cast<DWORD>(size64 & 0xFFFFFFFFu),
                                            wide(name).c_str());
        const DWORD error = GetLastError();
        if (mapping == nullptr) {
            throw IpcError("cannot create shared memory: " + error_text(error));
        }
        if (error == ERROR_ALREADY_EXISTS) {
            CloseHandle(mapping);
            continue;
        }
        // The paging file hands out zeroed pages.
        void* data = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size);
        if (data == nullptr) {
            const DWORD map_error = GetLastError();
            CloseHandle(mapping);
            throw IpcError("cannot map shared memory: " + error_text(map_error));
        }
        SharedMemory memory;
        memory.data_ = data;
        memory.size_ = size;
        memory.name_ = name;
        memory.owner_ = true;
        memory.handle_ = mapping;
        return memory;
    }
    throw IpcError("cannot find a free name for shared memory");
}

SharedMemory SharedMemory::open(const std::string& name, std::size_t size)
{
    HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, wide(name).c_str());
    if (mapping == nullptr) {
        throw IpcError("cannot open shared memory " + name + ": " + error_text(GetLastError()));
    }
    void* data = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (data == nullptr) {
        const DWORD error = GetLastError();
        CloseHandle(mapping);
        throw IpcError("cannot map shared memory " + name + ": " + error_text(error));
    }
    SharedMemory memory;
    memory.data_ = data;
    memory.size_ = size;
    memory.name_ = name;
    memory.handle_ = mapping;
    return memory;
}

void SharedMemory::unlink() noexcept
{
    // A name lasts as long as some process holds the mapping open; nothing
    // can remove it sooner.
    owner_ = false;
}

void SharedMemory::close() noexcept
{
    if (data_ != nullptr) {
        UnmapViewOfFile(data_);
        data_ = nullptr;
        size_ = 0;
    }
    if (handle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
    owner_ = false;
}

// ---- CrossProcessSignal ---------------------------------------------------------

CrossProcessSignal CrossProcessSignal::create(SignalStorage&, const std::string& name)
{
    HANDLE semaphore = CreateSemaphoreW(nullptr, 0, LONG_MAX, wide(name).c_str());
    const DWORD error = GetLastError();
    if (semaphore == nullptr) {
        throw IpcError("cannot create semaphore " + name + ": " + error_text(error));
    }
    if (error == ERROR_ALREADY_EXISTS) {
        CloseHandle(semaphore);
        throw IpcError("a semaphore named " + name + " already exists");
    }
    CrossProcessSignal signal;
    signal.object_ = semaphore;
    return signal;
}

CrossProcessSignal CrossProcessSignal::open(SignalStorage&, const std::string& name)
{
    HANDLE semaphore =
        OpenSemaphoreW(SEMAPHORE_MODIFY_STATE | SYNCHRONIZE, FALSE, wide(name).c_str());
    if (semaphore == nullptr) {
        throw IpcError("cannot open semaphore " + name + ": " + error_text(GetLastError()));
    }
    CrossProcessSignal signal;
    signal.object_ = semaphore;
    return signal;
}

CrossProcessSignal::~CrossProcessSignal()
{
    if (object_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(object_));
    }
}

CrossProcessSignal::CrossProcessSignal(CrossProcessSignal&& other) noexcept
    : object_(other.object_)
{
    other.object_ = nullptr;
}

CrossProcessSignal& CrossProcessSignal::operator=(CrossProcessSignal&& other) noexcept
{
    if (this != &other) {
        if (object_ != nullptr) {
            CloseHandle(static_cast<HANDLE>(object_));
        }
        object_ = other.object_;
        other.object_ = nullptr;
    }
    return *this;
}

void CrossProcessSignal::post() noexcept EVENFLOW_REALTIME
{
    ReleaseSemaphore(static_cast<HANDLE>(object_), 1, nullptr);
}

bool CrossProcessSignal::wait_for(std::chrono::nanoseconds timeout) noexcept EVENFLOW_REALTIME
{
    // Whole milliseconds, rounded up, so the wait is never shorter than asked.
    const auto nanoseconds = std::max<std::int64_t>(timeout.count(), 0);
    const auto milliseconds =
        std::min<std::int64_t>((nanoseconds + 999'999) / 1'000'000, INFINITE - 1);
    return WaitForSingleObject(static_cast<HANDLE>(object_), static_cast<DWORD>(milliseconds)) ==
           WAIT_OBJECT_0;
}

// ---- ChildProcess -------------------------------------------------------------

ChildProcess::~ChildProcess()
{
    kill();
    if (handle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(handle_));
    }
}

ChildProcess::ChildProcess(ChildProcess&& other) noexcept
    : id_(other.id_), ended_(other.ended_), handle_(other.handle_)
{
    other.id_ = 0;
    other.ended_ = true;
    other.handle_ = nullptr;
}

ChildProcess& ChildProcess::operator=(ChildProcess&& other) noexcept
{
    if (this != &other) {
        kill();
        if (handle_ != nullptr) {
            CloseHandle(static_cast<HANDLE>(handle_));
        }
        id_ = other.id_;
        ended_ = other.ended_;
        handle_ = other.handle_;
        other.id_ = 0;
        other.ended_ = true;
        other.handle_ = nullptr;
    }
    return *this;
}

ChildProcess ChildProcess::start(const std::filesystem::path& executable,
                                 const std::vector<std::string>& arguments)
{
    std::wstring command_line = detail::quote_argument(executable.native());
    for (const std::string& argument : arguments) {
        command_line += L' ';
        command_line += detail::quote_argument(wide(argument));
    }

    // Standard input, output and error all go to NUL.
    SECURITY_ATTRIBUTES inheritable{};
    inheritable.nLength = sizeof inheritable;
    inheritable.bInheritHandle = TRUE;
    HANDLE null_device = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    const bool have_null = null_device != INVALID_HANDLE_VALUE;
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    if (have_null) {
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = null_device;
        startup.hStdOutput = null_device;
        startup.hStdError = null_device;
    }
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(executable.c_str(), command_line.data(), nullptr, nullptr,
                                        have_null ? TRUE : FALSE, CREATE_NO_WINDOW, nullptr,
                                        nullptr, &startup, &process);
    const DWORD error = GetLastError();
    if (have_null) {
        CloseHandle(null_device);
    }
    if (!started) {
        throw IpcError("cannot start " + utf8(executable) + ": " + error_text(error));
    }
    CloseHandle(process.hThread);
    ChildProcess child;
    child.id_ = static_cast<std::int64_t>(process.dwProcessId);
    child.ended_ = false;
    child.handle_ = process.hProcess;
    return child;
}

bool ChildProcess::running() noexcept
{
    if (ended_ || handle_ == nullptr) {
        return false;
    }
    if (WaitForSingleObject(static_cast<HANDLE>(handle_), 0) != WAIT_TIMEOUT) {
        ended_ = true;
    }
    return !ended_;
}

bool ChildProcess::wait_for_exit(std::chrono::milliseconds timeout) noexcept
{
    if (!running()) {
        return true;
    }
    const auto milliseconds =
        std::clamp<std::chrono::milliseconds::rep>(timeout.count(), 0, INFINITE - 1);
    if (WaitForSingleObject(static_cast<HANDLE>(handle_), static_cast<DWORD>(milliseconds)) ==
        WAIT_OBJECT_0) {
        ended_ = true;
    }
    return ended_;
}

void ChildProcess::kill() noexcept
{
    if (!running()) {
        return;
    }
    TerminateProcess(static_cast<HANDLE>(handle_), 1);
    WaitForSingleObject(static_cast<HANDLE>(handle_), INFINITE);
    ended_ = true;
}

std::int64_t current_process_id() noexcept
{
    return static_cast<std::int64_t>(GetCurrentProcessId());
}

// ---- ParentWatch ---------------------------------------------------------------

ParentWatch::ParentWatch(std::int64_t parent)
{
    // Opened while the parent runs, so the handle stays its own even if the
    // id is later reused.
    handle_ = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(parent));
}

ParentWatch::~ParentWatch()
{
    if (handle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(handle_));
    }
}

bool ParentWatch::alive() const noexcept
{
    return handle_ != nullptr &&
           WaitForSingleObject(static_cast<HANDLE>(handle_), 0) == WAIT_TIMEOUT;
}

} // namespace evenflow::engine::ipc
