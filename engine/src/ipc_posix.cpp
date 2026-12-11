// SPDX-License-Identifier: AGPL-3.0-or-later

// The POSIX side of <evenflow/engine/ipc.hpp> (ADR 0014): Linux and macOS.
//
// Shared memory is a POSIX shared memory object (shm_open, mmap). The signal
// is a process-shared POSIX semaphore on Linux, and on macOS, which has no
// process-shared unnamed semaphores, a counter waited on with
// os_sync_wait_on_address (macOS 14.4 and later). Children are started with
// posix_spawn.

#include <evenflow/engine/ipc.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <new>
#include <thread>

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <crt_externs.h>
#if __has_include(<os/os_sync_wait_on_address.h>) && __has_include(<os/clock.h>)
#include <os/clock.h>
#include <os/os_sync_wait_on_address.h>
#define EVENFLOW_HAVE_OS_SYNC 1
#endif
#else
#include <semaphore.h>
extern char** environ;
#endif

namespace evenflow::engine::ipc {

namespace {

std::string error_text(int error)
{
    return std::strerror(error);
}

char** process_environment()
{
#if defined(__APPLE__)
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

} // namespace

// ---- SharedMemory ------------------------------------------------------------

SharedMemory::~SharedMemory()
{
    close();
}

SharedMemory::SharedMemory(SharedMemory&& other) noexcept
    : data_(other.data_), size_(other.size_), name_(std::move(other.name_)), owner_(other.owner_)
{
    other.data_ = nullptr;
    other.size_ = 0;
    other.owner_ = false;
}

SharedMemory& SharedMemory::operator=(SharedMemory&& other) noexcept
{
    if (this != &other) {
        close();
        data_ = other.data_;
        size_ = other.size_;
        name_ = std::move(other.name_);
        owner_ = other.owner_;
        other.data_ = nullptr;
        other.size_ = 0;
        other.owner_ = false;
    }
    return *this;
}

SharedMemory SharedMemory::create(std::size_t size)
{
    // Unique to this process and call; macOS allows names of up to 31 bytes.
    static std::atomic<std::uint32_t> counter{0};
    for (int attempt = 0; attempt < 100; ++attempt) {
        const std::string name = "/evf-" + std::to_string(::getpid()) + "-" +
                                 std::to_string(counter.fetch_add(1));
        const int fd = ::shm_open(name.c_str(), O_CREAT | O_EXCL | O_RDWR, S_IRUSR | S_IWUSR);
        if (fd < 0) {
            if (errno == EEXIST) {
                continue;  // left behind by an earlier process with this id
            }
            throw IpcError("cannot create shared memory: " + error_text(errno));
        }
        if (::ftruncate(fd, static_cast<off_t>(size)) != 0) {
            const int error = errno;
            ::close(fd);
            ::shm_unlink(name.c_str());
            throw IpcError("cannot size shared memory: " + error_text(error));
        }
        void* data = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        const int error = errno;
        ::close(fd);
        if (data == MAP_FAILED) {
            ::shm_unlink(name.c_str());
            throw IpcError("cannot map shared memory: " + error_text(error));
        }
        SharedMemory memory;
        memory.data_ = data;
        memory.size_ = size;
        memory.name_ = name;
        memory.owner_ = true;
        return memory;
    }
    throw IpcError("cannot find a free name for shared memory");
}

SharedMemory SharedMemory::open(const std::string& name, std::size_t size)
{
    const int fd = ::shm_open(name.c_str(), O_RDWR, 0);
    if (fd < 0) {
        throw IpcError("cannot open shared memory " + name + ": " + error_text(errno));
    }
    struct stat status {};
    if (::fstat(fd, &status) != 0 || status.st_size < 0 ||
        static_cast<std::size_t>(status.st_size) < size) {
        ::close(fd);
        throw IpcError("shared memory " + name + " is smaller than expected");
    }
    void* data = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    const int error = errno;
    ::close(fd);
    if (data == MAP_FAILED) {
        throw IpcError("cannot map shared memory " + name + ": " + error_text(error));
    }
    SharedMemory memory;
    memory.data_ = data;
    memory.size_ = size;
    memory.name_ = name;
    return memory;
}

void SharedMemory::unlink() noexcept
{
    if (owner_) {
        ::shm_unlink(name_.c_str());
        owner_ = false;
    }
}

void SharedMemory::close() noexcept
{
    if (data_ != nullptr) {
        ::munmap(data_, size_);
        data_ = nullptr;
        size_ = 0;
    }
    unlink();
}

// ---- CrossProcessSignal ---------------------------------------------------------

#if defined(__APPLE__)

// The count, in the shared memory. Waiters sleep on its address while it is 0.
using Counter = std::atomic<std::uint32_t>;
static_assert(sizeof(Counter) == sizeof(std::uint32_t) && Counter::is_always_lock_free);
static_assert(sizeof(Counter) <= sizeof(SignalStorage));

namespace {

bool os_sync_available() noexcept
{
#ifdef EVENFLOW_HAVE_OS_SYNC
    if (__builtin_available(macOS 14.4, *)) {
        return true;
    }
#endif
    return false;
}

void require_os_sync()
{
    if (!os_sync_available()) {
        throw IpcError("cross-process signals need macOS 14.4 or later");
    }
}

} // namespace

CrossProcessSignal CrossProcessSignal::create(SignalStorage& storage, const std::string&)
{
    require_os_sync();
    CrossProcessSignal signal;
    signal.object_ = new (storage.bytes) Counter{0};
    return signal;
}

CrossProcessSignal CrossProcessSignal::open(SignalStorage& storage, const std::string&)
{
    require_os_sync();
    CrossProcessSignal signal;
    signal.object_ = storage.bytes;
    return signal;
}

void CrossProcessSignal::post() noexcept EVENFLOW_REALTIME
{
    auto* counter = static_cast<Counter*>(object_);
    counter->fetch_add(1, std::memory_order_release);
#ifdef EVENFLOW_HAVE_OS_SYNC
    if (__builtin_available(macOS 14.4, *)) {
        os_sync_wake_by_address_any(object_, sizeof(Counter), OS_SYNC_WAKE_BY_ADDRESS_SHARED);
    }
#endif
}

bool CrossProcessSignal::wait_for(std::chrono::nanoseconds timeout) noexcept EVENFLOW_REALTIME
{
    auto* counter = static_cast<Counter*>(object_);
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        std::uint32_t count = counter->load(std::memory_order_acquire);
        while (count > 0) {
            if (counter->compare_exchange_weak(count, count - 1, std::memory_order_acq_rel)) {
                return true;
            }
        }
        const auto left = deadline - std::chrono::steady_clock::now();
        if (left <= std::chrono::nanoseconds::zero()) {
            return false;
        }
#ifdef EVENFLOW_HAVE_OS_SYNC
        if (__builtin_available(macOS 14.4, *)) {
            // Sleeps only while the count is still 0; a post in between
            // wakes it at once. Woken or timed out, the loop looks again.
            os_sync_wait_on_address_with_timeout(
                object_, 0, sizeof(Counter), OS_SYNC_WAIT_ON_ADDRESS_SHARED,
                OS_CLOCK_MACH_ABSOLUTE_TIME, static_cast<std::uint64_t>(left.count()));
            continue;
        }
#endif
        return false;  // unreachable: create() and open() refuse without it
    }
}

#else

static_assert(sizeof(sem_t) <= sizeof(SignalStorage));

CrossProcessSignal CrossProcessSignal::create(SignalStorage& storage, const std::string&)
{
    auto* semaphore = reinterpret_cast<sem_t*>(storage.bytes);
    // Shared between processes (pshared), starting at 0.
    if (::sem_init(semaphore, 1, 0) != 0) {
        throw IpcError("cannot create a cross-process semaphore: " + error_text(errno));
    }
    CrossProcessSignal signal;
    signal.object_ = semaphore;
    return signal;
}

CrossProcessSignal CrossProcessSignal::open(SignalStorage& storage, const std::string&)
{
    CrossProcessSignal signal;
    signal.object_ = reinterpret_cast<sem_t*>(storage.bytes);
    return signal;
}

void CrossProcessSignal::post() noexcept EVENFLOW_REALTIME
{
    // glibc: an atomic increment, and a futex wake only if someone waits.
    ::sem_post(static_cast<sem_t*>(object_));
}

bool CrossProcessSignal::wait_for(std::chrono::nanoseconds timeout) noexcept EVENFLOW_REALTIME
{
    auto* semaphore = static_cast<sem_t*>(object_);
    timespec deadline{};
    ::clock_gettime(CLOCK_MONOTONIC, &deadline);
    const auto nanoseconds = timeout.count() > 0 ? timeout.count() : 0;
    deadline.tv_sec += static_cast<time_t>(nanoseconds / 1'000'000'000);
    deadline.tv_nsec += static_cast<long>(nanoseconds % 1'000'000'000);
    if (deadline.tv_nsec >= 1'000'000'000) {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1'000'000'000;
    }
    // On the monotonic clock, so a change of the wall clock cannot stretch it.
    for (;;) {
        if (::sem_clockwait(semaphore, CLOCK_MONOTONIC, &deadline) == 0) {
            return true;
        }
        if (errno != EINTR) {
            return false;  // ETIMEDOUT, or the semaphore is gone
        }
    }
}

#endif

CrossProcessSignal::~CrossProcessSignal() = default;

CrossProcessSignal::CrossProcessSignal(CrossProcessSignal&& other) noexcept
    : object_(other.object_)
{
    other.object_ = nullptr;
}

CrossProcessSignal& CrossProcessSignal::operator=(CrossProcessSignal&& other) noexcept
{
    object_ = other.object_;
    other.object_ = nullptr;
    return *this;
}

// ---- ChildProcess -------------------------------------------------------------

ChildProcess::~ChildProcess()
{
    kill();
}

ChildProcess::ChildProcess(ChildProcess&& other) noexcept : id_(other.id_), ended_(other.ended_)
{
    other.id_ = 0;
    other.ended_ = true;
}

ChildProcess& ChildProcess::operator=(ChildProcess&& other) noexcept
{
    if (this != &other) {
        kill();
        id_ = other.id_;
        ended_ = other.ended_;
        other.id_ = 0;
        other.ended_ = true;
    }
    return *this;
}

ChildProcess ChildProcess::start(const std::filesystem::path& executable,
                                 const std::vector<std::string>& arguments)
{
    std::vector<std::string> storage;
    storage.push_back(executable.string());
    storage.insert(storage.end(), arguments.begin(), arguments.end());
    std::vector<char*> argv;
    for (std::string& text : storage) {
        argv.push_back(text.data());
    }
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t child = 0;
    const int error = ::posix_spawn(&child, storage[0].c_str(), &actions, nullptr, argv.data(),
                                    process_environment());
    posix_spawn_file_actions_destroy(&actions);
    if (error != 0) {
        throw IpcError("cannot start " + storage[0] + ": " + error_text(error));
    }
    ChildProcess process;
    process.id_ = child;
    process.ended_ = false;
    return process;
}

bool ChildProcess::running() noexcept
{
    if (ended_) {
        return false;
    }
    int status = 0;
    const pid_t result = ::waitpid(static_cast<pid_t>(id_), &status, WNOHANG);
    if (result == static_cast<pid_t>(id_) || (result < 0 && errno == ECHILD)) {
        ended_ = true;
    }
    return !ended_;
}

bool ChildProcess::wait_for_exit(std::chrono::milliseconds timeout) noexcept
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    auto pause = std::chrono::milliseconds(1);
    while (running()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(pause);
        pause = std::min(pause * 2, std::chrono::milliseconds(20));
    }
    return true;
}

void ChildProcess::kill() noexcept
{
    if (!running()) {
        return;
    }
    ::kill(static_cast<pid_t>(id_), SIGKILL);
    int status = 0;
    while (::waitpid(static_cast<pid_t>(id_), &status, 0) < 0 && errno == EINTR) {
    }
    ended_ = true;
}

std::int64_t current_process_id() noexcept
{
    return ::getpid();
}

// ---- ParentWatch ---------------------------------------------------------------

ParentWatch::ParentWatch(std::int64_t parent) : parent_(parent) {}

ParentWatch::~ParentWatch() = default;

bool ParentWatch::alive() const noexcept
{
    // An orphan is handed to another process (init or a subreaper), so its
    // parent's id changes the moment the parent ends.
    return ::getppid() == static_cast<pid_t>(parent_);
}

} // namespace evenflow::engine::ipc
