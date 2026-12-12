// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Ends or holds up another process, such as a Sandbox, by its id. Each call
// fails the test if it cannot.

#include <cstdint>

namespace evenflow::test {

// Ends the process at once, as a crash would, and returns once it has ended.
void kill_process(std::int64_t id);

#ifndef _WIN32
// Holds the process where it is, and returns once it is held: it answers
// nothing until resumed.
void stop_process(std::int64_t id);
void resume_process(std::int64_t id);
#endif

} // namespace evenflow::test
