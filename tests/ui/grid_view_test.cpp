// SPDX-License-Identifier: AGPL-3.0-or-later

// The Grid: tracks, Scenes and Slots, worked with the mouse, the menus and the
// keys (GRID-1 to GRID-10).

#include "material.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <evenflow/app/midi_port_settings.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::test::ui;

namespace {

std::vector<std::string> tracks(const AppWindow& app)
{
    std::vector<std::string> names;
    for (const Part& track : app.look().find({"Grid", "track:"})) {
        if (track.name != "Main") { // which is always there
            names.push_back(track.name);
        }
    }
    return names;
}

using Names = std::vector<std::string>;

void wait_tracks(const AppWindow& app, const Names& names)
{
    std::string wanted;
    for (const std::string& name : names) {
        wanted += (wanted.empty() ? "the tracks " : ", ") + name;
    }
    app.wait_until(wanted, [&] { return tracks(app) == names; });
}

std::string clip_in(const AppWindow& app, const std::string& slot)
{
    return app.value({"Grid", "slot:" + slot});
}

} // namespace

TEST_CASE("Tracks are added, renamed, coloured, moved, copied and deleted", "[ui][GRID-6]")
{
    AppWindow app;
    add_midi_track(app);
    app.click({"Grid", "+ Track"});
    app.pick({"Add Audio Track"});
    wait_tracks(app, {"Audio 1", "MIDI 1", "Audio 2"});

    // By its menu.
    app.right_click({"Grid", "track:Audio 2"});
    app.pick({"Rename track..."});
    app.wait_until({"Grid", "editor:Name"}, "has the keyboard",
                   [](const Part& part) { return part.focused; });
    app.type("Drums");
    app.press("return");
    wait_tracks(app, {"Audio 1", "MIDI 1", "Drums"});
    app.wait_for({"Mixer", "Drums volume"});

    // With a double-click: Escape keeps the name, a click elsewhere takes it.
    app.double_click({"Grid", "track:MIDI 1"});
    app.wait_for({"Grid", "editor:Name"});
    app.type("Wrong");
    app.press("escape");
    app.wait_gone({"Grid", "editor:Name"});
    wait_tracks(app, {"Audio 1", "MIDI 1", "Drums"});
    app.double_click({"Grid", "track:MIDI 1"});
    app.wait_for({"Grid", "editor:Name"});
    app.type("Bass");
    app.click({"Grid", "track:Drums"});
    wait_tracks(app, {"Audio 1", "Bass", "Drums"});
    // Delete and the letters are the field's while it has the keyboard.
    app.double_click({"Grid", "track:Bass"});
    app.wait_for({"Grid", "editor:Name"});
    app.press("delete");
    app.type("a b");
    app.press("return");
    wait_tracks(app, {"Audio 1", "a b", "Drums"});

    app.right_click({"Grid", "track:Drums"});
    app.pick({"Colour", "Red"});
    app.wait_until({"Grid", "track:Drums"}, "is red",
                   [](const Part& part) { return part.colour == "DC3C3C"; });
    app.right_click({"Grid", "track:Drums"});
    app.pick({"Colour", "Default"});
    app.wait_until({"Grid", "track:Drums"}, "has its own colour no more",
                   [](const Part& part) { return part.colour != "DC3C3C"; });

    app.right_click({"Grid", "track:Drums"});
    app.wait_for({"menu item:Move right"});
    CHECK_FALSE(app.part({"menu item:Move right"}).enabled);
    app.pick({"Move left"});
    wait_tracks(app, {"Audio 1", "Drums", "a b"});
    app.right_click({"Grid", "track:Audio 1"});
    app.pick({"Move right"});
    wait_tracks(app, {"Drums", "Audio 1", "a b"});
    app.drag_to({"Grid", "track:a b"}, {"Grid", "track:Drums"});
    wait_tracks(app, {"a b", "Drums", "Audio 1"});

    app.right_click({"Grid", "track:Drums"});
    app.pick({"Duplicate track"});
    app.wait_until("four tracks", [&] { return tracks(app).size() == 4; });
    CHECK(app.part({"Grid", "track:" + tracks(app)[2]}).selected);
    app.press("ctrl+d");
    app.wait_until("five tracks", [&] { return tracks(app).size() == 5; });
    app.press("delete");
    app.press("backspace"); // nothing is selected now
    app.wait_until("four tracks", [&] { return tracks(app).size() == 4; });
    app.right_click({"Grid", "track:Audio 1"});
    app.pick({"Delete track"});
    app.wait_gone({"Grid", "track:Audio 1"});
    CHECK(tracks(app).size() == 3);

    // Undone and redone, each view follows the tracks in its own time: none may
    // show one that has just gone.
    for (int round = 0; round < 5; ++round) {
        app.press("ctrl+z");
        app.wait_until("four tracks again", [&] { return tracks(app).size() == 4; });
        app.press("ctrl+shift+z");
        app.wait_until("three tracks again", [&] { return tracks(app).size() == 3; });
    }
}

TEST_CASE("A Group is added, with a strip and a chain and no clips", "[ui][GRP-1][GRP-3]")
{
    AppWindow app;
    app.click({"Grid", "+ Track"});
    app.pick({"Add Group"});
    wait_tracks(app, {"Audio 1", "Group 1"});
    app.wait_value({"Grid", "track:Group 1"}, "Group");
    app.wait_for({"Mixer", "Group 1 volume"});

    // Its Slots make no clip and ask for no file.
    app.click({"Grid", "slot:Group 1, 1"});
    app.wait_until({"Grid", "slot:Group 1, 1"}, "is selected",
                   [](const Part& part) { return part.selected; });
    app.right_click({"Grid", "slot:Group 1, 1"});
    app.wait_for({"menu item:Add Group"});
    CHECK(app.look().find({"menu item:Import audio file..."}).empty());
    CHECK(app.look().find({"menu item:New MIDI clip"}).empty());
    app.press("escape");
    CHECK(clip_in(app, "Group 1, 1").empty());

    app.press("ctrl+z");
    wait_tracks(app, {"Audio 1"});
    app.press("ctrl+shift+z");
    wait_tracks(app, {"Audio 1", "Group 1"});
}

