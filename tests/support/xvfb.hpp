// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A desktop nobody sees, for tests that open windows: an X server without a
// screen, on a display number that is free. Linux only.

#include <sys/types.h>

#include <string>

namespace evenflow::test::support {

class Xvfb {
public:
    // The server's program: what EVENFLOW_XVFB names, or Xvfb on the PATH. Empty
    // if there is none, and then the test skips.
    [[nodiscard]] static std::string find();

    // Returns once the server takes connections.
    Xvfb(std::string program, int width, int height);
    ~Xvfb();
    Xvfb(const Xvfb&) = delete;
    Xvfb& operator=(const Xvfb&) = delete;

    // Its name, for DISPLAY.
    [[nodiscard]] const std::string& display() const { return display_; }

private:
    void stop();

    pid_t process_ = -1;
    std::string display_;
};

} // namespace evenflow::test::support
