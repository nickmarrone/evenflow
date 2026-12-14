// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <memory>

namespace evenflow::app {

// Says what is on the app's windows, for the tests that work them through the
// real window (docs/testing-the-window.md). It only tells: what a test does, it
// does with the mouse and the keyboard.
//
// With EVENFLOW_WINDOW_PROBE in the environment it listens at the Unix socket
// of that path, and gives each connection a description of every visible
// component and painted part, then closes it. Without the variable it does
// nothing. Built only with the tests.
//
// A line for each, parents before their children, its fields separated by tabs
// (a tab, line break or backslash in a text is written \t, \n or \\):
//
//   depth  role  name  value  flags  x  y  width  height  tooltip
//
// The bounds are the part in sight, on the screen. The flags are letters:
// e enabled, o on (a button) or lit, f has the keyboard, s selected, p pending,
// c covered by something else at its middle, b blocked by a dialog or a menu.
class WindowProbe {
public:
    WindowProbe();
    ~WindowProbe();
    WindowProbe(const WindowProbe&) = delete;
    WindowProbe& operator=(const WindowProbe&) = delete;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace evenflow::app
