// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The mouse, the keyboard and the windows of a private X desktop, for the tests
// that work the app as its user does. The events come from the X server itself
// (its XTEST extension), so the app cannot tell them from a real mouse's.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::test::ui {

struct Point {
    int x = 0;
    int y = 0;
    friend bool operator==(const Point&, const Point&) = default;
};

enum class Button { left = 1, middle = 2, right = 3 };

class Desktop {
public:
    // With more than one pixel to each of a window's points, the screen is larger
    // and says so, as a desktop does on a dense display. Throws
    // support::Unavailable without Xvfb or libXtst.
    explicit Desktop(int scale = 1);
    ~Desktop();
    Desktop(const Desktop&) = delete;
    Desktop& operator=(const Desktop&) = delete;

    // For DISPLAY.
    [[nodiscard]] const std::string& display() const;

    void move_to(Point to);
    void press(Button button);
    void release(Button button);
    // One notch of the wheel: up is away from the user.
    void turn_wheel(bool up);

    // A key by its X name, such as "Return", "Control_L" or "a".
    void key_down(const std::string& name);
    void key_up(const std::string& name);
    // Types one character with the keys that make it.
    void type(char character);

    struct Window {
        std::uint64_t id = 0;
        std::string title;
    };
    // The windows on the screen, the lowest first.
    [[nodiscard]] std::vector<Window> windows() const;
    // As the button on a window's frame does. There is no window manager here, so
    // there are no frames.
    void ask_to_close(std::uint64_t window);
    void move_window(std::uint64_t window, Point to);
    void resize_window(std::uint64_t window, Point size);
    // As a window manager does when a window is clicked: brings the one at the
    // point to the front and gives it the keyboard.
    // True if another had the keyboard.
    bool activate_window_at(Point at);
    // As a window manager does when a window opens or closes: the keyboard goes
    // to the new one, or to the one on top if no window has it.
    void give_keyboard_to_the_top();

    // Drops a file on the window at the point, as a file manager does.
    void drop_file(const std::filesystem::path& file, Point at);

    // The colour of a pixel of the screen, as six hexadecimal digits.
    [[nodiscard]] std::string colour_at(Point at) const;

    // Writes what the screen shows as a PNG.
    void save_picture(const std::filesystem::path& file) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace evenflow::test::ui
