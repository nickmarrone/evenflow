// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/realtime_priority.hpp>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <cstdint>
#include <mach/mach_init.h>
#include <mach/mach_time.h>
#include <mach/thread_act.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#elif defined(__linux__)
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <dlfcn.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace evenflow::engine {

#if defined(_WIN32)

bool request_realtime_priority(std::chrono::nanoseconds) noexcept
{
    return SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL) != 0;
}

#elif defined(__APPLE__)

bool request_realtime_priority(std::chrono::nanoseconds block) noexcept
{
    mach_timebase_info_data_t base{};
    if (block.count() <= 0 || mach_timebase_info(&base) != KERN_SUCCESS || base.numer == 0) {
        return false;
    }
    const double period = static_cast<double>(block.count()) * static_cast<double>(base.denom)
                          / static_cast<double>(base.numer);
    thread_time_constraint_policy_data_t policy{};
    policy.period = static_cast<std::uint32_t>(period);
    policy.computation = static_cast<std::uint32_t>(0.5 * period);
    policy.constraint = static_cast<std::uint32_t>(period);
    policy.preemptible = 1;
    return thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
                             reinterpret_cast<thread_policy_t>(&policy),
                             THREAD_TIME_CONSTRAINT_POLICY_COUNT)
           == KERN_SUCCESS;
}

#elif defined(__linux__)

namespace {

// Above every ordinary thread, and below the sound server's own.
constexpr int priority = 10;
// What RealtimeKit asks of a process before it grants anything: to let the
// kernel end it if a real-time thread runs this long without waiting.
constexpr rlim_t longest_run_us = 200'000;
// A thread that runs plugins gives its priority up after half of that.
constexpr rlim_t longest_plugin_run_us = longest_run_us / 2;

// Asks the kernel: pthread_getschedparam() remembers what it was first told, and
// so misses what RealtimeKit did.
bool is_realtime() noexcept
{
    const int policy = sched_getscheduler(0) & ~SCHED_RESET_ON_FORK;
    return policy == SCHED_RR || policy == SCHED_FIFO;
}

bool limit_longest_run() noexcept
{
    rlimit limit{};
    if (getrlimit(RLIMIT_RTTIME, &limit) != 0) {
        return false;
    }
    if (limit.rlim_max <= longest_run_us) {
        return true;
    }
    limit = {.rlim_cur = longest_run_us, .rlim_max = longest_run_us};
    return setrlimit(RLIMIT_RTTIME, &limit) == 0;
}

// Given to the thread that has run for so long, in place of ending the process.
extern "C" void come_down(int)
{
    const int before = errno;
    const sched_param ordinary{};
    (void)sched_setscheduler(0, SCHED_OTHER | SCHED_RESET_ON_FORK, &ordinary);
    // The kernel has moved the limit on by a second, past the one that ends the process.
    rlimit limit{};
    if (getrlimit(RLIMIT_RTTIME, &limit) == 0) {
        limit.rlim_cur = std::min(longest_plugin_run_us, limit.rlim_max);
        (void)setrlimit(RLIMIT_RTTIME, &limit);
    }
    errno = before;
}

bool come_down_in_time() noexcept
{
    struct sigaction action{};
    action.sa_handler = &come_down;
    action.sa_flags = SA_RESTART | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    rlimit limit{};
    if (!limit_longest_run() || sigaction(SIGXCPU, &action, nullptr) != 0
        || getrlimit(RLIMIT_RTTIME, &limit) != 0) {
        return false;
    }
    limit.rlim_cur = std::min(longest_plugin_run_us, limit.rlim_max);
    return setrlimit(RLIMIT_RTTIME, &limit) == 0;
}

// The little of libsystemd's D-Bus client that one call takes. Looked up as the
// program runs, so a system without it only goes without the priority.
struct Bus {
    using Open = int (*)(void** bus);
    using Call = int (*)(void* bus, const char* destination, const char* path,
                         const char* interface, const char* member, void* error, void** reply,
                         const char* types, ...);
    using Close = void* (*)(void* bus);

    Open open = nullptr;
    Call call = nullptr;
    Close close = nullptr;

    static Bus load() noexcept
    {
        void* const library = dlopen("libsystemd.so.0", RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) {
            return {};
        }
        return {.open = reinterpret_cast<Open>(dlsym(library, "sd_bus_open_system")),
                .call = reinterpret_cast<Call>(dlsym(library, "sd_bus_call_method")),
                .close = reinterpret_cast<Close>(dlsym(library, "sd_bus_flush_close_unref"))};
    }
};

bool ask_realtime_kit() noexcept
{
    static const Bus library = Bus::load();
    if (library.open == nullptr || library.call == nullptr || library.close == nullptr) {
        return false;
    }
    void* bus = nullptr;
    if (library.open(&bus) < 0) {
        return false;
    }
    const auto thread = static_cast<std::uint64_t>(syscall(SYS_gettid));
    const int result =
        library.call(bus, "org.freedesktop.RealtimeKit1", "/org/freedesktop/RealtimeKit1",
                     "org.freedesktop.RealtimeKit1", "MakeThreadRealtime", nullptr, nullptr, "tu",
                     thread, static_cast<std::uint32_t>(priority));
    library.close(bus);
    return result >= 0;
}

// As the kernel grants it.
bool become_realtime() noexcept
{
    sched_param param{};
    param.sched_priority = priority;
    // Not for the processes it starts.
    return sched_setscheduler(0, SCHED_RR | SCHED_RESET_ON_FORK, &param) == 0;
}

} // namespace

bool request_realtime_priority(std::chrono::nanoseconds) noexcept
{
    return is_realtime() || become_realtime()
           || (limit_longest_run() && ask_realtime_kit() && is_realtime());
}

bool request_plugin_priority(std::chrono::nanoseconds) noexcept
{
    return is_realtime()
           || (come_down_in_time()
               && (become_realtime() || (ask_realtime_kit() && is_realtime())));
}

#else

bool request_realtime_priority(std::chrono::nanoseconds) noexcept
{
    return false;
}

#endif

#if !defined(__linux__)

bool request_plugin_priority(std::chrono::nanoseconds block) noexcept
{
    return request_realtime_priority(block);
}

#endif

} // namespace evenflow::engine
