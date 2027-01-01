// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The harness of the window's tests: the Evenflow app itself, on a desktop
// nobody sees, worked with the mouse and the keyboard as its user does, and read
// through the probe it has for this (app/src/window_probe.hpp). See
// docs/testing-the-window.md.
//
// What isolates a run: an X server of its own, a home, settings and temporary
// folder that go with it, an ALSA configuration without devices, a PATH with
// nothing of the user's on it, and, when a test asks for sound, a private
// PipeWire with a dummy driver.
//
// A test says what to work by its names, outermost first, each inside the one
// before:
//
//   app.click({"Mixer", "Audio 1", "button:Mute"});
//
// Each step ends when the app has dealt with it, and the next look at the window waits until
// its views show what came of it. So only what other threads do, or time does, needs a wait.
//
// A name can start with its role ("button:", "slot:", "menu item:"), and a role
// alone fits any name. A path must fit one thing only. Every step waits for what
// it needs, and fails the test if that does not come; what there was is then kept
// in the build's ui-failures folder (evidence.hpp).

#include "../support/private_pipewire.hpp"
#include "../support/processes.hpp"
#include "desktop.hpp"
#include "evidence.hpp"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace evenflow::test::ui {

// Something on the app's windows, as the probe tells it.
struct Part {
    std::string role;
    std::string name;
    std::string value;
    std::string tip;
    std::string colour; // six hexadecimal digits, or none
    bool enabled = false;
    bool on = false;
    bool focused = false;
    bool selected = false;
    bool pending = false;
    bool covered = false;
    bool blocked = false;
    bool unnamed = false; // a control with no name for screen readers
    bool out_of_reach = false; // a control that Tab does not go to
    bool keys_nowhere = false; // a window that is typed into, with nothing in it that has the keys
    int x = 0; // the part in sight, on the screen
    int y = 0;
    int width = 0;
    int height = 0;
    int depth = 0;
    std::optional<std::size_t> inside; // the part it is in

    [[nodiscard]] Point centre() const { return {x + width / 2, y + height / 2}; }
};

using Path = std::vector<std::string>;

// Everything there was at one moment.
class Look {
public:
    explicit Look(const std::string& told);

    [[nodiscard]] const std::vector<Part>& parts() const noexcept { return parts_; }
    // The parts the path fits.
    [[nodiscard]] std::vector<Part> find(const Path& path) const;
    // As text, indented by what is in what: all, or only what the path fits.
    [[nodiscard]] std::string text(const Path& path = {}) const;

private:
    [[nodiscard]] bool fits(std::size_t part, const Path& path) const;

    std::vector<Part> parts_;
};

class AppWindow {
public:
    // Long, for a busy machine and the sanitizers; only a failing test waits for all of it.
    static const std::chrono::seconds usual_patience;

    struct Options {
        bool sound = false; // a JACK server to play through, else there is none
        bool real_time = false; // and with the priority that it has outside of tests
        int scale = 1; // the display's: pixels to a point
        bool test_plugins = false; // a scan finds the test plugins, and only those
        // What the test plugins' own windows do, if they have any
        // (EVENFLOW_TEST_PLUGIN_EDITOR, recorder_log.hpp).
        std::string plugin_editor{};
        // What the crash plugin does when it is scanned: "crash" or "hang".
        std::string plugin_scan{};
        // The sheet with every state of the parts is open (app/src/parts_sheet.hpp).
        bool parts_sheet = false;
        // A program with the Link library alone runs beside the app, at 97 BPM, and the two
        // have a network of their own (TEST-29).
        bool beside_peer = false;
        // How long it waits for anything the app should do.
        std::chrono::seconds patience = usual_patience;
        // What runs, if not the app.
        std::filesystem::path program{};
        // Puts files in place before the app starts.
        std::function<void(const AppWindow&)> prepare{};
    };

    // Returns once the main window shows. Skips the test, saying why, where
    // something it needs is missing.
    AppWindow();
    explicit AppWindow(Options options);
    // Fails the test if the app had an assertion fail.
    ~AppWindow();
    AppWindow(const AppWindow&) = delete;
    AppWindow& operator=(const AppWindow&) = delete;

