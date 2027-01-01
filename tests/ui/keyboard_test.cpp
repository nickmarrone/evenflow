// SPDX-License-Identifier: AGPL-3.0-or-later

// The window with the keys alone (UI-64), and what it tells screen readers (UI-65). Here is
// what the arrows, F6 and Shift+F10 do. That Tab reaches each control, and that each has a
// name, is checked in every window test (AppWindow::note_gaps()).

#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

namespace {

bool has_keys(const AppWindow& app, const Path& path)
{
    return app.look().find(path).front().focused;
}

void wait_keys(const AppWindow& app, const Path& path)
{
    app.wait_until(path, "has the keys", [](const Part& part) { return part.focused; });
}

} // namespace

TEST_CASE("F6 goes from area to area, and back to where the keys were",
          "[ui][UI-64][TEST-11][sound]")
{
    AppWindow app{{.sound = true}};
    app.wait_for({"Grid", "track:Audio 1"});
    // Wherever they are first, they come to the transport bar.
    const Path play{"Transport", "button:Play"};
    const Path stop{"Transport", "button:Stop"};
    const auto in = [&app](const std::string& area) { return app.keys_in(area); };
    for (int n = 0; n < 8 && !in("Transport"); ++n) {
        app.press("f6");
    }
    REQUIRE(in("Transport"));
    app.tab_to(stop);
    for (const std::string area : {"Left panel", "Grid", "Mixer", "Lower area", "Status bar"}) {
        app.press("f6");
        app.wait_until("the keys are in " + area, [&] { return in(area); });
    }
    app.press("f6");
    wait_keys(app, stop); // where they were
    app.press("shift+f6");
    app.wait_until("the keys are in the status bar", [&] { return in("Status bar"); });

    // Return presses a button, and the space bar plays wherever the keys are.
    app.press("f6");
    app.tab_to({"Transport", "Perform"});
    app.press("return");
    wait_on(app, {"Transport", "Perform"});
    app.press("space");
    wait_on(app, play);
    app.press("space");
    wait_off(app, play);
}

TEST_CASE("The arrows go through the Grid, and say where they are", "[ui][UI-64][UI-65][TEST-11]")
{
    AppWindow app;
    add_midi_track(app);
    app.click({"Grid", "track:MIDI 1"});
    const Path grid{"Grid"};
    app.press("down");
    app.press("shift+f10");
    app.pick({"New MIDI clip"});
    const auto selected = [&app](const Path& path) {
        app.wait_until(path, "is selected", [](const Part& part) { return part.selected; });
    };
    selected({"Grid", "slot:MIDI 1, 1"});
    app.wait_until(grid, "tells the clip", [](const Part& part) {
        return part.value.find("MIDI 1, 1") != std::string::npos;
    });

    app.press("down");
    selected({"Grid", "slot:MIDI 1, 2"});
    app.press("left");
    selected({"Grid", "slot:Audio 1, 2"});
    app.press("left");
    selected({"Grid", "scene:2"});
    app.press("up");
    selected({"Grid", "scene:1"});
    app.press("right");
    selected({"Grid", "slot:Audio 1, 1"});
    app.press("up");
    selected({"Grid", "track:Audio 1"});
    app.press("shift+right");
    selected({"Grid", "track:Audio 1"});
    selected({"Grid", "track:MIDI 1"});
    app.press("right");
    selected({"Grid", "track:Main"});
    app.press("left");
    selected({"Grid", "track:MIDI 1"});

    // With Alt they move what is selected: the track, then the clip.
    app.press("alt+left");
    app.wait_until("MIDI 1 is left of Audio 1", [&app] {
        return app.part({"Grid", "track:MIDI 1"}).x < app.part({"Grid", "track:Audio 1"}).x;
    });
    app.press("down");
    selected({"Grid", "slot:MIDI 1, 1"});
    app.press("alt+down");
    selected({"Grid", "slot:MIDI 1, 2"});
    app.wait_until({"Grid", "slot:MIDI 1, 2"}, "has the clip", says_something);
    app.press("ctrl+z");
    app.wait_until({"Grid", "slot:MIDI 1, 1"}, "has the clip", says_something);
}