TEST_CASE("A Return is added right of the tracks, with a strip and a chain and no Slots",
          "[ui][SEND-1][UI-30]")
{
    AppWindow app;
    heighten(app);
    app.click({"Grid", "+ Track"});
    app.pick({"Add Return"});
    wait_tracks(app, {"Audio 1", "Return 1"});
    app.wait_value({"Grid", "track:Return 1"}, "Return");
    app.wait_for({"Mixer", "Return 1 volume"});
    CHECK(app.look().find({"Grid", "slot:Return 1, 1"}).empty());
    CHECK(app.look().find({"Grid", "button:Stop Return 1"}).empty());
    CHECK(app.look().find({"Grid", "button:Stop Audio 1"}).size() == 1);

    // Tracks go left of it, and it into no Group.
    add_midi_track(app);
    wait_tracks(app, {"Audio 1", "MIDI 1", "Return 1"});
    app.drag_to({"Grid", "track:Audio 1"}, {"Grid", "track:Return 1"});
    wait_tracks(app, {"MIDI 1", "Audio 1", "Return 1"});
    app.click({"Grid", "track:Audio 1"});
    app.click({"Grid", "track:Return 1"}, "ctrl");
    app.wait_until({"Grid", "track:Return 1"}, "is selected",
                   [](const Part& part) { return part.selected; });
    app.press("ctrl+g");
    app.right_click({"Grid", "track:Return 1"});
    app.wait_until({"menu item:Group tracks"}, "is off",
                   [](const Part& part) { return !part.enabled; });
    app.press("escape");
    wait_tracks(app, {"MIDI 1", "Audio 1", "Return 1"});

    // Deleted with its Sends as one step.
    app.click({"Grid", "track:Return 1"});
    app.wait_for({"Mixer", "slider:Audio 1 send to Return 1"});
    app.press("delete");
    wait_tracks(app, {"MIDI 1", "Audio 1"});
    app.wait_gone({"Mixer", "slider:Audio 1 send to Return 1"});
    app.press("ctrl+z");
    wait_tracks(app, {"MIDI 1", "Audio 1", "Return 1"});
    app.wait_for({"Mixer", "slider:Audio 1 send to Return 1"});
}

TEST_CASE("Tracks are grouped, dragged into a Group and out of it, and ungrouped",
          "[ui][GRP-1][GRP-2]")
{
    AppWindow app;
    app.click({"Grid", "+ Track"});
    app.pick({"Add Audio Track"});
    app.click({"Grid", "+ Track"});
    app.pick({"Add MIDI Track"});
    wait_tracks(app, {"Audio 1", "Audio 2", "MIDI 1"});
    const auto selected = [&app](const std::string& track) {
        return app.part({"Grid", "track:" + track}).selected;
    };
    const auto wait_selected = [&](const std::vector<std::string>& tracks_selected) {
        app.wait_until("the tracks are selected", [&] {
            const auto all = tracks(app);
            return std::ranges::all_of(all, [&](const std::string& track) {
                return selected(track)
                       == (std::ranges::find(tracks_selected, track) != tracks_selected.end());
            });
        });
    };

    // With Ctrl one at a time, with Shift all from one to another.
    app.click({"Grid", "track:MIDI 1"});
    app.click({"Grid", "track:Audio 1"}, "shift");
    wait_selected({"Audio 1", "Audio 2", "MIDI 1"});
    app.click({"Grid", "track:Audio 2"}, "ctrl");
    wait_selected({"Audio 1", "MIDI 1"});
    app.press("ctrl+g");
    wait_tracks(app, {"Group 1", "Audio 1", "MIDI 1", "Audio 2"});
    wait_selected({"Group 1"});
    app.press("ctrl+shift+g");
    wait_tracks(app, {"Audio 1", "MIDI 1", "Audio 2"});
    wait_selected({"Audio 1", "MIDI 1"});
    app.right_click({"Grid", "track:MIDI 1"});
    app.pick({"Group tracks"});
    wait_tracks(app, {"Group 1", "Audio 1", "MIDI 1", "Audio 2"});

    // Into the Group, then out of it before it: the Group moves without them.
    app.drag_to({"Grid", "track:Audio 2"}, {"Grid", "track:Group 1"});
    app.right_click({"Grid", "track:Audio 2"});
    app.pick({"Move left"}); // past one track: outside it would pass the Group
    wait_tracks(app, {"Group 1", "Audio 1", "Audio 2", "MIDI 1"});
    // Where else a track can be dropped, and what goes with it, is checked at the model
    // (grid_model_test.cpp).
    app.click({"Grid", "track:Audio 1"});
    app.click({"Grid", "track:MIDI 1"}, "ctrl");
    wait_selected({"Audio 1", "MIDI 1"});
    // A plain click selects one of them alone.
    app.click({"Grid", "track:Audio 1"});
    wait_selected({"Audio 1"});

    // Several at once, from the menu.
    app.click({"Grid", "track:MIDI 1"}, "ctrl");
    app.right_click({"Grid", "track:Audio 1"});
    app.pick({"Duplicate tracks"});
    wait_tracks(app,
                {"Group 1", "Audio 1", "Audio 1 copy", "Audio 2", "MIDI 1", "MIDI 1 copy"});
    wait_selected({"Audio 1 copy", "MIDI 1 copy"});
    app.right_click({"Grid", "track:MIDI 1 copy"});
    app.pick({"Delete tracks"});
    wait_tracks(app, {"Group 1", "Audio 1", "Audio 2", "MIDI 1"});

    // The Edit menu does the same as the keys.
    app.click({"Grid", "track:Group 1"});
    app.click({"menu bar:", "menu item:Edit"});
    app.wait_for({"menu item:Ungroup"});
    // The menu is not so tall that it covers the bar.
    CHECK(app.part({"menu:"}).y
          >= app.part({"menu bar:"}).y + app.part({"menu bar:"}).height - 2);
    app.press("escape");
    app.wait_gone({"menu:"});
    app.pick_from_menu({"Edit", "Ungroup"});
    wait_tracks(app, {"Audio 1", "Audio 2", "MIDI 1"});
    app.press("ctrl+z");
    app.right_click({"Grid", "track:Group 1"});
    app.pick({"Ungroup tracks"});
    wait_tracks(app, {"Audio 1", "Audio 2", "MIDI 1"});
}