    // ---- Looking ----------------------------------------------------------------

    // Once each view has shown what the last step did.
    [[nodiscard]] Look look() const;
    // At once, as soon as the app answers: to measure how long that takes.
    [[nodiscard]] Look look_now() const;
    // The part, once it is there and its views show what the last step did.
    [[nodiscard]] Part part(const Path& path) const;
    [[nodiscard]] std::string value(const Path& path) const { return part(path).value; }
    // Whether it is there now.
    [[nodiscard]] bool shows(const Path& path) const;

    // Wait for it to be so, and fail the test if that takes too long.
    void wait_for(const Path& path) const;
    void wait_gone(const Path& path) const;
    void wait_value(const Path& path, const std::string& value) const;
    void wait_until(const Path& path, const std::string& what,
                    const std::function<bool(const Part&)>& condition) const;
    void wait_until(const std::string& what, const std::function<bool()>& condition) const;

    // Starts another program on the app's JACK server, for as long as the test runs.
    void start_beside(const std::filesystem::path& program, std::vector<std::string> args);

    // ---- Doing ------------------------------------------------------------------

    // Keys held are named as in press(): "shift", "ctrl+shift".
    void click(const Path& path, const std::string& held = {});
    void right_click(const Path& path);
    void double_click(const Path& path);
    // A click at a place in the part, from its top left corner.
    void click_at(const Path& path, Point offset, const std::string& held = {});
    void double_click_at(const Path& path, Point offset, const std::string& held = {});
    void right_click_at(const Path& path, Point offset);
    // Drags the part's middle by so much, or to the middle of another.
    void drag(const Path& path, int dx, int dy, const std::string& held = {});
    void drag_at(const Path& path, Point from, Point to, const std::string& held = {});
    // `meanwhile` looks at the window before the button goes up.
    void drag_to(const Path& from, const Path& to, const std::string& held = {},
                 const std::function<void()>& meanwhile = {});
    // Drags the first over the second and on to a place in the third, which can be there only
    // once the mouse has been over the second.
    void drag_through(const Path& from, const Path& over, const Path& to, Point offset,
                      const std::function<void()>& meanwhile = {});
    // Turns the wheel over the part; up is away from the user.
    void scroll(const Path& path, int notches_up, const std::string& held = {});
    void scroll_at(const Path& path, Point offset, int notches_up,
                   const std::string& held = {});
    // At a point of the screen, without looking first: to measure how long it takes.
    void scroll_at(Point at, int notches_up, const std::string& held = {});
    void hover(const Path& path);
    // Presses the left button on the part's middle, does `meanwhile`, and lets go.
    void press_and_hold(const Path& path, const std::function<void()>& meanwhile);
    // The same at a place in the part, and with a key.
    void press_and_hold_at(const Path& path, Point offset, const std::function<void()>& meanwhile);
    void hold_key(const std::string& keys, const std::function<void()>& meanwhile);

    // A shortcut, such as "ctrl+shift+s", "space" or "delete".
    void press(const std::string& keys);
    // One after the other, faster than what looks at the selection now and then.
    void press_at_once(const std::vector<std::string>& all);
    // Whether the keys go to that area, or to something in it.
    [[nodiscard]] bool keys_in(const std::string& area);
    // Presses Tab until the control has the keys.
    void tab_to(const Path& path);
    void type(const std::string& text);
    // Puts text in a field in place of what it has, and presses Return.
    void enter(const Path& field, const std::string& text);

    // The same for the text box of a slider.
    void set(const Path& slider, const std::string& text);

    // Picks an item from the menu bar: {"File", "Save"}.
    void pick_from_menu(const std::vector<std::string>& items);
    // Picks from the menu that is open, which the last click has opened. JUCE can close
    // a menu on a slow machine while a submenu opens; it is then opened once more.
    void pick(const std::vector<std::string>& items);
    // Picks from a combo box.
    void choose(const Path& box, const std::string& item);

    // Answers the file chooser with this title: types the path into it and
    // presses its button. What is chosen can be a folder, or a file to be made.
    void answer_chooser(const std::string& title, const std::filesystem::path& file);
    // Drops a file from another program on the part.
    void drop_file(const std::filesystem::path& file, const Path& path);