TEST_CASE("The arrows move a control, and Return opens a list", "[ui][UI-64][TEST-11]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    const Path volume{"Mixer", "slider:Audio 1 volume"};
    app.press("f6");
    app.tab_to(volume);
    const std::string before = app.value(volume);
    app.press("down");
    app.wait_until(volume, "has moved", [&](const Part& part) { return part.value != before; });
    CHECK(has_keys(app, volume));

    app.press("shift+f6");
    app.press("shift+f6");
    app.press("shift+f6");
    const Path quantization{"Transport", "choice:Launch quantization"};
    app.tab_to(quantization);
    app.press("return");
    app.wait_for({"menu item:1/4"});
    app.press("escape");
    app.wait_gone({"menu item:1/4"});
}

TEST_CASE("A device is added, selected and taken away with the keys", "[ui][UI-64][TEST-11]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.press("f6");
    app.press("f6");
    app.tab_to({"Chain", "button:+ Device"});
    app.press("return");
    app.wait_for({"menu item:Utility"});
    app.pick({"Utility"});
    const Path card{"Chain", "component:Effect 1"};
    app.wait_for(card);
    app.tab_to(card);
    app.press("return");
    app.press("shift+tab"); // and back
    app.tab_to(card);
    app.tab_to({"Chain", "component:Effect 1", "button:Device menu"});
    app.press("return");
    app.pick({"Remove"});
    app.wait_gone(card);
}

TEST_CASE("Notes are written and changed with the keys", "[ui][UI-64][UI-65][TEST-11]")
{
    AppWindow app;
    add_midi_track(app);
    app.right_click({"Grid", "slot:MIDI 1, 1"});
    app.pick({"New MIDI clip"});
    const Path notes{"Clip", "Notes"};
    app.wait_for(notes);
    app.press("f6");
    app.press("f6");
    app.tab_to(notes);
    app.press("ctrl+return");
    const Path chosen{"Clip", "text:Notes chosen"};
    app.wait_for(chosen);
    app.press("ctrl+return");
    app.wait_until("there are two notes", [&app] {
        return app.look().find({"Clip", "note:"}).size() == 2;
    });
    const std::string first = app.value(chosen);
    app.press("up");
    app.wait_until(chosen, "is another pitch", [&](const Part& part) { return part.value != first; });
    app.press("ctrl+left");
    app.wait_value(chosen, first);
    app.press("delete");
    app.wait_until("there is one note", [&app] {
        return app.look().find({"Clip", "note:"}).size() == 1;
    });
}

TEST_CASE("A slider moves in fine steps, is typed into and goes back with the keys",
          "[ui][UI-63][UI-64][TEST-11]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    const Path width{"Chain", "component:Effect 1 settings", "slider:Width"};
    app.click({"Grid", "track:Audio 1"});
    const std::string normal = app.value(width);
    app.press("f6");
    app.press("f6");
    app.tab_to(width);
    // The yellow line is around the whole setting, its name and its value too (UI-63).
    const Part cell = app.part({"Chain", "component:Effect 1 settings", "component:Width cell"});
    app.wait_until("the line is around it", [&] {
        return app.colour_at({cell.x + cell.width / 2, cell.y - 4}) == "f4e04d"
               && app.colour_at({cell.x - 4, cell.y + cell.height / 2}) == "f4e04d"
               && app.colour_at({cell.x + cell.width / 2, cell.y + cell.height + 3}) == "f4e04d";
    });
    app.press("shift+down");
    app.wait_until(width, "has moved", [&](const Part& part) { return part.value != normal; });
    app.press("delete");
    app.wait_value(width, normal);
    app.press("return");
    app.press("ctrl+a");
    app.type("50");
    app.press("return");
    app.wait_until(width, "is 50 %", [](const Part& part) { return part.value.starts_with("50"); });
}

TEST_CASE("The arrows go along the tabs, and make the lower area taller", "[ui][UI-64][TEST-11]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.press("f6");
    app.press("f6");
    app.tab_to({"Lower area", "Show the chain"});
    app.press("right");
    wait_keys(app, {"Lower area", "Show the clip"});
    wait_on(app, {"Lower area", "Show the clip"});
    app.press("left");
    wait_on(app, {"Lower area", "Show the chain"});

    const Path edge{"Lower area", "Height of the lower area"};
    app.press("shift+tab");
    app.tab_to(edge);
    const int before = app.part({"Lower area"}).height;
    app.press("up");
    app.wait_until({"Lower area"}, "is taller", [&](const Part& part) { return part.height > before; });
}