TEST_CASE("Several clips are selected, dragged, coloured and deleted together", "[ui][UI-173]")
{
    AppWindow app;
    app.click({"Grid", "button:+ Track"});
    app.pick({"Add MIDI Track"});
    const auto slot = [](const char* scene) {
        return Path{"Grid", std::string("slot:MIDI 1, ") + scene};
    };
    const auto filled = [](const Part& part) { return !part.value.empty(); };
    const auto selected = [](const Part& part) { return part.selected; };
    for (const char* const scene : {"1", "2"}) {
        app.click(slot(scene));
        app.wait_until(slot(scene), "has a clip", filled);
    }
    app.click(slot("1"));
    app.wait_until(slot("2"), "is not selected", [](const Part& part) { return !part.selected; });
    app.press("ctrl+a");
    app.wait_until(slot("2"), "is selected too", selected);
    CHECK(app.part(slot("1")).selected);
    app.wait_value({"component:Clip", "text:Clips selected"}, "2");
    app.keep_picture("several-clips");

    app.drag_to(slot("2"), slot("4"));
    app.wait_until(slot("4"), "has a clip", filled);
    app.wait_until(slot("3"), "has the other", filled);
    CHECK(app.value(slot("1")).empty());
    CHECK(app.part(slot("3")).selected);

    app.right_click(slot("3"));
    app.pick({"Colour", "Blue"});
    app.wait_until("both have the colour", [&] {
        const Part one = app.part(slot("3"));
        return !one.colour.empty() && one.colour == app.part(slot("4")).colour;
    });
    app.right_click(slot("3"));
    app.pick({"Launch mode", "Gate"});
    app.right_click(slot("3"));
    app.pick({"Launch quantization", "1/4"});
    app.right_click(slot("3"));
    app.pick({"Duplicate clips"});
    app.wait_until(slot("5"), "has a copy", filled);
    app.wait_until(slot("6"), "has a copy, which is selected", selected);
    app.right_click(slot("5"));
    app.pick({"Delete clips"});
    app.wait_until(slot("6"), "is empty", [](const Part& part) { return part.value.empty(); });
    CHECK(app.value(slot("5")).empty());
    for (const char* const scene : {"4", "3"}) {
        app.click_at(slot(scene), {60, 8});
        app.wait_until(slot(scene), "is selected", selected);
        app.wait_value({"component:Clip", "choice:Launch mode"}, "Gate");
        app.wait_value({"component:Clip", "choice:Launch quantization"}, "1/4");
    }
    // A click on one of them leaves it alone, and Ctrl adds the other again.
    app.click_at(slot("3"), {60, 8});
    app.wait_until(slot("4"), "is not selected", [](const Part& part) { return !part.selected; });
    app.click_at(slot("4"), {60, 8}, "ctrl");
    app.wait_until(slot("4"), "is selected", selected);
    app.press("delete");
    app.wait_until(slot("3"), "is empty", [](const Part& part) { return part.value.empty(); });
    CHECK(app.value(slot("4")).empty());
}

TEST_CASE("Scenes are added, renamed, coloured, moved, copied and deleted", "[ui][GRID-6]")
{
    AppWindow app;
    app.right_click({"Grid", "scene:2"});
    app.pick({"Rename Scene..."});
    app.wait_for({"Grid", "editor:Name"});
    app.type("Verse");
    app.press("return");
    app.wait_for({"Grid", "scene:2  Verse"});
    app.double_click({"Grid", "scene:1"});
    app.wait_for({"Grid", "editor:Name"});
    app.type("Intro");
    app.press("return");
    app.wait_for({"Grid", "scene:1  Intro"});

    app.right_click({"Grid", "scene:1  Intro"});
    app.pick({"Colour", "Blue"});
    app.wait_until({"Grid", "scene:1  Intro"}, "is blue",
                   [](const Part& part) { return part.colour == "466ED2"; });

    app.right_click({"Grid", "scene:1  Intro"});
    app.wait_for({"menu item:Move up"});
    CHECK_FALSE(app.part({"menu item:Move up"}).enabled);
    app.pick({"Move down"});
    app.wait_for({"Grid", "scene:2  Intro"});
    app.right_click({"Grid", "scene:2  Intro"});
    app.pick({"Move up"});
    app.wait_for({"Grid", "scene:1  Intro"});
    app.drag_to({"Grid", "scene:1  Intro"}, {"Grid", "scene:3"});
    app.wait_for({"Grid", "scene:3  Intro"});
    CHECK(app.shows({"Grid", "scene:1  Verse"}));

    app.right_click({"Grid", "scene:1  Verse"});
    app.pick({"Duplicate Scene"});
    app.wait_for({"Grid", "scene:4  Intro"});
    CHECK(app.part({"Grid", "scene:2  Verse"}).selected);
    app.press("delete");
    app.wait_for({"Grid", "scene:3  Intro"});
    app.right_click({"Grid", "scene:3  Intro"});
    app.pick({"Delete Scene"});
    app.wait_for({"Grid", "scene:3"});

    // A new one comes last and is scrolled to, where there is no room for all.
    app.resize_window("Untitled - Evenflow", {1280, 720});
    app.wait_until({"Grid"}, "is low", [](const Part& part) { return part.height < 300; });
    for (int n = 0; n < 4; ++n) {
        app.click({"Grid", "Add Scene"});
    }
    app.wait_gone({"Grid", "scene:1  Verse"});
}

