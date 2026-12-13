// SPDX-License-Identifier: AGPL-3.0-or-later

// The main window: its parts, its menus and its shortcuts (UI-1, UI-2, UI-20).

#include "app_window.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace evenflow::test::ui;

namespace {

const Path play{"Transport", "button:Play"};

std::vector<std::string> items_of_the_open_menu(const AppWindow& app)
{
    std::vector<std::string> items;
    for (const Part& item : app.look().find({"menu:", "menu item:"})) {
        items.push_back(item.name);
    }
    return items;
}

} // namespace

TEST_CASE("The window has its parts where the spec says", "[ui][UI-1][UI-2]")
{
    AppWindow app;
    const Part transport = app.part({"Transport"});
    const Part grid = app.part({"Grid"});
    const Part mixer = app.part({"Mixer"});
    const Part chain = app.part({"Chain"});
    const Part modulation = app.part({"Modulation"});
    const Part problems = app.part({"Problems"});
    CHECK(transport.y < grid.y);
    CHECK(grid.y < mixer.y);
    CHECK(mixer.y < chain.y);
    CHECK(chain.y < modulation.y);
    CHECK(modulation.y < problems.y);

    // A mixer strip is under its Grid column.
    const Part column = app.part({"Grid", "track:Audio 1"});
    const Part name = app.part({"Mixer", "Audio 1 name"});
    CHECK(name.centre().x > column.x);
    CHECK(name.centre().x < column.x + column.width);

    for (const char* control : {"Play", "Stop", "Position", "label:Tempo", "Beats in a bar",
                                "Beat length", "Launch quantization", "Metronome", "Dropouts",
                                "CPU load"}) {
        INFO(control);
        CHECK(app.shows({"Transport", control}));
    }
    CHECK(app.shows({"window:Untitled - Evenflow"}));
}