TEST_CASE("Tracks, places in a waveform and steps are chosen with the keys",
          "[ui][UI-64][UI-65][TEST-11]")
{
    AppWindow app;
    add_midi_track(app);
    write_tone(app.home() / "tone.wav", 2.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 1");

    // The strip of all tracks.
    app.click({"Grid", "track:MIDI 1"});
    app.press("shift+tab");
    const Path all{"All tracks"};
    for (int n = 0; n < 20 && !has_keys(app, all); ++n) {
        app.press("tab");
    }
    REQUIRE(has_keys(app, all));
    app.press("right");
    app.wait_until(all, "tells a track", says_something);
    app.press("return");
    app.wait_until({"Grid", "track:Audio 1"}, "is selected",
                   [](const Part& part) { return part.selected; });

    for (int n = 0; n < 20 && !has_keys(app, {"Grid"}); ++n) {
        app.press("shift+tab");
    }
    app.press("down");
    const Path waveform{"component:Clip", "Waveform"};
    app.wait_for(waveform);
    app.press("f6");
    app.press("f6");
    app.tab_to(waveform);
    app.press("right");
    app.wait_until(waveform, "tells the place", says_something);
    const std::string start = app.value(waveform);
    app.press("right");
    app.wait_until(waveform, "tells another",
                   [&](const Part& part) { return part.value != start; });
    app.press("shift+f10");
    app.wait_for({"menu item:Add Anchor here"});
    app.press("escape");

    show_source(app);
    add_source(app, "Step sequencer", "SEQ 1");
    const Path steps{"component:CV", "Steps"};
    app.wait_for(steps);
    app.tab_to(steps);
    app.press("right");
    app.wait_until(steps, "tells the second",
                   [](const Part& part) { return part.value.starts_with("Step 2"); });
    app.press("shift+up");
    app.wait_value(steps, "Step 2: 10%");
}

TEST_CASE("A list that a key opens has the keyboard's line around it", "[ui][UI-58][UI-63][TEST-11]")
{
    AppWindow app; // without sound, which is a problem
    const Path button{"Status bar", "Problems"};
    app.wait_until(button, "can be opened", [](const Part& part) { return part.enabled; });
    app.press("shift+f6");
    app.tab_to(button);
    app.press("return");
    app.wait_for({"Problem list", "Heading"});
    app.wait_until("the line is there", [&] {
        const Part list = app.part({"Problem list"});
        return app.colour_at({list.x - 4, list.y + list.height / 2}) == "f4e04d";
    });
}

TEST_CASE("What came with controllers, tempo sync and places is reached with the keys in both layouts",
          "[ui][UI-170][UI-64][UI-65][TEST-30]")
{
    AppWindow app;
    app.resize_window("Untitled - Evenflow", {1440, 900});
    app.click({"Grid", "track:Audio 1"});
    app.press("ctrl+alt+p"); // a place, so that there is one to go to
    show_rows(app, "Cue and crossfader");
    const Path to_places{"Grid", "component:Go to"};
    app.wait_for(to_places);
    for (const std::string layout : {"Build", "Perform"}) {
        CAPTURE(layout);
        app.click({"Transport", "button:" + layout});
        wait_on(app, {"Transport", "button:" + layout});
        app.click({"Grid", "track:Audio 1"});
        app.tab_to(to_places);
        app.press("right");
        app.wait_until(to_places, "says its name",
                       [](const Part& part) { return part.value.find("Place 1") != std::string::npos; });
        app.tab_to({"Cue and crossfader", "slider:Crossfader"});
        for (int n = 0; n < 8 && !app.keys_in("Transport"); ++n) {
            app.press("f6");
        }
        app.tab_to({"Transport", "button:Tempo sync"});
        const Path map{"Transport", "button:Map controllers"};
        app.tab_to(map);
        app.press("return");
        wait_on(app, map);
        app.press("return");
        wait_off(app, map);

        app.press("ctrl+alt+b");
        app.wait_until({"Browser", "Search the browser"}, "has the keys",
                       [](const Part& part) { return part.focused; });
        app.tab_to({"Browser", "button:Devices"});
        app.press("ctrl+alt+b");
        app.wait_gone({"Browser", "Search the browser"});
    }
}