TEST_CASE("Clips are made, renamed, coloured, moved, copied and deleted", "[ui][GRID-1][GRID-6]")
{
    AppWindow app;
    add_midi_track(app);
    // A click on an empty Slot, and the Slot's menu.
    app.click({"Grid", "slot:MIDI 1, 1"});
    app.wait_value({"Grid", "slot:MIDI 1, 1"}, "MIDI clip");
    app.right_click({"Grid", "slot:MIDI 1, 2"});
    app.pick({"New MIDI clip"});
    app.wait_value({"Grid", "slot:MIDI 1, 2"}, "MIDI clip");

    app.right_click({"Grid", "slot:MIDI 1, 1"});
    app.pick({"Rename clip..."});
    app.wait_for({"Grid", "editor:Name"});
    app.type("Low");
    app.press("return");
    app.wait_value({"Grid", "slot:MIDI 1, 1"}, "Low");
    app.double_click({"Grid", "slot:MIDI 1, 2"});
    app.wait_for({"Grid", "editor:Name"});
    app.type("High");
    app.press("return");
    app.wait_value({"Grid", "slot:MIDI 1, 2"}, "High");

    app.right_click({"Grid", "slot:MIDI 1, 1"});
    app.pick({"Colour", "Teal"});
    app.wait_until({"Grid", "slot:MIDI 1, 1"}, "is teal",
                   [](const Part& part) { return part.colour == "32AAAA"; });

    app.right_click({"Grid", "slot:MIDI 1, 1"});
    app.pick({"Launch quantization", "None"});
    app.right_click({"Grid", "slot:MIDI 1, 1"});
    app.pick({"Launch quantization", "Global (1 bar)"});

    // Dragged to move, with Alt or Ctrl to copy. Only to the Slots clear of the
    // Grid's lower edge, where a drag scrolls it.
    app.drag_to({"Grid", "slot:MIDI 1, 2"}, {"Grid", "slot:MIDI 1, 3"});
    app.wait_value({"Grid", "slot:MIDI 1, 3"}, "High");
    CHECK(clip_in(app, "MIDI 1, 2").empty());
    app.drag_to({"Grid", "slot:MIDI 1, 3"}, {"Grid", "slot:MIDI 1, 2"}, "ctrl");
    app.wait_value({"Grid", "slot:MIDI 1, 2"}, "High");
    CHECK(clip_in(app, "MIDI 1, 3") == "High");
    app.right_click({"Grid", "slot:MIDI 1, 2"});
    app.pick({"Delete clip"});
    app.wait_value({"Grid", "slot:MIDI 1, 2"}, "");
    app.drag_to({"Grid", "slot:MIDI 1, 1"}, {"Grid", "slot:MIDI 1, 2"}, "alt");
    app.wait_value({"Grid", "slot:MIDI 1, 2"}, "Low");
    CHECK(clip_in(app, "MIDI 1, 1") == "Low");
    // Not to a track of the other kind, and it says so.
    app.drag_to({"Grid", "slot:MIDI 1, 2"}, {"Grid", "slot:Audio 1, 2"});
    app.wait_until({"Status bar", "Message"}, "says why",
                   [](const Part& part) { return !part.value.empty(); });
    CHECK(clip_in(app, "MIDI 1, 2") == "Low");
    CHECK(clip_in(app, "Audio 1, 2").empty());

    app.click({"Grid", "slot:MIDI 1, 3"});
    app.press("ctrl+d");
    app.wait_value({"Grid", "slot:MIDI 1, 4"}, "High");
    app.right_click({"Grid", "slot:MIDI 1, 3"});
    app.pick({"Delete clip"});
    app.wait_value({"Grid", "slot:MIDI 1, 3"}, "");
    app.right_click({"Grid", "slot:MIDI 1, 2"});
    app.pick({"Duplicate clip"});
    app.wait_value({"Grid", "slot:MIDI 1, 3"}, "Low");
    app.press("delete");
    app.wait_value({"Grid", "slot:MIDI 1, 3"}, "");
    app.click({"Grid", "slot:MIDI 1, 4"});
    app.press("backspace");
    app.wait_value({"Grid", "slot:MIDI 1, 4"}, "");
}