    // The titles of the app's windows, the lowest first.
    [[nodiscard]] std::vector<std::string> window_titles() const;
    void close_window(const std::string& title);
    void move_window(const std::string& title, Point to);
    void resize_window(const std::string& title, Point size);

    // ---- Around the app ---------------------------------------------------------

    [[nodiscard]] const std::filesystem::path& home() const noexcept { return home_; }
    // The app's settings folder.
    [[nodiscard]] const std::filesystem::path& settings() const noexcept { return settings_; }
    [[nodiscard]] const std::filesystem::path& temporary() const noexcept { return temporary_; }
    // What the app gave the desktop to open, a line each.
    [[nodiscard]] std::string opened_outside() const;
    [[nodiscard]] support::ChildProcess& process() noexcept { return *app_; }
    // Ends the app at once, as a crash would, and starts it again.
    void crash_and_restart();
    // Nothing of the app runs for so long, its sound included.
    void hold_up(std::chrono::milliseconds time);
    // Nothing it is asked for after this gets done.
    void stop_for_good();
    // Waits until the app has quit by itself and starts it again.
    void restart_after_quit();
    void save_picture(const std::filesystem::path& file) const { desktop_->save_picture(file); }
    // Into the build's folder ui-pictures, for a person to look at.
    void keep_picture(const std::string& name) const;
    // The colour of the screen there, as six hexadecimal digits.
    [[nodiscard]] std::string colour_at(Point at) const { return desktop_->colour_at(at); }

private:
    void start();
    // What to keep of what runs.
    [[nodiscard]] std::vector<Evidence::Writer> evidence() const;
    [[nodiscard]] Desktop::Window find_window(const std::string& title) const;
    // Where the part is once it can be worked.
    [[nodiscard]] Part ready(const Path& path) const;
    void wait_for_keyboard();
    // Ends a step: fails the test if the app does not get done with it.
    void handled();
    void wait_to_be(const char* state) const;
    mutable bool views_due_ = false; // to show what the last step did
    void hold_point(Point at, const std::function<void()>& meanwhile);
    void click_point(Point at, Button button, int times, const std::string& held);
    void hold(const std::string& keys, bool down);
    void drag_points(Point from, Point to, const std::string& held,
                     const std::function<void()>& meanwhile = {});
    [[nodiscard]] bool log_is_clean() const;
    // The end of the app's log and, once the app has gone, how it went: its exit code (128 and
    // the signal, if one ended it) and the report it wrote if it crashed.
    [[nodiscard]] std::string last_words(std::size_t of_log = 1'500) const;
    // Keeps what in it cannot be used with the keys, or has no name.
    void note_gaps(const Look& seen) const;
    void note_lost_keys() const;
    mutable std::set<std::string> gaps_;
    // Whether something had the keys, and what a step was on last.
    mutable bool had_keys_ = false;
    mutable std::string last_step_;

    Options options_;
    support::TempFolder folder_{"ui"};
    std::filesystem::path home_;
    std::filesystem::path settings_;
    std::filesystem::path temporary_;
    std::filesystem::path probe_;
    std::filesystem::path log_;  // of the app that runs
    std::vector<std::filesystem::path> logs_; // and of those before it
    std::unique_ptr<Desktop> desktop_;
    std::unique_ptr<support::PipeWireDaemon> sound_;
    std::vector<std::unique_ptr<support::ChildProcess>> beside_;
    std::unique_ptr<support::ChildProcess> app_;
    Point last_click_{-1, -1};
    Button last_button_ = Button::left;
    std::chrono::steady_clock::time_point last_click_time_;

    // The last member, and so the first to go: all of the above is still there to be kept if
    // the test ends here by an exception that no check told of.
    class Watched {
    public:
        explicit Watched(const AppWindow& window);
        ~Watched();
        Watched(const Watched&) = delete;
        Watched& operator=(const Watched&) = delete;

    private:
        int exceptions_;
    };
    Watched watched_{*this};
};

} // namespace evenflow::test::ui
