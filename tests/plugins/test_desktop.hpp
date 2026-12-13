// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Where the tests of plugin editors open their windows. On Linux that is a desktop
// of their own, an Xvfb nobody sees, started for the test: nothing shows up in the
// session of whoever runs it. The test can look at the windows there, and do with
// them what a user does. Elsewhere it is the real desktop, and all there is to see
// is what the plugin was told.

#include <cstdint>
#include <memory>
#include <string>

namespace evenflow::test {

class TestDesktop {
public:
    // Processes started after this are on it. Skips the test where there is no Xvfb:
    // none on the PATH, nor one named by EVENFLOW_XVFB.
    TestDesktop();
    ~TestDesktop();
    TestDesktop(const TestDesktop&) = delete;
    TestDesktop& operator=(const TestDesktop&) = delete;

#ifdef __linux__
    struct Window {
        std::uint64_t id = 0; // 0 for none
        bool mapped = false;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint64_t above = 0; // the window it stays above, or 0
    };
    // The window titled `title`.
    [[nodiscard]] Window find(const std::string& title) const;
    // A window of the test's own.
    [[nodiscard]] std::uint64_t make_window();
    // As the buttons and the edges of a window's frame do.
    void ask_to_close(std::uint64_t window);
    void resize(std::uint64_t window, std::uint32_t width, std::uint32_t height);
#endif

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace evenflow::test