TEST_CASE("Files are imported into Slots", "[ui][AUD-1][MID-1]")
{
    AppWindow app;
    add_midi_track(app);
    write_tone(app.home() / "tone.wav");
    write_midi(app.home() / "tune.mid");

    const std::string audio = "Import an audio file into the Slot";
    app.click({"Grid", "slot:Audio 1, 1"}); // empty, so it asks for a file
    app.answer_chooser(audio, app.home() / "tone.wav");
    app.wait_value({"Grid", "slot:Audio 1, 1"}, "tone");
    app.right_click({"Grid", "slot:Audio 1, 2"});
    app.pick({"Import audio file..."});
    app.wait_for({"window:" + audio});
    app.click({"window:" + audio, "Cancel"});
    app.wait_gone({"window:" + audio});
    CHECK(clip_in(app, "Audio 1, 2").empty());

    app.right_click({"Grid", "slot:MIDI 1, 1"});
    app.pick({"Import MIDI file..."});
    app.answer_chooser("Import a MIDI file into the Slot", app.home() / "tune.mid");
    app.wait_value({"Grid", "slot:MIDI 1, 1"}, "tune");

    // Dropped from a file manager.
    app.drop_file(app.home() / "tone.wav", {"Grid", "slot:Audio 1, 3"});
    app.wait_value({"Grid", "slot:Audio 1, 3"}, "tone");
    app.drop_file(app.home() / "tune.mid", {"Grid", "slot:MIDI 1, 3"});
    app.wait_value({"Grid", "slot:MIDI 1, 3"}, "tune");
    // What cannot be read says why, and leaves the Slot as it is.
    evenflow::test::write_file(app.home() / "noise.wav", evenflow::test::Bytes{1, 2, 3});
    app.drop_file(app.home() / "noise.wav", {"Grid", "slot:Audio 1, 4"});
    app.wait_until({"Status bar", "Message"}, "says why",
                   [](const Part& part) { return !part.value.empty(); });
    CHECK(clip_in(app, "Audio 1, 4").empty());
}

TEST_CASE("Clips and Scenes are launched and stopped",
          "[ui][GRID-2][GRID-3][GRID-4][GRID-5][GRID-10][sound]")
{
    AppWindow app{{.sound = true}};
    add_midi_track(app);
    app.choose({"Transport", "Launch quantization"}, "None");
    app.click({"Grid", "slot:MIDI 1, 1"});
    app.wait_value({"Grid", "slot:MIDI 1, 1"}, "MIDI clip");
    app.click({"Grid", "slot:MIDI 1, 2"});
    app.wait_value({"Grid", "slot:MIDI 1, 2"}, "MIDI clip");
    const Path first{"Grid", "slot:MIDI 1, 1"};
    const Path second{"Grid", "slot:MIDI 1, 2"};
    const Point launch{10, 15};

    // The left edge launches; it starts the Transport too.
    app.click_at(first, launch);
    app.wait_until(first, "plays", is_on);
    app.wait_until({"Transport", "button:Play"}, "is on", is_on);
    app.click({"Grid", "Stop MIDI 1"});
    app.wait_until(first, "has stopped", is_off);

    // Return, the clip's menu, the Scene's edge and its menu.
    app.click(second);
    app.press("return");
    app.wait_until(second, "plays", is_on);
    app.right_click(first);
    app.pick({"Launch"});
    app.wait_until(first, "plays", is_on);
    app.wait_until(second, "has stopped", is_off);
    app.click_at({"Grid", "scene:2"}, launch);
    app.wait_until(second, "plays", is_on);
    app.right_click({"Grid", "scene:1"});
    app.pick({"Launch Scene"});
    app.wait_until(first, "plays", is_on);
    // A Scene stops the tracks it has no clip for.
    app.click_at({"Grid", "scene:3"}, launch);
    app.wait_until(first, "has stopped", is_off);

    // With a bar to wait for, a launch is pending until then.
    app.choose({"Transport", "Launch quantization"}, "8 bars");
    app.click_at(second, launch);
    app.wait_until(second, "waits", [](const Part& part) { return part.pending; });
    app.click({"Transport", "button:Stop"});
    app.wait_until({"Transport", "button:Play"}, "is off", is_off);
}

TEST_CASE("A clip's launch mode decides what holding and pressing its launch controls does",
          "[ui][GRID-30][GRID-32][GRID-33][GRID-35][UI-35][sound]")
{
    AppWindow app{{.sound = true}};
    add_midi_track(app);
    app.choose({"Transport", "Launch quantization"}, "None");
    const Path slot{"Grid", "slot:MIDI 1, 1"};
    const Point launch{10, 15};
    app.click(slot);
    app.wait_value(slot, "MIDI clip");
    app.right_click(slot);
    app.pick({"Launch mode", "Gate"});
    app.wait_value(slot, "MIDI clip, Gate");

    // It plays while the button or Return is down.
    app.press_and_hold_at(slot, launch, [&] {
        app.wait_until(slot, "plays", is_on);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        CHECK(app.part(slot).on);
    });
    app.wait_until(slot, "has stopped", is_off);
    app.hold_key("return", [&] {
        app.wait_until(slot, "plays", is_on);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        CHECK(app.part(slot).on);
    });
    app.wait_until(slot, "has stopped", is_off);
    // The menu and the Scene launch it for good.
    app.right_click(slot);
    app.pick({"Launch"});
    app.wait_until(slot, "plays", is_on);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(app.part(slot).on);

    app.right_click(slot);
    app.pick({"Launch mode", "Toggle"});
    app.wait_value(slot, "MIDI clip, Toggle");
    app.click_at(slot, launch);
    app.wait_until(slot, "has stopped", is_off);
    app.click_at(slot, launch);
    app.wait_until(slot, "plays", is_on);
    app.right_click(slot);
    app.pick({"Launch mode", "Trigger"});
    app.wait_value(slot, "MIDI clip");
}

