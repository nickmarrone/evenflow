// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Steps and conditions that the window's tests share.

#include "app_window.hpp"

#include <algorithm>
#include <filesystem>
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

// Opens a tab of the lower area.
inline void show_source(AppWindow& app)
{
    app.click({"Show the Source"});
    app.wait_for({"Modulation"});
}

inline void show_chain(AppWindow& app)
{
    app.click({"Show the chain"});
    app.wait_for({"Chain"});
}

inline void show_scene(AppWindow& app)
{
    app.click({"Show the Scene"});
    app.wait_for({"component:Scene"});
}

// Adds one, which is then selected.
inline void add_midi_track(AppWindow& app, const std::string& name = "MIDI 1")
{
    app.click({"Grid", "Add..."});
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

// Waits for a line of the status area that holds the text.
inline void wait_problem(const AppWindow& app, const std::string& text)
{
    app.wait_until("the status area says " + text, [&] {
        const Look look = app.look();
        const auto lines = look.find({"Problems", "line:"});
        return std::any_of(lines.begin(), lines.end(), [&text](const Part& line) {
            return line.name.find(text) != std::string::npos;
        });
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
}

// Gives the selected MIDI Track an Instrument: a test plugin, or the pitch and
// gate device.
inline void choose_instrument(AppWindow& app, const std::string& name)
{
    app.click({"Chain", "Instrument", "Choose"});
    app.pick({name});
}

inline const std::string test_instrument = "Evenflow Test Recorder Instrument";
inline const std::string test_effect = "Evenflow Test Recorder Effect";
inline const std::string pitch_and_gate = "Pitch and gate device (CV)";

} // namespace evenflow::test::ui
