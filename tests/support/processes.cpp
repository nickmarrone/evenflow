// SPDX-License-Identifier: AGPL-3.0-or-later

#include "processes.hpp"

#include <fcntl.h>
#include <sys/ipc.h>
#include <sys/prctl.h>
#include <sys/shm.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <thread>

extern char** environ;

namespace evenflow::test::support {

namespace fs = std::filesystem;
using std::chrono::milliseconds;

bool wait_until(const std::function<bool()>& condition, milliseconds timeout)
{
    const auto deadline = Clock::now() + timeout;
    for (;;) {
        if (condition()) {
            return true;
        }
        if (Clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(milliseconds(5));
    }
}

std::optional<fs::path> find_in_path(const std::string& name)
{
    const char* path = std::getenv("PATH");
    if (path == nullptr) {
        return std::nullopt;
    }
    std::istringstream stream(path);
    std::string folder;
    while (std::getline(stream, folder, ':')) {
        if (folder.empty()) {
            continue;
        }
        const fs::path candidate = fs::path(folder) / name;
        if (::access(candidate.c_str(), X_OK) == 0 && fs::is_regular_file(candidate)) {
            return candidate;
        }
    }
    return std::nullopt;
}

void write_file(const fs::path& path, const std::string& text)
{
    std::ofstream out(path);
    out << text;
    if (!out) {
        throw HarnessError("cannot write " + path.string());
    }
}

// ---- TempFolder ---------------------------------------------------------------

TempFolder::TempFolder(const std::string& kind)
{
    std::string pattern = (fs::temp_directory_path() / ("evenflow-" + kind + "-XXXXXX")).string();
    if (::mkdtemp(pattern.data()) == nullptr) {
        throw HarnessError("cannot make a temporary folder");
    }
    path_ = pattern;
}

TempFolder::~TempFolder()
{
    std::error_code error;
    fs::remove_all(path_, error);
}

// ---- ChildProcess -------------------------------------------------------------

ChildProcess::ChildProcess(const Spec& spec) : log_(spec.log)
{
    std::vector<std::string> args_storage{spec.program.string()};
    args_storage.insert(args_storage.end(), spec.args.begin(), spec.args.end());
    std::vector<char*> argv;
    for (auto& arg : args_storage) {
        argv.push_back(arg.data());
    }
    argv.push_back(nullptr);
    std::vector<std::string> env_storage = spec.environment;
    std::vector<char*> envp;
    for (auto& entry : env_storage) {
        envp.push_back(entry.data());
    }
    envp.push_back(nullptr);

    const int log_fd = ::open(spec.log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (log_fd < 0) {
        throw HarnessError("cannot open " + spec.log.string());
    }
    int pipe_fds[2] = {-1, -1};
    if (spec.hold_stdin && ::pipe2(pipe_fds, O_CLOEXEC) != 0) {
        ::close(log_fd);
        throw HarnessError("cannot make a pipe");
    }
    const int null_fd = spec.hold_stdin ? -1 : ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    const int stdin_source = spec.hold_stdin ? pipe_fds[0] : null_fd;
    const pid_t parent = ::getpid();
    const std::string folder = spec.working_folder.string();

    pid_ = ::fork();
    if (pid_ == 0) {
        // Only calls that are safe between fork and exec.
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (::getppid() != parent) {
            ::_exit(126);
        }
        if (::dup2(stdin_source, 0) < 0 || ::dup2(log_fd, 1) < 0 || ::dup2(log_fd, 2) < 0) {
            ::_exit(126);
        }
        if (!folder.empty() && ::chdir(folder.c_str()) != 0) {
            ::_exit(126);
        }
        ::execve(argv[0], argv.data(), envp.data());
        ::_exit(127);
    }
    ::close(log_fd);
    if (null_fd >= 0) {
        ::close(null_fd);
    }
    if (spec.hold_stdin) {
        ::close(pipe_fds[0]);
        stdin_fd_ = pipe_fds[1];
    }
    if (pid_ < 0) {
        close_stdin();
        throw HarnessError("fork failed");
    }
}

ChildProcess::~ChildProcess()
{
    kill_now();
    close_stdin();
}

bool ChildProcess::running()
{
    if (exit_code_) {
        return false;
    }
    int status = 0;
    const pid_t done = ::waitpid(pid_, &status, WNOHANG);
    if (done == pid_) {
        exit_code_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        return false;
    }
    return true;
}

void ChildProcess::close_stdin()
{
    if (stdin_fd_ >= 0) {
        ::close(stdin_fd_);
        stdin_fd_ = -1;
    }
}

bool ChildProcess::wait_for_exit(milliseconds timeout)
{
    return wait_until([this] { return !running(); }, timeout);
}

namespace {

// Frees the shared memory that `process` made for itself and, being killed, left behind:
// JUCE's window images, 5 MB and more each time, which nothing else would free before the
// machine restarts. What a server still has attached goes once it lets go.
void free_shared_memory_of(pid_t process)
{
    std::ifstream segments("/proc/sysvipc/shm");
    std::string line;
    std::getline(segments, line); // the heading
    while (std::getline(segments, line)) {
        std::istringstream fields(line);
        long key = 0;
        int id = 0;
        std::string permissions;
        std::string size;
        pid_t creator = 0;
        if (fields >> key >> id >> permissions >> size >> creator && key == IPC_PRIVATE
            && creator == process) {
            ::shmctl(id, IPC_RMID, nullptr);
        }
    }
}

} // namespace

void ChildProcess::kill_now()
{
    if (pid_ > 0 && running()) {
        ::kill(pid_, SIGKILL);
        int status = 0;
        ::waitpid(pid_, &status, 0);
        exit_code_ = 128 + SIGKILL;
        free_shared_memory_of(pid_);
    }
}

std::string ChildProcess::log_tail(std::size_t bytes) const
{
    std::ifstream in(log_, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    const std::string text = all.str();
    return text.size() > bytes ? text.substr(text.size() - bytes) : text;
}

// ---- Environment --------------------------------------------------------------

namespace {

// The variables that decide which sound server, device or folder a program
// uses: those of whoever runs the tests.
bool is_dropped_variable(const std::string& entry)
{
    static const char* const prefixes[] = {"PIPEWIRE_", "XDG_", "JACK_", "PULSE_", "ALSA_",
                                           "HOME=",     "DISPLAY=", "WAYLAND_DISPLAY=",
                                           "DBUS_",     "LD_PRELOAD="};
    return std::any_of(std::begin(prefixes), std::end(prefixes), [&](const char* prefix) {
        return entry.rfind(prefix, 0) == 0;
    });
}

} // namespace

std::vector<std::string> clean_environment()
{
    std::vector<std::string> result;
    for (char** e = environ; *e != nullptr; ++e) {
        if (!is_dropped_variable(*e)) {
            result.emplace_back(*e);
        }
    }
    return result;
}

} // namespace evenflow::test::support