TEST_CASE("Stop marks, cancelling what waits, and stopping everything",
          "[ui][GRID-40][GRID-41][GRID-42][GRID-44][UI-35][sound]")
{
    AppWindow app{{.sound = true}};
    add_midi_track(app);
    app.choose({"Transport", "Launch quantization"}, "None");
    const Path first{"Grid", "slot:MIDI 1, 1"};
    const Path second{"Grid", "slot:MIDI 1, 2"};
    const Path mark{"Grid", "stop mark:MIDI 1, 3"};
    const Point launch{10, 15};
    app.click(first);
    app.wait_value(first, "MIDI clip");
    app.click(second);
    app.wait_value(second, "MIDI clip");
    app.wait_gone({"Grid", "stop mark:MIDI 1, 1"});

    // The mark of an empty Slot stops the track, and without it a Scene does not.
    app.click_at(first, launch);
    app.wait_until(first, "plays", is_on);
    app.click(mark);
    app.wait_until(first, "has stopped", is_off);
    app.right_click({"Grid", "slot:MIDI 1, 3"});
    app.pick({"Stop mark"});
    app.wait_gone(mark);
    app.click_at(first, launch);
    app.wait_until(first, "plays", is_on);
    app.click_at({"Grid", "scene:3"}, launch);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(app.part(first).on);
    app.right_click({"Grid", "slot:MIDI 1, 3"});
    app.pick({"Stop mark"});
    app.wait_for(mark);

    // What plays is captured below the selected Scene, and one undo takes that away.
    app.right_click({"Grid", "scene:3"});
    app.pick({"Capture playing clips"});
    app.wait_value({"Grid", "slot:MIDI 1, 4"}, "MIDI clip");
    CHECK(app.part(first).on);
    app.press("ctrl+z");
    app.wait_value({"Grid", "slot:MIDI 1, 4"}, "");

    // What waits is dropped from the Slot's menu, the Scene's, and for all.
    const auto waits = [](const Part& part) { return part.pending; };
    const auto waits_no_more = [](const Part& part) { return !part.pending; };
    // So slow that the next boundary, a minute and a half away, does not come first.
    app.set({"Transport", "slider:Tempo"}, "20");
    app.wait_value({"Transport", "slider:Tempo"}, "20.00 BPM");
    app.choose({"Transport", "Launch quantization"}, "8 bars");
    app.click_at(second, launch);
    app.wait_until(second, "waits", waits);
    app.right_click(second);
    app.pick({"Cancel launch"});
    app.wait_until(second, "waits no more", waits_no_more);
    app.click_at({"Grid", "scene:2"}, launch);
    app.wait_until({"Grid", "scene:2"}, "waits", waits);
    app.right_click({"Grid", "scene:2"});
    app.pick({"Cancel launch"});
    app.wait_until({"Grid", "scene:2"}, "waits no more", waits_no_more);
    app.click_at(second, launch);
    app.wait_until(second, "waits", waits);
    app.pick_from_menu({"Edit", "Launching", "Cancel Pending Launches"});
    app.wait_until(second, "waits no more", waits_no_more);
    CHECK(app.part(first).on);

    app.choose({"Transport", "Launch quantization"}, "None");
    app.press("ctrl+period");
    app.wait_until(first, "has stopped", is_off);
    CHECK(app.part({"Transport", "button:Play"}).on);
}

TEST_CASE("A Group is folded, and launches and stops the clips of its tracks",
          "[ui][GRP-5][GRP-6][sound]")
{
    AppWindow app{{.sound = true}};
    for (int n = 0; n < 2; ++n) {
        app.click({"Grid", "+ Track"});
        app.pick({"Add MIDI Track"});
    }
    wait_tracks(app, {"Audio 1", "MIDI 1", "MIDI 2"});
    app.choose({"Transport", "Launch quantization"}, "None");
    app.click({"Grid", "track:MIDI 1"});
    app.click({"Grid", "track:MIDI 2"}, "shift");
    app.press("ctrl+g");
    wait_tracks(app, {"Audio 1", "Group 1", "MIDI 1", "MIDI 2"});
    const Path group{"Grid", "slot:Group 1, 1"};
    const Path first{"Grid", "slot:MIDI 1, 1"};
    const Path second{"Grid", "slot:MIDI 2, 1"};
    const Point launch{10, 15};
    app.click(first);
    app.wait_value(group, "1 clip");
    app.click(second);
    app.wait_value(group, "2 clips");

    // Its left edge launches both, the rest of it only selects.
    app.click(group);
    app.wait_until(group, "is selected", [](const Part& part) { return part.selected; });
    CHECK(is_off(app.part(first)));
    app.click_at(group, launch);
    app.wait_until(first, "plays", is_on);
    app.wait_until(second, "plays", is_on);
    app.wait_until(group, "plays", is_on);
    app.click({"Grid", "Stop Group 1"});
    app.wait_until(first, "has stopped", is_off);
    app.wait_until(second, "has stopped", is_off);
    // Return and the menu do too, and an empty one stops them.
    app.press("return");
    app.wait_until(second, "plays", is_on);
    app.click_at({"Grid", "slot:Group 1, 2"}, launch);
    app.wait_until(group, "has stopped", is_off);
    app.right_click(group);
    app.pick({"Launch"});
    app.wait_until(second, "plays", is_on);

    // Folded, it is one column and one strip, and plays on.
    app.click({"Grid", "Fold Group 1"});
    wait_tracks(app, {"Audio 1", "Group 1"});
    app.wait_gone({"Mixer", "MIDI 1 volume"});
    CHECK(app.shows({"Mixer", "Group 1 volume"}));
    CHECK(is_on(app.part(group)));
    // It is moved as one, and the undo is of that, not of the folding.
    const Part audio = app.part({"Grid", "track:Audio 1"});
    const Part folded = app.part({"Grid", "track:Group 1"});
    app.drag({"Grid", "track:Audio 1"}, folded.x + folded.width - 10 - audio.centre().x, 0);
    wait_tracks(app, {"Group 1", "Audio 1"});
    app.press("ctrl+z");
    wait_tracks(app, {"Audio 1", "Group 1"});
    app.click({"Grid", "Unfold Group 1"});
    wait_tracks(app, {"Audio 1", "Group 1", "MIDI 1", "MIDI 2"});
    app.wait_for({"Mixer", "MIDI 2 volume"});

    // From its menu too. If a track in it was selected, the Group is instead.
    app.right_click({"Grid", "track:Group 1"});
    app.pick({"Fold Group"});
    wait_tracks(app, {"Audio 1", "Group 1"});
    app.right_click({"Grid", "track:Group 1"});
    app.pick({"Unfold Group"});
    wait_tracks(app, {"Audio 1", "Group 1", "MIDI 1", "MIDI 2"});
    app.click({"Grid", "track:MIDI 2"});
    app.click({"Grid", "Fold Group 1"});
    app.wait_until({"Grid", "track:Group 1"}, "is selected",
                   [](const Part& part) { return part.selected; });
}

