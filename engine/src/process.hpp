// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Running a child process and waiting for it, with a time limit. Internal to
// the engine: the scanner is the only user so far.

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::engine::detail {

struct ProcessOutcome
{
    enum class State
    {
        exited,       // ran to the end; see exit_code
        killed,       // ended by a signal or a fatal exception; see detail
        timed_out,    // still running at the deadline, so killed
        not_started,  // could not be started; see detail
    };

    State state = State::not_started;
    int exit_code = 0;
    std::string detail;
};

// Starts `executable` with `arguments` (and no console, input or output) and
// waits up to `timeout` for it to end. A process still running by then is killed.
ProcessOutcome run_process(const std::filesystem::path& executable,
                           const std::vector<std::filesystem::path>& arguments,
                           std::chrono::milliseconds timeout);

} // namespace evenflow::engine::detail
