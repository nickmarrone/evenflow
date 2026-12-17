// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the engine and a Sandbox process (ADR 0005, ADR 0014) need from the
// operating system to work together: memory both map, a wake-up one process
// posts and the other waits for, and starting the Sandbox and knowing when it
// has gone. One implementation for POSIX systems (ipc_posix.cpp) and one for
// Windows (ipc_windows.cpp).
//
// Audio crosses in the shared memory, so a block costs no copy through the
// kernel; the signals only wake the other side. Posting never blocks, and the
// one wait the audio thread makes is bounded (PLG-11): see ADR 0014.

#include <evenflow/engine/realtime.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace evenflow::engine::ipc {

// Something the operating system refused: a name taken, a process that
// would not start. The message says what and why.
class IpcError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Room for one CrossProcessSignal inside shared memory. Where the platform
// keeps the signal itself in the memory (a semaphore on Linux, a counter on
// macOS) it lives here; on Windows the signal is a named kernel object and
// this stays unused.
struct alignas(64) SignalStorage {
    unsigned char bytes[64];
};

// Memory that two processes map. The process that creates it names it, the
// other opens it by that name; both see the same bytes at once.
class SharedMemory {
public:
    SharedMemory() = default;
    ~SharedMemory();
    SharedMemory(SharedMemory&& other) noexcept;
    SharedMemory& operator=(SharedMemory&& other) noexcept;
    SharedMemory(const SharedMemory&) = delete;
    SharedMemory& operator=(const SharedMemory&) = delete;

    // A new region of `size` bytes, all zero, under a name no other region
    // has. Throws IpcError.
    [[nodiscard]] static SharedMemory create(std::size_t size);
    // Maps the region another process created as `name`, which must be at
    // least `size` bytes. Throws IpcError.
    [[nodiscard]] static SharedMemory open(const std::string& name, std::size_t size);

    [[nodiscard]] void* data() const noexcept { return data_; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    // What another process opens it by: ASCII, without spaces.
    [[nodiscard]] const std::string& name() const noexcept { return name_; }

    // Removes the name, so that nothing more can open the region; whoever
    // has it mapped keeps it. The creator calls this once the other process
    // has opened it, and its destructor does in any case.
    void unlink() noexcept;

private:
    void close() noexcept;

    void* data_ = nullptr;
    std::size_t size_ = 0;
    std::string name_;
    bool owner_ = false;  // created it, so removes its name
#ifdef _WIN32
    void* handle_ = nullptr;  // the file mapping
#endif
};

// A counting wake-up between two processes: post() adds one, wait_for() takes
// one, waiting a bounded time for it. It holds the count itself, so a post
// that comes before the wait is not lost.
class CrossProcessSignal {
public:
    CrossProcessSignal() = default;
    ~CrossProcessSignal();
    CrossProcessSignal(CrossProcessSignal&& other) noexcept;
    CrossProcessSignal& operator=(CrossProcessSignal&& other) noexcept;
    CrossProcessSignal(const CrossProcessSignal&) = delete;
    CrossProcessSignal& operator=(const CrossProcessSignal&) = delete;

    // The process that created the shared memory sets the signal up in
    // `storage` (which lies in it), with a count of 0. `name` must be unique
    // to this signal; it is what the other process opens it by where the
    // platform needs a name. Throws IpcError.
    [[nodiscard]] static CrossProcessSignal create(SignalStorage& storage, const std::string& name);
    // The other process opens it. Throws IpcError.
    [[nodiscard]] static CrossProcessSignal open(SignalStorage& storage, const std::string& name);

    // Adds one to the count and wakes a waiter. Never blocks, allocates or
    // locks, so the audio thread may call it.
    void post() noexcept EVENFLOW_REALTIME;
    // Takes one from the count, waiting up to `timeout` for it to be above 0:
    // true if it took one, false if the time ran out. Never allocates or
    // locks; the wait is the one ADR 0014 allows the audio thread.
    [[nodiscard]] bool wait_for(std::chrono::nanoseconds timeout) noexcept EVENFLOW_REALTIME;

private:
    void* object_ = nullptr;  // the semaphore, counter or kernel handle
};

// A process this one started, such as a Sandbox. Ending the object ends the
// process, if it still runs.
class ChildProcess {
public:
    ChildProcess() = default;
    ~ChildProcess();
    ChildProcess(ChildProcess&& other) noexcept;
    ChildProcess& operator=(ChildProcess&& other) noexcept;
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    // Starts `executable` with `arguments` (ASCII), with no standard input or
    // output; its error output is this process's. Throws IpcError.
    [[nodiscard]] static ChildProcess start(const std::filesystem::path& executable,
                                            const std::vector<std::string>& arguments);

    // Whether it still runs. Once it has ended, it is false for good.
    [[nodiscard]] bool running() noexcept;
    // Waits up to `timeout` for it to end by itself; true if it has.
    [[nodiscard]] bool wait_for_exit(std::chrono::milliseconds timeout) noexcept;
    // Ends it at once, if it still runs, and waits until it has.
    void kill() noexcept;
    // Its process id, or 0 for none.
    [[nodiscard]] std::int64_t id() const noexcept { return id_; }

private:
    std::int64_t id_ = 0;
    bool ended_ = true;
#ifdef _WIN32
    void* handle_ = nullptr;  // the process
#endif
};

// This process's id.
[[nodiscard]] std::int64_t current_process_id() noexcept;

// Tells a child process whether the parent that started it still runs, so a
// Sandbox ends when the app does, even if the app was killed.
class ParentWatch {
public:
    // `parent` is the id the parent passed on the command line.
    explicit ParentWatch(std::int64_t parent);
    ~ParentWatch();
    ParentWatch(const ParentWatch&) = delete;
    ParentWatch& operator=(const ParentWatch&) = delete;
    ParentWatch(ParentWatch&&) = delete;
    ParentWatch& operator=(ParentWatch&&) = delete;

    [[nodiscard]] bool alive() const noexcept;

private:
#ifdef _WIN32
    void* handle_ = nullptr;  // the parent process
#else
    std::int64_t parent_ = 0;
#endif
};

// Starts a thread that ends this process, whatever its other threads are stuck
// in, once `parent` has been gone for `grace`. For a process that runs plugins:
// one that hangs must not outlive an app that was killed. Throws
// std::system_error if the thread cannot start.
void end_with_parent(std::int64_t parent, std::chrono::milliseconds grace);

} // namespace evenflow::engine::ipc
