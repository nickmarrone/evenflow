// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Writes a report when the app crashes (UI-39). Linux only, as the app is.

#include <filesystem>
#include <string>
#include <string_view>

namespace evenflow::app {

// From here on a crash of any thread writes `folder`/new-<time>-<process>.txt: what the
// signal was, the last set_crash_state(), and the stack of every thread. It neither
// allocates nor locks, and gives up after some seconds, so the app always ends as it
// would have. Nothing runs while nothing crashes. Call it once, on the first thread;
// false if the folder cannot be made or its path is too long.
bool install_crash_handler(const std::filesystem::path& folder);

// What a report says of the app besides, as text (describe_situation()). One thread only,
// as often as it changes; what is beyond 60 000 characters is cut off.
void set_crash_state(std::string_view text) noexcept;

// The report with its addresses turned into places: `<program or library>+<offset>`, and
// the function where the file still has it. Drops the list of what was loaded where, which
// only that needs. `own_program` is the running app: its functions are named only if it is
// the build that crashed.
[[nodiscard]] std::string with_places(const std::string& report,
                                      const std::filesystem::path& own_program);

// The running program's build id, which the linker gives each build, in hex; empty without.
[[nodiscard]] std::string own_build_id();

// The commit this was built from, with "+" if files had changed since; "unknown" without git.
[[nodiscard]] std::string_view built_from() noexcept;

} // namespace evenflow::app