TEST_CASE("The strip of all tracks says what they do, and goes to one with a click",
          "[ui][UI-71][UI-72][sound]")
{
    AppWindow app{{.sound = true}};
    app.click({"Grid", "+ Track"});
    app.pick({"Add Return"});
    app.wait_for({"Grid", "track:Return 1"});
    for (int n = 2; n <= 5; ++n) {
        app.click({"Grid", "+ Track"});
        app.pick({"Add Audio Track"});
        app.wait_for({"All tracks", "block:Audio " + std::to_string(n)});
    }
    const auto in_sight = [](const Part& part) { return part.selected; };
    const auto out_of_sight = [](const Part& part) { return !part.selected; };
    CHECK(app.part({"All tracks", "block:Audio 1"}).selected);

    // Forty of them: the five, seven more times.
    app.click({"Grid", "track:Audio 1"});
    app.click({"Grid", "track:Audio 5"}, "shift");
    for (std::size_t tracks = 10; tracks <= 40; tracks += 5) {
        app.press("ctrl+d");
        app.wait_until({"All tracks"}, "has them", [&](const Part& strip) {
            return strip.width > 0
                   && app.look().find({"All tracks", "block:"}).size() == tracks;
        });
    }
    // The last are in sight, and so are the Return and Main, as before.
    app.click({"All tracks", "block:Audio 5"});
    app.wait_until({"All tracks", "block:Audio 1"}, "is out of sight", out_of_sight);
    CHECK_FALSE(app.shows({"Grid", "track:Audio 1"}));
    CHECK(app.shows({"Grid", "track:Return 1"}));
    CHECK(app.shows({"Grid", "track:Main"}));
    CHECK(app.shows({"Mixer", "Return 1 volume"}));
    CHECK(app.shows({"Mixer", "Main volume"}));

    app.click({"All tracks", "block:Audio 1"});
    app.wait_until({"All tracks", "block:Audio 1"}, "is in sight", in_sight);
    app.wait_until({"Grid", "track:Audio 1"}, "is selected", in_sight);
    CHECK(app.shows({"Grid", "track:Return 1"}));
    CHECK(app.shows({"Grid", "track:Main"}));
    const Part strip = app.part({"All tracks"});
    app.drag({"All tracks", "block:Audio 1"}, strip.width - 30, 0);
    app.wait_until({"All tracks", "block:Audio 1"}, "is out of sight", out_of_sight);
    app.click({"All tracks", "block:Audio 1"});
    app.wait_until({"Grid", "track:Audio 1"}, "is selected", in_sight);

    // What it does.
    write_tone(app.home() / "tone.wav", 8.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 1");
    launch(app, {"Grid", "slot:Audio 1, 1"});
    app.wait_value({"All tracks", "block:Audio 1"}, "plays");
    app.click({"Mixer", "Audio 1 mute"});
    app.wait_value({"All tracks", "block:Audio 1"}, "plays, muted");
}

TEST_CASE("The Returns scroll beside Main where there are more than fit", "[ui][UI-71][SEND-1]")
{
    AppWindow app;
    app.resize_window("Untitled - Evenflow", {1280, 720});
    for (int n = 1; n <= 4; ++n) {
        app.click({"Grid", "+ Track"});
        app.pick({"Add Return"});
        // A new one is scrolled to.
        app.wait_for({"Grid", "track:Return " + std::to_string(n)});
        CHECK(app.shows({"Grid", "track:Main"}));
    }
    CHECK_FALSE(app.shows({"Grid", "track:Return 1"}));
    app.drag({"Grid", "scroll bar:Returns"}, -300, 0);
    app.wait_for({"Grid", "track:Return 1"});
    app.wait_for({"Mixer", "Return 1 volume"});
    CHECK_FALSE(app.shows({"Grid", "track:Return 4"}));
    CHECK(app.shows({"Grid", "track:Main"}));
    // Each strip stands under its name.
    const Part name = app.part({"Grid", "track:Return 1"});
    const Part level = app.part({"Mixer", "Return 1 volume"});
    CHECK(level.x >= name.x);
    CHECK(level.x + level.width <= name.x + name.width);
}

TEST_CASE("The next change is shown, with how the selected clip is launched",
          "[ui][UI-70][UI-73][UI-74][sound]")
{
    AppWindow app{{.sound = true}};
    add_midi_track(app);
    const Path first{"Grid", "slot:MIDI 1, 1"};
    const Path second{"Grid", "slot:MIDI 1, 2"};
    app.click(first);
    app.wait_value(first, "MIDI clip");
    app.click(second);
    app.wait_value(second, "MIDI clip");
    app.wait_for({"Next", "next change:Nothing waits"});

    // How it is launched, and what follows it.
    app.choose({"Next", "Launch mode"}, "Toggle");
    app.wait_value(second, "MIDI clip, Toggle");
    app.choose({"Next", "Launch quantization"}, "8 bars");
    app.click({"Next", "Next Action"});
    app.wait_value(second, "MIDI clip, Toggle, Next Action");
    app.click({"Next", "Next Action"});
    app.choose({"Next", "Launch mode"}, "Trigger");
    app.wait_value(second, "MIDI clip");

    // When it is due, on which track, and what comes.
    launch(app, first);
    app.wait_until(first, "plays", is_on);
    launch(app, second);
    const Path change{"Next", "next change:MIDI 1: MIDI clip"};
    app.wait_until(change, "says when", says_something);
    app.wait_until({"Grid", "starts in:MIDI 1, 2"}, "says when", says_something);
    CHECK(app.part({"All tracks", "block:MIDI 1"}).pending);
    app.click({"Next", "Cancel waiting"});
    app.wait_for({"Next", "next change:Nothing waits"});
    CHECK(app.part(first).on);

    app.choose({"Transport", "Launch quantization"}, "8 bars");
    app.click({"Next", "Stop all clips"});
    app.wait_for({"Next", "next change:MIDI 1: Stop"});
    app.wait_until({"Grid", "stops in:MIDI 1, 1"}, "says when", says_something);
    app.click({"Next", "Cancel waiting"});
    app.wait_gone({"Grid", "stops in:MIDI 1, 1"});
    app.choose({"Transport", "Launch quantization"}, "None");
    app.click({"Next", "Stop all clips"});
    app.wait_until(first, "has stopped", is_off);
}

TEST_CASE("The Grid scrolls", "[ui][GRID-1][UI-50]")
{
    AppWindow app;
    for (int n = 2; n <= 14; ++n) {
        app.click({"Grid", "+ Track"});
        app.pick({"Add Audio Track"});
        app.wait_for({"Grid", "track:Audio " + std::to_string(n)});
    }
    // The last one was scrolled to.
    CHECK_FALSE(app.shows({"Grid", "track:Audio 1"}));
    CHECK_FALSE(app.part({"All tracks", "block:Audio 1"}).selected);
    app.scroll({"Grid", "slot:Audio 13, 1"}, 30, "shift");
    app.wait_for({"Grid", "track:Audio 1"});
    CHECK_FALSE(app.shows({"Grid", "track:Audio 14"}));
    // The mixer's strips stay under their tracks.
    CHECK(app.shows({"Mixer", "Audio 1 volume"}));
    app.resize_window("Untitled - Evenflow", {1280, 720});
    app.wait_until({"Grid"}, "is low", [](const Part& part) { return part.height < 300; });
    for (int n = 9; n <= 14; ++n) {
        app.click({"Grid", "Add Scene"});
        app.wait_for({"Grid", "scene:" + std::to_string(n)});
    }
    app.scroll({"Grid", "slot:Audio 1, 12"}, 20);
    app.wait_for({"Grid", "scene:1"});
    app.scroll({"Grid", "slot:Audio 1, 1"}, -20);
    app.wait_gone({"Grid", "scene:1"});
    app.scroll({"Grid", "slot:Audio 1, 12"}, 20);
    app.wait_for({"Grid", "scene:1"});
    // And by its bar, whose thumb is at the top.
    app.drag_at({"Grid", "scroll bar:Scenes"}, {5, 10}, {5, 400});
    app.wait_gone({"Grid", "scene:1"});
}

TEST_CASE("The next and the previous Scene are selected from the keys and the menu",
          "[ui][MAP-9][UI-64]")
{
    AppWindow app;
    const auto selected = [&app](int scene) {
        app.wait_until({"Grid", "scene:" + std::to_string(scene)}, "is selected",
                       [](const Part& part) { return part.selected; });
    };
    app.click({"Grid", "scene:2"});
    selected(2);
    app.press("ctrl+page down");
    selected(3);
    app.pick_from_menu({"Edit", "Launching", "Previous Scene"});
    selected(2);
    app.pick_from_menu({"Edit", "Launching", "Next Scene"});
    selected(3);
    app.press("ctrl+page up");
    selected(2);
}

TEST_CASE("Pads launch the clips of a block of Slots, and an empty one stops its track",
          "[ui][GRID-80][GRID-40][TEST-26][sound]")
{
    namespace engine = evenflow::engine;
    AppWindow app{{.sound = true, .prepare = [](const AppWindow& window) {
        evenflow::app::MidiPortSettings ports;
        REQUIRE(ports.set_choice(evenflow::app::PortDirection::input, "MIDI In",
                                 {.track = true, .remote = true}));
        REQUIRE(evenflow::app::save_midi_port_settings(
            evenflow::app::midi_port_settings_file(window.settings()), ports));
        write_song(window.home() / "Song");
        engine::Project project = engine::open_project(window.home() / "Song");
        const auto bass = std::ranges::find(project.tracks(), "Bass", &engine::Track::name);
        REQUIRE(bass != project.tracks().end());
        // Bass and Keys, from the selected Scene.
        project.add_pad_mapping({.port = "MIDI In",
                                 .control = {.kind = engine::ControlKind::note, .number = 36},
                                 .last = 39,
                                 .track = bass->id,
                                 .across = 2,
                                 .down = 2});
        engine::save_project(project);
    }}};
    open_song(app);
    app.press("ctrl+t");
    app.click({"Grid", "scene:1"});
    const Path root{"Grid", "slot:Bass, 1"};
    const Path stabs{"Grid", "slot:Keys, 1"};
    app.start_beside(EVENFLOW_TEST_CONTROLLER,
                     {"Evenflow:MIDI In", "500ms", "144,36,100", "100ms", "128,36,0", "100ms",
                      "144,37,100", "100ms", "128,37,0", "5000ms", "144,38,100", "100ms",
                      "128,38,0"});
    app.wait_until(root, "plays", [](const Part& part) { return part.on; });
    app.wait_until(stabs, "plays", [](const Part& part) { return part.on; });
    // The Slot below it is empty.
    app.wait_until(root, "is stopped", [](const Part& part) { return !part.on; });
    CHECK(app.part(stabs).on);
}
