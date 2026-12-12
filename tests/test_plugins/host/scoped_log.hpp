// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Points the recorder log (common/recorder_log.hpp) at a fresh temporary file
// for the lifetime of the object, then removes the file and the variable.

#include "common/recorder_log.hpp"

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace evenflow::test_plugins {

inline void set_environment(const char* name, const std::string& value)
{
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    ::setenv(name, value.c_str(), 1);
#endif
}

inline void clear_environment(const char* name)
{
#ifdef _WIN32
    _putenv_s(name, "");
#else
    ::unsetenv(name);
#endif
}

// Sets an environment variable for the plugins a Sandbox started from now on
// runs, and clears it again.
class ScopedEnvironment
{
public:
    ScopedEnvironment(const char* name, const std::string& value) : name_(name)
    {
        set_environment(name, value);
    }
    ~ScopedEnvironment() { clear_environment(name_); }
    ScopedEnvironment(const ScopedEnvironment&) = delete;
    ScopedEnvironment& operator=(const ScopedEnvironment&) = delete;

private:
    const char* name_;
};

class ScopedLog
{
public:
    // `unset` still picks a path (so a test can check nothing was written there)
    // but leaves the variable unset.
    enum class Mode { set, unset };

    explicit ScopedLog(Mode mode = Mode::set)
    {
        static std::atomic<int> counter{0};
#ifdef _WIN32
        const int pid = _getpid();
#else
        const int pid = static_cast<int>(::getpid());
#endif
        path_ = std::filesystem::temp_directory_path() /
                ("evenflow-test-plugin-" + std::to_string(pid) + "-" +
                 std::to_string(counter.fetch_add(1)) + ".log");
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
        if (mode == Mode::set) {
            set_environment(recorder_log_env, path_.string());
        } else {
            clear_environment(recorder_log_env);
        }
    }

    ~ScopedLog()
    {
        clear_environment(recorder_log_env);
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    ScopedLog(const ScopedLog&) = delete;
    ScopedLog& operator=(const ScopedLog&) = delete;

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

}  // namespace evenflow::test_plugins