TEST_CASE("The detail area shows what is selected", "[ui][UI-4]")
{
    AppWindow app;
    app.click({"Grid", "Add..."});
    app.pick({"Add MIDI Track"});
    app.wait_for({"Grid", "track:MIDI 1"});
    app.click({"Grid", "track:MIDI 1"});
    app.wait_value({"Chain", "Track"}, "MIDI 1");
    CHECK_FALSE(app.shows({"component:Clip"}));

    app.click({"Grid", "slot:MIDI 1, 1"});
    app.wait_value({"component:Clip", "editor:Name"}, "MIDI clip");
    CHECK_FALSE(app.shows({"Chain"}));
    // Room for more than an octave of notes.
    CHECK(app.part({"component:Clip", "notes:Notes"}).height >= 13 * 10);

    // By hand, and back by selecting the same clip again.
    app.click({"Show the chain"});
    app.wait_value({"Chain", "Track"}, "MIDI 1");
    CHECK(app.part({"Show the chain"}).on);
    CHECK(app.shows({"Modulation"}));
    app.click({"Grid", "slot:MIDI 1, 1"});
    app.wait_for({"component:Clip", "editor:Name"});
    CHECK(app.part({"Show the clip"}).on);
    app.click({"Show the chain"});
    app.click({"Show the clip"});
    app.wait_for({"component:Clip", "editor:Name"});
    app.click({"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "Track"}, "Audio 1");
}

TEST_CASE("The menus hold every command", "[ui][UI-20]")
{
    AppWindow app;
    app.click({"menu item:File"});
    app.wait_for({"menu:", "menu item:Quit"});
    CHECK(items_of_the_open_menu(app)
          == std::vector<std::string>{"New", "Open...", "Save", "Save As...",
                                      "Collect Files Into Project", "Settings...", "Quit"});
    app.press("escape");
    app.wait_gone({"menu:"});
    app.click({"menu item:Edit"});
    app.wait_for({"menu:", "menu item:Delete"});
    CHECK_FALSE(app.part({"menu:", "menu item:Undo"}).enabled);
    CHECK_FALSE(app.part({"menu:", "menu item:Redo"}).enabled);
    CHECK_FALSE(app.part({"menu:", "menu item:Delete"}).enabled);
    CHECK_FALSE(app.part({"menu:", "menu item:Duplicate"}).enabled);
    CHECK_FALSE(app.part({"menu:", "menu item:Launch Selection"}).enabled);
    CHECK(app.shows({"menu:", "menu item:Add Audio Track"}));
    app.press("escape");
    app.wait_gone({"menu:"});
    app.click({"menu item:View"});
    app.wait_for({"menu:", "menu item:Show Plugin Windows"});
    CHECK_FALSE(app.part({"menu:", "menu item:Show Plugin Windows"}).enabled);
    app.press("escape");
}

TEST_CASE("Space plays and stops whatever was clicked last", "[ui][UI-20][TR-2]")
{
    AppWindow app{{.sound = true}};
    const auto playing = [&](bool wanted) {
        app.wait_until(play, wanted ? "is on" : "is off",
                       [wanted](const Part& part) { return part.on == wanted; });
    };
    app.press("space");
    playing(true);
    app.press("space");
    playing(false);

    app.click({"Mixer", "Audio 1 mute"});
    app.press("space");
    playing(true);
    app.press("space");
    playing(false);

    // After a number was typed, too.
    app.set({"Transport", "slider:Tempo"}, "90");
    app.wait_value({"Transport", "slider:Tempo"}, "90.00 BPM");
    app.press("space");
    playing(true);
    app.pick_from_menu({"Edit", "Play / Stop"});
    playing(false);

    app.press("ctrl+comma");
    app.wait_for({"window:Settings"});
    app.press("space");
    playing(true);
    app.press("space");
    playing(false);
}

TEST_CASE("Undo and Redo work from the keys and the menu", "[ui][UI-20][PRJ-30]")
{
    AppWindow app;
    const Path tempo{"Transport", "slider:Tempo"};
    app.set(tempo, "90");
    app.wait_value(tempo, "90.00 BPM");
    app.press("ctrl+z");
    app.wait_value(tempo, "120.00 BPM");
    app.press("ctrl+shift+z");
    app.wait_value(tempo, "90.00 BPM");
    app.press("ctrl+z");
    app.wait_value(tempo, "120.00 BPM");
    app.press("ctrl+y");
    app.wait_value(tempo, "90.00 BPM");

    app.click({"menu item:Edit"});
    app.wait_for({"menu:", "menu item:Undo Change Tempo"});
    app.pick({"Undo Change Tempo"});
    app.wait_value(tempo, "120.00 BPM");
    app.pick_from_menu({"Edit", "Redo Change Tempo"});
    app.wait_value(tempo, "90.00 BPM");
}

TEST_CASE("The history list jumps to any step", "[ui][PRJ-32]")
{
    AppWindow app;
    const Path tempo{"Transport", "slider:Tempo"};
    app.set(tempo, "90");
    app.wait_value(tempo, "90.00 BPM");
    app.click({"Mixer", "Audio 1 mute"});
    app.wait_until({"Mixer", "Audio 1 mute"}, "is on", [](const Part& part) { return part.on; });
    app.pick_from_menu({"Edit", "History..."});
    app.wait_for({"window:History"});
    INFO(app.look().text({"window:History"}));
    app.click({"window:History", "Change Tempo"});
    app.wait_for({"window:History", "Change Tempo, current"});
    app.wait_until({"Mixer", "Audio 1 mute"}, "is off",
                   [](const Part& part) { return !part.on; });
    CHECK(app.value(tempo) == "90.00 BPM");

    // The window's keys are the main window's, and closing it only hides it.
    app.press("ctrl+z");
    app.wait_value(tempo, "120.00 BPM");
    app.close_window("History");
    app.wait_gone({"window:History"});
    app.pick_from_menu({"Edit", "History..."});
    app.wait_for({"window:History", "Change Tempo, undone"});
}

TEST_CASE("A click in the main window leaves the other windows above it", "[ui][UI-1]")
{
    AppWindow app;
    app.press("ctrl+comma");
    app.wait_for({"window:Settings"});
    app.move_window("Settings", {100, 300}); // beside the Transport and most of the Grid
    app.click({"Mixer", "Audio 1 mute"});
    app.wait_until({"Mixer", "Audio 1 mute"}, "is on", [](const Part& part) { return part.on; });
    CHECK(app.window_titles()
          == std::vector<std::string>{"Untitled - Evenflow", "Settings"}); // the topmost last
}

TEST_CASE("The window can be made smaller and larger", "[ui][UI-1]")
{
    AppWindow app;
    app.resize_window("Untitled - Evenflow", {900, 620});
    app.wait_until({"window:Untitled - Evenflow"}, "is smaller",
                   [](const Part& part) { return part.width <= 900; });
    for (const char* view : {"Transport", "Grid", "Mixer", "Chain", "Modulation"}) {
        INFO(view);
        CHECK(app.part({view}).height >= 40);
    }
}
