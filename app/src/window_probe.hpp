// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <memory>

namespace evenflow::app {

// Says what is on the app's windows, for the tests that work them through the
// real window (docs/testing-the-window.md). It only tells: what a test does, it
// does with the mouse and the keyboard.
//
// With EVENFLOW_WINDOW_PROBE in the environment it listens at the Unix socket of that path.
// Without the variable it does nothing. Built only with the tests. Each connection asks one
// thing, a word and a line break, and is closed once it is answered:
//
//   look      what is there now: every visible component and painted part, as below
//   handled   answered once the app has dealt with all input it was sent before, with the
//             messages that set off, and with what it does by itself after that (OneOff)
//   shown     answered once, besides, each view in sight has looked anew since a step was
//             last handled. Work on other threads is not waited for.
//   pending   what the two above would wait for now, in words; nothing if for nothing
//
// The answer to look:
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
