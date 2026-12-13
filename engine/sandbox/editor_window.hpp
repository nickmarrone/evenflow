// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The floating windows plugin editors open in (PLG-30, PLG-31, ADR 0005): the
// little of X11, Win32 and Cocoa the Sandbox needs, one file for each. Main
// thread only.

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace evenflow::sandbox {

// The inside of a window, in the system's own units: pixels, or points on macOS.
struct WindowSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    friend bool operator==(const WindowSize&, const WindowSize&) = default;
};

// One window, hidden until it is shown. Destroying it closes it.
class EditorWindow {
public:
    EditorWindow() = default;
    EditorWindow(const EditorWindow&) = delete;
    EditorWindow& operator=(const EditorWindow&) = delete;
    virtual ~EditorWindow() = default;

    // What the plugin's view goes into: an X11 window id, an HWND or an NSView*.
    [[nodiscard]] virtual std::uintptr_t handle() const = 0;
    virtual void set_title(const std::string& title) = 0;
    // Gives the inside this size. take_size() then does not report it.
    virtual void resize(WindowSize size) = 0;
    // Whether the user can resize it; at first they cannot.
    virtual void set_resizable(bool resizable) = 0;
    // Shows it, in front of other windows, or hides it, keeping its place.
    virtual void show() = 0;
    virtual void hide() = 0;

    // Whether the user asked to close it since the last call. It stays open.
    [[nodiscard]] virtual bool take_close() = 0;
    // The inside's size, if the user or the desktop changed it since the last call.
    [[nodiscard]] virtual std::optional<WindowSize> take_size() = 0;
};

// The connection to the desktop, and its event loop.
class WindowSystem {
public:
    WindowSystem() = default;
    WindowSystem(const WindowSystem&) = delete;
    WindowSystem& operator=(const WindowSystem&) = delete;
    virtual ~WindowSystem() = default;

    // Makes a window. One given by `owner`, another program's X11 window id, stays
    // in front of that; elsewhere, or with 0, it is as any window. Throws
    // std::runtime_error, saying why, if there is no desktop to show it on.
    [[nodiscard]] virtual std::unique_ptr<EditorWindow> make(WindowSize size,
                                                             const std::string& title,
                                                             std::uint64_t owner) = 0;
    // Pixels per unit of size a plugin draws for, 1 being 96 dots per inch; 1 where
    // the system scales by itself. Throws like make().
    [[nodiscard]] virtual double scale() = 0;
    // Handles the events that wait, those of the plugins' own windows too, and
    // returns. While the user has a menu open or drags a window, Windows and macOS
    // may not return from it for long: they call `tick` meanwhile.
    virtual void pump() = 0;
};

// `tick` is what must go on every few milliseconds even inside pump().
[[nodiscard]] std::unique_ptr<WindowSystem> make_window_system(std::function<void()> tick);

} // namespace evenflow::sandbox
