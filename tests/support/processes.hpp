// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Other programs, started by a test and ended with it, and the temporary folders
// they work in. Linux only.

#include <sys/types.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace evenflow::test::support {

// Something a test needs is not on this machine: the message says what, and the
// test skips.
class Unavailable : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Something went wrong that must fail the test, such as a graph with hardware.
class HarnessError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

using Clock = std::chrono::steady_clock;

// Calls `condition` every few milliseconds until it is true (true) or
// `timeout` has passed (false). The only way the suites wait.
[[nodiscard]] bool wait_until(const std::function<bool()>& condition,
                              std::chrono::milliseconds timeout);

// A folder made by mkdtemp under the system's temporary folder, with the name
// `evenflow-<kind>-` and removed with everything in it when this goes.
class TempFolder {
public:
    explicit TempFolder(const std::string& kind);
    ~TempFolder();
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

// A process this object started and holds the id of. Its destructor kills it
// (and only it) if it still runs; it is also killed if the test process dies.
class ChildProcess {
public:
    struct Spec {
        std::filesystem::path program;
        std::vector<std::string> args;
        std::filesystem::path working_folder;
        // The whole environment of the child, as NAME=value.
        std::vector<std::string> environment;
        // Where its standard output and error go.
        std::filesystem::path log;
        // Keeps a pipe to its standard input open until close_stdin().
        bool hold_stdin = false;
    };

    explicit ChildProcess(const Spec& spec);
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    [[nodiscard]] pid_t pid() const noexcept { return pid_; }
    // True until the process has been reaped as exited.
    [[nodiscard]] bool running();
    void close_stdin();
    // Waits up to `timeout` for it to exit (true if it did).
    [[nodiscard]] bool wait_for_exit(std::chrono::milliseconds timeout);
    // SIGKILL by the id held, then reaps it. No-op if it has exited.
    void kill_now();
    // The exit code, or 128 + signal; nullopt while it runs.
    [[nodiscard]] std::optional<int> exit_code() const noexcept { return exit_code_; }
    // The end of the log, for failure messages.
    [[nodiscard]] std::string log_tail(std::size_t bytes = 1500) const;

private:
    pid_t pid_ = -1;
    int stdin_fd_ = -1;
    std::optional<int> exit_code_;
    std::filesystem::path log_;
};

// The program `name` on the PATH.
[[nodiscard]] std::optional<std::filesystem::path> find_in_path(const std::string& name);

// Writes the file, or throws HarnessError.
void write_file(const std::filesystem::path& path, const std::string& text);

// The test runner's environment without the variables that decide which screen,
// sound server, device or folder of the user's a program uses.
[[nodiscard]] std::vector<std::string> clean_environment();

} // namespace evenflow::test::support
