// SPDX-License-Identifier: AGPL-3.0-or-later

#include "xvfb.hpp"

#include "processes.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <thread>
#include <utility>
#include <vector>

namespace evenflow::test::support {

std::string Xvfb::find()
{
    if (const char* const named = std::getenv("EVENFLOW_XVFB"); named != nullptr) {
        return named;
    }
    const auto found = find_in_path("Xvfb");
    return found ? found->string() : std::string{};
}

Xvfb::Xvfb(std::string program, int width, int height)
{
    constexpr int reported = 3; // the server's end of the pipe
    const std::string screen =
        std::to_string(width) + "x" + std::to_string(height) + "x24";
    int ready[2] = {-1, -1};
    if (::pipe2(ready, O_CLOEXEC) != 0) {
        throw HarnessError("no pipe for Xvfb");
    }
    // Without -noreset the server resets when its last client goes, and a
    // SIGTERM that comes during the reset is lost.
    std::vector<std::string> words{std::move(program), "-displayfd", std::to_string(reported),
                                   "-screen",          "0",          screen,
                                   "-nolisten",        "tcp",        "-noreset"};
    std::vector<char*> arguments;
    for (std::string& word : words) {
        arguments.push_back(word.data());
    }
    arguments.push_back(nullptr);
    const int quiet = ::open("/dev/null", O_RDWR | O_CLOEXEC);
    const pid_t parent = ::getpid();
    process_ = ::fork();
    if (process_ == 0) {
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (::getppid() == parent && ::dup2(quiet, 0) == 0 && ::dup2(quiet, 1) == 1
            && ::dup2(quiet, 2) == 2 && ::dup2(ready[1], reported) == reported) {
            ::execv(arguments[0], arguments.data());
        }
        ::_exit(127);
    }
    ::close(quiet);
    ::close(ready[1]);
    // It writes its number once it takes connections.
    std::string number;
    pollfd wait{.fd = ready[0], .events = POLLIN, .revents = 0};
    char digit = 0;
    while (process_ > 0 && ::poll(&wait, 1, 20'000) == 1 && ::read(ready[0], &digit, 1) == 1
           && digit != '\n') {
        number += digit;
    }
    ::close(ready[0]);
    if (number.empty() || digit != '\n') {
        stop();
        throw HarnessError("Xvfb did not start");
    }
    display_ = ":" + number;
}

Xvfb::~Xvfb()
{
    stop();
}

void Xvfb::stop()
{
    if (process_ > 0) {
        // Politely, so that it takes its lock file with it, but not forever.
        ::kill(process_, SIGTERM);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (::waitpid(process_, nullptr, WNOHANG) == 0) {
            if (std::chrono::steady_clock::now() > until) {
                ::kill(process_, SIGKILL);
                ::waitpid(process_, nullptr, 0);
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        process_ = -1;
    }
}

} // namespace evenflow::test::support
