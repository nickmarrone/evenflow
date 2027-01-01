// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <chrono>

namespace evenflow::engine {

// Asks the system to run the calling thread ahead of every ordinary one, as a
// thread that must be done with its part of each block in time needs (RT-3).
// `block` is how long one block lasts, the most the thread may take over it.
// Returns whether the thread has that priority now; without it the thread
// carries on as it was, and a busy machine may make blocks late.
//
// On Linux it asks the kernel, and where the user may not raise priorities
// themselves, RealtimeKit, the service that grants them on desktops. That one
// has the kernel end a process whose real-time thread runs for a fifth of a
// second without once waiting, so such a thread must wait now and then
// (realtime_rest).
//
// Not real-time safe: call it when the thread starts.
bool request_realtime_priority(std::chrono::nanoseconds block) noexcept;

// The same for a thread that runs plugins, in a process that does nothing else. A plugin may
// run on for longer than a real-time thread is allowed to: on Linux the thread then goes back
// to the ordinary priority, where the kernel would end the process. For this it takes the
// process's SIGXCPU.
//
// Not real-time safe.
bool request_plugin_priority(std::chrono::nanoseconds block) noexcept;

// How long a thread with that priority may run on before it must wait, and for
// how long at least: well inside what RealtimeKit allows.
struct RealtimeRest {
    std::chrono::milliseconds after;
    std::chrono::microseconds rest;
};
inline constexpr RealtimeRest realtime_rest{.after = std::chrono::milliseconds(50),
                                            .rest = std::chrono::microseconds(50)};

} // namespace evenflow::engine
