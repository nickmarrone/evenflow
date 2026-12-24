// SPDX-License-Identifier: AGPL-3.0-or-later

// The Timeline with the keys alone (UI-137, UI-138), and what it tells screen readers.

#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

namespace {

// With sound, since the position is the engine's.
AppWindow::Options with_song()
{
    return {.sound = true, .prepare = [](const AppWindow& app) { write_song(app.home() / "Song"); }};
}

const Path clips{"Timeline", "component:Clips"};
const Path time_selected{"Timeline", "time selection:Time selection"};
const Path position{"Transport", "Position"};
const Path loop{"Timeline", "loop:Loop range"};

Path clip(const std::string& name)
{
    return {"Timeline", "clip:" + name};
}

bool is_selected(const Part& part)
{
    return part.selected;
}

void wait_told(const AppWindow& app, const std::string& what)
{
    app.wait_until(clips, "says " + what, [&what](const Part& part) {
        return part.value.find(what) != std::string::npos;
    });
}

} // namespace

TEST_CASE("The keys go to the ends of the Timeline, set its loop range and record",
          "[ui][UI-137][UI-139][TEST-16]")
{
    AppWindow app(with_song());
    open_song(app);
    app.press("end");
    app.wait_value(position, "17.1.1");
    app.press("home");
    app.wait_value(position, "1.1.1");

    app.click(clip("Stabs"));
    app.click(clip("Wash"), "ctrl");
    app.wait_until(clip("Wash"), "is selected", is_selected);
    app.press("ctrl+alt+l");
    app.wait_value(loop, "5.1.1 to 17.1.1");
    const Path loops{"Timeline", "button:Loop"};
    REQUIRE_FALSE(app.part(loops).on);
    app.press("ctrl+shift+l");
    app.wait_until(loops, "is on", [](const Part& part) { return part.on; });
    app.press("ctrl+shift+l");
    app.wait_until(loops, "is off", [](const Part& part) { return !part.on; });

    const Path record{"Transport", "button:Record"};
    app.press("ctrl+r");
    app.wait_until(record, "waits", [](const Part& part) { return part.tip.starts_with("Waits"); });
    app.press("ctrl+r");
    app.wait_until(record, "is off", [](const Part& part) { return !part.tip.starts_with("Waits"); });

    // The menu has them too.
    app.pick_from_menu({"Edit", "Timeline", "Go to End"});
    app.wait_value(position, "17.1.1");
}

TEST_CASE("The keys bring tracks back to the Timeline, the selected ones or all",
          "[ui][UI-137][UI-139][GRID-63][TEST-16]")
{
    AppWindow app(with_song());
    open_song(app);
    app.press("ctrl+t");
    const Path bass{"Grid", "button:Back to Timeline: Bass"};
    const Path keys{"Grid", "button:Back to Timeline: Keys"};
    launch(app, {"Grid", "scene:1"});
    app.wait_for(bass);
    app.wait_for(keys);
    app.click({"Transport", "button:Stop"}); // so that it happens at once
    app.click({"Grid", "track:Bass"});
    app.press("ctrl+b");
    app.wait_gone(bass);
    CHECK(app.shows(keys));
    app.press("ctrl+shift+b");
    app.wait_gone(keys);
}

TEST_CASE("The arrows go from clip to clip, and say which it is", "[ui][UI-138][UI-65][TEST-16]")
{
    AppWindow app(with_song());
    open_song(app);
    app.click(clip("Stabs"));
    wait_told(app, "clip Stabs: notes, at 5.1.1");
    wait_told(app, "on Keys, 1 bar long");
    app.press("escape"); // the arrows would move it
    app.press("right");
    wait_told(app, "clip Chords: notes, off, at 9.1.1");
    app.press("down");
    wait_told(app, "clip Wash");
    wait_told(app, "on Pad");
    app.press("up");
    wait_told(app, "clip Chords");
    app.press("left");
    wait_told(app, "clip Stabs");
    app.press("return"); // selects it
    app.wait_until(clip("Stabs"), "is selected", is_selected);
    app.press("right"); // now it moves
    app.wait_value(clip("Stabs"), "notes, at 6.1.1");
}

TEST_CASE("Shift with the arrows selects time, and Return makes a clip of it",
          "[ui][UI-138][UI-139][TED-1][TEST-16]")
{
    AppWindow app(with_song());
    open_song(app);
    app.click(clip("Stabs"));
    app.press("home");
    app.press("escape");
    app.press("shift+right");
    app.wait_value(time_selected, "1.1.1 to 2.1.1");
    app.press("shift+right");
    app.wait_value(time_selected, "1.1.1 to 3.1.1");
    wait_told(app, "Time selection, Keys: 1.1.1 to 3.1.1");
    app.press("shift+left");
    app.wait_value(time_selected, "1.1.1 to 2.1.1");
    app.press("shift+down");
    wait_told(app, "Time selection, Keys, Pad: 1.1.1 to 2.1.1");
    app.press("shift+up");
    wait_told(app, "Time selection, Keys: 1.1.1 to 2.1.1");
    app.press("return");
    app.wait_gone(time_selected);
    wait_told(app, "at 1.1.1");
    wait_told(app, "on Keys, 1 bar long");
    app.pick_from_menu({"Edit", "Undo Add Clip"});
}

TEST_CASE("A clip is made, moved, split and automated without the mouse",
          "[ui][UI-137][UI-138][UI-139][TEST-16]")
{
    AppWindow app(with_song());
    open_song(app);
    const Path heads{"Timeline", "component:Tracks"};
    app.click(clip("Stabs")); // into the Timeline, whose controls Tab goes round
    app.press("escape");
    app.tab_to(heads);
    app.press("up"); // to the one selected
    app.press("up");
    app.wait_until(heads, "is at Bass", [](const Part& part) {
        return part.value.find("track Bass") != std::string::npos;
    });
    app.press("down");
    app.wait_until(heads, "is at Keys", [](const Part& part) {
        return part.value.find("track Keys") != std::string::npos;
    });
    app.press("return");
    app.wait_until({"Timeline", "track:Keys"}, "is selected", is_selected);

    app.tab_to(clips);
    app.press("shift+right");
    app.press("shift+right");
    app.wait_value(time_selected, "1.1.1 to 3.1.1");
    app.press("return");
    app.wait_gone(time_selected);
    wait_told(app, "at 1.1.1");
    app.press("right");
    wait_told(app, "at 2.1.1");
    wait_told(app, "2 bars long");

    const Path ruler{"Timeline", "component:Ruler"};
    app.tab_to(ruler);
    app.press("right");
    app.wait_value(position, "2.1.1"); // the next key goes on from where the engine is
    app.press("right");
    app.wait_value(position, "3.1.1");
    app.tab_to(clips);
    app.press("ctrl+k");
    wait_told(app, "at 2.1.1");
    wait_told(app, "1 bar long");

    app.press("ctrl+shift+a");
    app.tab_to({"Timeline", "Add lane: Keys"});
    app.press("return");
    app.press("down");
    app.press("return"); // the first of the list
    app.wait_for({"Timeline", "lane:Volume"});
    app.tab_to({"Timeline", "Points: Volume"});
    app.press("ctrl+return");
    app.wait_until({"Timeline", "lane:Volume"}, "has automation", [](const Part& part) {
        return part.value.find("No automation yet") == std::string::npos;
    });
}
