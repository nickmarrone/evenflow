// SPDX-License-Identifier: AGPL-3.0-or-later

// Crashes on purpose: crash_probe <folder> <how>. It has a first thread, one that plays
// the audio thread and one that plays a worker, each in a function with a name that a
// test can look for in the report (UI-39).

#include <evenflow/app/crash_handler.hpp>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

#include <pthread.h>
#include <signal.h>
#include <time.h>

namespace crash_probe {

std::atomic<int> threads_up{0};
std::atomic<bool> crash_audio{false};
std::atomic<bool> crash_worker{false};
int* volatile nowhere = nullptr;

void wait_a_little()
{
    timespec time{.tv_sec = 0, .tv_nsec = 1'000'000};
    (void)nanosleep(&time, nullptr);
}

[[gnu::noinline]] void write_nowhere()
{
    *nowhere = 1;
    asm volatile("");
}

[[gnu::noinline]] int fill_the_stack(volatile char* before)
{
    volatile char more[4096];
    more[0] = before[0];
    if (threads_up < 0) {
        return 0; // never: it only looks as if this ended
    }
    const int below = fill_the_stack(more);
    return below + more[0]; // not a tail call
}

[[gnu::noinline]] void audio_part()
{
    ++threads_up;
    while (!crash_audio) {
    }
    write_nowhere();
    asm volatile(""); // so that the call above is not made a jump, which leaves no trace
}

[[gnu::noinline]] void worker_part()
{
    ++threads_up;
    while (!crash_worker) {
        wait_a_little();
    }
    throw std::runtime_error("Secret Song/drums.wav");
}

[[gnu::noinline]] void deaf_part()
{
    sigset_t all;
    sigfillset(&all);
    (void)pthread_sigmask(SIG_BLOCK, &all, nullptr);
    ++threads_up;
    for (;;) {
        wait_a_little();
    }
}

// As a thread of a library that is being stopped: it ends at the next call that can wait.
[[gnu::noinline]] void cancelled_part()
{
    ++threads_up;
    (void)pthread_cancel(pthread_self());
    write_nowhere();
    asm volatile("");
}

} // namespace crash_probe

int main(int count, char** arguments)
{
    using namespace crash_probe;
    if (count != 3 || !evenflow::app::install_crash_handler(arguments[1])) {
        return 2;
    }
    const std::string how = arguments[2];
    evenflow::app::set_crash_state("an older state\n");
    evenflow::app::set_crash_state("Version: probe\n~  a private line\n");
    std::thread audio([] {
        (void)pthread_setname_np(pthread_self(), "probe audio");
        audio_part();
    });
    std::thread worker([] {
        (void)pthread_setname_np(pthread_self(), "probe worker");
        worker_part();
    });
    int expected = 2;
    if (how == "cancelled") {
        std::thread(cancelled_part).join();
    } else if (how == "deaf") {
        std::thread(deaf_part).detach();
        ++expected;
    }
    while (threads_up < expected) {
        wait_a_little();
    }
    if (how == "audio") {
        crash_audio = true;
    } else if (how == "worker") {
        crash_worker = true;
    } else if (how == "stack") {
        volatile char start[1] = {0};
        return fill_the_stack(start);
    } else if (how == "abort") {
        std::abort();
    } else {
        write_nowhere();
    }
    audio.join();
    worker.join();
    return 0;
}
