// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Steps and conditions that the window's tests share.

#include "app_window.hpp"

#include <algorithm>
#include <filesystem>
#include <chrono>
#include <optional>
#include <thread>
#include <string>

namespace evenflow::test::ui {

inline bool is_on(const Part& part)
{
    return part.on;
}

inline bool is_off(const Part& part)
{
    return !part.on;
}

inline bool says_something(const Part& part)
{
    return !part.value.empty();
}

inline void wait_on(const AppWindow& app, const Path& path)
{
    app.wait_until(path, "is on", is_on);
}

inline void wait_off(const AppWindow& app, const Path& path)
{
    app.wait_until(path, "is off", is_off);
}

// Opens a tab of the lower area. In that of the CV it shows the module whose settings and
// mappings showed last, if any did; else all modules.
inline void show_source(AppWindow& app)
{
    if (!app.shows({"component:CV"})) {
        app.click({"Show the CV"});
    }
    app.wait_until("the CV tab shows", [&app] {
        if (app.shows({"component:CV"}) || app.shows({"component:CV modules"})) {
            return true;
        }
        app.click({"Show the CV"}); // the tab went to a track that was clicked just before
        return false;
    });
}
// Clicks even if all modules show: a track that was selected just before still brings its
// chain, a moment later. The click goes after that, and leaves all modules where they are.
inline void show_modules(AppWindow& app)
{
    app.click({"Show the CV"});
    app.wait_until("all CV modules show", [&app] {
        if (app.shows({"component:CV modules"})) {
            return true;
        }
        if (app.shows({"button:All modules"})) {
            app.click({"Show the CV"}); // from one module to all
        }
        return false;
    });
}

// Adds a Modulator to the selected track, with "+ CV module", and waits until its settings show.
// Without a track selected it goes to the Project.
inline void add_source(AppWindow& app, const std::string& kind, const std::string& name)
{
    show_source(app);
    const bool among_all = app.shows({"component:CV modules"});
    app.click({"+ CV module"});
    app.pick({kind});
    if (among_all && kind != "Clip Modulation") { // which is no strip, and shows at once
        app.click({"button:" + name + " menu"});
        app.pick({"All Settings and Mappings"});
    }
    app.wait_value({"Module name"}, name);
}

// A Source in the left panel; a click selects it.
inline Path listed(const std::string& source)
{
    return {"Left panel", "button:" + source};
}

inline void show_chain(AppWindow& app)
{
    app.click({"Show the chain"});
    app.wait_for({"Chain", "+ Device"});
}

inline void show_scene(AppWindow& app)
{
    app.click({"Show the Scene"});
    app.wait_for({"component:Scene"});
}

// Adds one, which is then selected.
inline void add_midi_track(AppWindow& app, const std::string& name = "MIDI 1")
{
    app.click({"Grid", "+ Track"});
    app.pick({"Add MIDI Track"});
    app.wait_until({"Grid", "track:" + name}, "is selected",
                   [](const Part& part) { return part.selected; });
}

// Puts a file in a Slot and waits for its clip, which is then selected.
inline void import_file(AppWindow& app, const std::filesystem::path& file, const std::string& slot)
{
    app.drop_file(file, {"Grid", "slot:" + slot});
    app.wait_value({"Grid", "slot:" + slot}, file.stem().string());
    app.wait_until({"Grid", "slot:" + slot}, "is selected",
                   [](const Part& part) { return part.selected; });
}

// Presses the launch edge of a Slot or a Scene.
inline void launch(AppWindow& app, const Path& path)
{
    app.click_at(path, {10, 15});
}

inline const Path problem_list{"Problem list"};

// Opens the list of problems, unless it is open or there are none.
inline void open_problems(AppWindow& app)
{
    const Path button{"Status bar", "button:Problems"};
    if (app.shows(problem_list) || !app.part(button).enabled) {
        return;
    }
    // The last problem may have gone just now, which the bar shows a moment later.
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    if (!app.part(button).enabled) {
        return;
    }
    app.click(button);
    app.wait_until("the list of problems is open",
                   [&] { return app.shows(problem_list) || !app.part(button).enabled; });
}

// The problem in the open list that says the text; none if there is none.
inline std::optional<Path> find_problem(const AppWindow& app, const std::string& text)
{
    const Look look = app.look();
    for (const Part& row : look.find({"Problem list", "component:"})) {
        if (row.name.find(text) != std::string::npos) {
            return Path{"Problem list", "component:" + row.name};
        }
    }
    return std::nullopt;
}

// Waits for a problem that says the text, in the list, which is then open.
inline Path problem(AppWindow& app, const std::string& text)
{
    std::optional<Path> found;
    app.wait_until("the problems say " + text, [&] {
        open_problems(app);
        found = find_problem(app, text);
        return found.has_value();
    });
    return *found;
}

// The same, and closes the list, which stands over other things.
inline void wait_problem(AppWindow& app, const std::string& text)
{
    (void)problem(app, text);
    app.click({"Problem list", "Close"});
    app.wait_gone(problem_list);
}

inline void wait_no_problem(AppWindow& app, const std::string& text)
{
    app.wait_until("the problems no longer say " + text, [&] {
        open_problems(app);
        return !find_problem(app, text);
    });
}

// Makes the main window wide enough to show a long chain whole.
inline void widen(AppWindow& app)
{
    app.move_window("Untitled - Evenflow", {0, 0});
    app.resize_window("Untitled - Evenflow", {2900, 1090}); // and tall, for the strips
    app.wait_until("the window is wide",
                   [&] { return app.part({"window:Untitled - Evenflow"}).width > 2800; });
    // It opens by itself in a window as wide as this.
    app.click({"Fold left panel"});
    app.wait_for({"Open left panel"});
}

// Makes the window so tall that the strips show all of their rows.
inline void heighten(AppWindow& app)
{
    app.move_window("Untitled - Evenflow", {0, 0});
    app.resize_window("Untitled - Evenflow", {1440, 1090});
    app.wait_until("the window is tall",
                   [&] { return app.part({"window:Untitled - Evenflow"}).height > 1080; });
    if (app.shows({"Mixer", "Show all rows"})) {
        app.click({"Mixer", "Show all rows"});
        wait_on(app, {"Mixer", "Show all rows"});
    }
}

// Shows a kind of row of the strips that is hidden.
inline void show_rows(AppWindow& app, const std::string& kind)
{
    app.click({"Mixer", "Hidden rows"});
    app.pick({kind});
}

// Gives the selected MIDI Track an Instrument: a test plugin, or the pitch and
// gate device.
inline void choose_instrument(AppWindow& app, const std::string& name)
{
    const Path replace{"Chain", "component:Instrument", "Choose"};
    app.click(app.shows(replace) ? replace : Path{"Chain", "+ Device"});
    app.pick({name});
}

// Picks from the menu on the card of a device: "Effect 1", or "Instrument".
inline void pick_from_card(AppWindow& app, const std::string& card, const std::string& item)
{
    app.click({"Chain", "component:" + card, "Device menu"});
    app.pick({item});
}

// The round switch on a device's card.
inline Path power_of(const std::string& card)
{
    return {"Chain", card + " head", "Power"};
}

inline const std::string test_instrument = "Evenflow Test Recorder Instrument";
inline const std::string test_effect = "Evenflow Test Recorder Effect";
inline const std::string pitch_and_gate = "Pitch and gate device (CV)";

} // namespace evenflow::test::ui
