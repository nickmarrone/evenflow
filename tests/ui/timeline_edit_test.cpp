// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Edits of the Timeline in the window (TED-1 to TED-7, TED-15).

#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

namespace {

// The song starts at a zoom where a bar is 24 points wide.
constexpr int a_bar = 24;

AppWindow::Options with_song(bool sound = false)
{
    return {.sound = sound, .prepare = [](const AppWindow& app) { write_song(app.home() / "Song"); }};
}

Path clip(const std::string& name)
{
    return {"Timeline", "clip:" + name};
}

const Path time_selected{"Timeline", "time selection:Time selection"};

bool is_selected(const Part& part)
{
    return part.selected;
}

} // namespace

TEST_CASE("Clips are dragged, copied, trimmed and slid, and Esc leaves all as it was",
          "[ui][TED-2][TED-3][TED-4][TED-5][TED-6]")
{
    AppWindow app(with_song());
    open_song(app);
    const Path wash = clip("Wash"); // on Pad, bars 9 to 17
    REQUIRE(app.value(wash) == "notes, at 9.1.1");
    app.drag_at(wash, {60, 10}, {60 + a_bar + 3, 10});
    app.wait_value(wash, "notes, at 10.1.1");
    app.wait_until(wash, "is selected", is_selected);
    app.press("ctrl+z");
    app.wait_value(wash, "notes, at 9.1.1");

    // While it is held only what would be is shown.
    app.drag_to(wash, clip("Stabs"), {}, [&] {
        app.wait_for({"Timeline", "landing:Keys"});
        CHECK(app.value(clip("Chords")) == "notes, off, at 9.1.1");
        app.press("escape");
        app.wait_gone({"Timeline", "landing:Keys"});
    });
    CHECK(app.value(wash) == "notes, at 9.1.1");
    CHECK(app.value(clip("Stabs")) == "notes, at 5.1.1");

    // Alt: not to the lines.
    app.drag_at(wash, {60, 10}, {60 + a_bar / 2, 10}, "alt");
    app.wait_value(wash, "notes, at 9.3.1");
    app.press("ctrl+z");

    // Its end, and as it loops, past the end of its notes; and its start.
    const int wide = app.part(wash).width;
    app.drag_at(wash, {wide - 2, 10}, {wide - 2 - 2 * a_bar, 10});
    app.wait_until(wash, "is two bars shorter",
                   [&](const Part& part) { return part.width == wide - 2 * a_bar; });
    app.drag_at(wash, {wide - 2 * a_bar - 2, 10}, {wide - 2 + a_bar, 10});
    app.wait_until(wash, "is a bar longer than its notes",
                   [&](const Part& part) { return part.width == wide + a_bar; });
    app.drag_at(wash, {2, 10}, {2 + a_bar, 10});
    app.wait_value(wash, "notes, at 10.1.1");

    // With Shift the clip stays where it is.
    app.drag_at(wash, {60, 10}, {60 + a_bar, 10}, "shift");
    CHECK(app.value(wash) == "notes, at 10.1.1");
    app.pick_from_menu({"Edit", "Undo Slide Clip"});

    // A copy onto the start of the first: that gives way.
    app.press("ctrl+z");
    app.wait_value(wash, "notes, at 9.1.1");
    app.drag_at(wash, {60, 10}, {60 - 4 * a_bar, 10}, "ctrl");
    app.wait_until("the copy and what is left of the first are there", [&] {
        const std::string all = app.look().text({"Timeline"});
        return all.find("at 5.1.1") != std::string::npos
               && all.find("at 14.1.1") != std::string::npos; // it is a bar longer still
    });
    app.pick_from_menu({"Edit", "Undo Copy Clip"});
    app.wait_value(wash, "notes, at 9.1.1");
}

TEST_CASE("Clips and time are selected with the mouse, and clips moved with the keys",
          "[ui][TED-1][TED-2][TED-3]")
{
    AppWindow app(with_song());
    open_song(app);
    app.click(clip("Stabs"));
    app.wait_until(clip("Stabs"), "is selected", is_selected);
    app.click(clip("Wash"), "ctrl");
    app.wait_until(clip("Wash"), "is selected too", is_selected);
    CHECK(app.part(clip("Stabs")).selected);
    app.press("escape");
    app.wait_until(clip("Wash"), "is not", [](const Part& part) { return !part.selected; });
    app.click(clip("Stabs"));
    app.click(clip("Wash"), "shift");
    app.wait_until(clip("Chords"), "is selected, being between", is_selected);

    // A rectangle, from an empty place in the upper part of a row.
    const Path clips{"Timeline", "component:Clips"};
    const Part all = app.part(clips);
    const Part stabs = app.part(clip("Stabs"));
    const Part wash = app.part(clip("Wash"));
    const int left = stabs.x - all.x - 10;
    app.drag_at(clips, {left, stabs.y - all.y + 6}, {wash.x - all.x + 10, wash.y - all.y + 20});
    app.wait_until(clip("Wash"), "is selected", is_selected);
    CHECK(app.part(clip("Stabs")).selected);
    CHECK_FALSE(app.part(clip("Root")).selected);

    // In the lower part time is selected, and no clip.
    app.drag_at(clips, {left, stabs.y - all.y + 38},
                {left + 5 * a_bar, wash.y - all.y + 38});
    app.wait_value(time_selected, "5.1.1 to 10.1.1");
    CHECK_FALSE(app.part(clip("Stabs")).selected);
    app.press("delete");
    app.wait_gone(clip("Stabs"));
    app.wait_value(clip("Wash"), "notes, at 10.1.1");
    app.press("ctrl+z");
    app.wait_for(clip("Stabs"));
    app.press("escape");
    app.wait_gone(time_selected);

    // The keys: by a bar, which are the lines in sight, or by what is chosen.
    app.click(clip("Stabs"));
    app.press("right");
    app.wait_value(clip("Stabs"), "notes, at 6.1.1");
    app.choose({"Timeline", "choice:Snap"}, "1/4");
    app.click(clip("Stabs"));
    app.press("left");
    app.wait_value(clip("Stabs"), "notes, at 5.4.1");
    app.press("down");
    app.wait_until(clip("Stabs"), "is on Pad", [&](const Part& part) { return part.y == wash.y; });
    const int width = app.part(clip("Stabs")).width;
    app.press("shift+left");
    app.wait_until(clip("Stabs"), "ends a beat earlier",
                   [&](const Part& part) { return part.width == width - a_bar / 4; });
    app.press("shift+alt+right");
    app.wait_value(clip("Stabs"), "notes, at 6.1.1");
    app.press("alt+right");
    app.pick_from_menu({"Edit", "Undo Slide Clip"});
}

TEST_CASE("Clips are cut, copied, pasted, duplicated, split and deleted", "[ui][TED-7][TED-15]")
{
    AppWindow app(with_song(true)); // the position moves only with sound
    open_song(app);
    const Path ruler{"Timeline", "component:Ruler", "ruler:Position"};
    const auto go_to_bar = [&](int bar) {
        const Part mark = app.part({"Timeline", "mark:" + std::to_string(bar)});
        const Part whole = app.part(ruler);
        app.click_at(ruler, {mark.x - whole.x, whole.height / 2});
        app.wait_value({"Transport", "Position"}, std::to_string(bar) + ".1.1");
    };
    app.click(clip("Stabs"));
    app.press("ctrl+x");
    app.wait_gone(clip("Stabs"));
    // With nothing selected Delete does not take the track.
    app.press("delete");
    app.wait_for({"Timeline", "track:Keys"});
    go_to_bar(13);
    app.press("ctrl+v");
    app.wait_value(clip("Stabs"), "notes, at 13.1.1");
    app.click({"Timeline", "track:Keys"});
    app.click(clip("Stabs"));
    app.press("ctrl+c");
    app.press("ctrl+t");
    app.wait_for({"Grid", "slot:Keys, 1"});
    app.pick_from_menu({"Edit", "Paste Clip"});
    app.wait_until("it says where they can be pasted", [&] {
        return app.look().text().find("Show the Timeline to paste its clips.") != std::string::npos;
    });
    app.press("ctrl+t");
    app.wait_for(clip("Stabs"));

    app.click(clip("Wash"));
    app.press("ctrl+e");
    app.wait_until("there are two halves", [&] {
        const auto halves = app.look().find(clip("Wash"));
        return halves.size() == 2 && halves[0].width == 4 * a_bar - 1
               && halves[1].width == halves[0].width;
    });
    app.pick_from_menu({"Edit", "Undo Split Clip"});
    app.click(clip("Chords"));
    app.press("ctrl+d");
    // Over what was pasted at bar 13.
    app.wait_gone(clip("Stabs"));
    app.pick_from_menu({"Edit", "Undo Duplicate Clip"});
    app.click(clip("Chords"));
    app.pick_from_menu({"Edit", "Delete"});
    app.wait_gone(clip("Chords"));
}

TEST_CASE("Clips are cropped, and time inserted and removed, from the Edit menu",
          "[ui][TED-8][TED-16]")
{
    AppWindow app(with_song());
    open_song(app);
    const Path clips{"Timeline", "component:Clips"};
    const Part all = app.part(clips);
    const Part wash = app.part(clip("Wash")); // bars 9 to 17
    const auto select_bars = [&](int from, int count) {
        const int x = wash.x - all.x + (from - 9) * a_bar + 2;
        const int y = wash.y - all.y + 38;
        app.drag_at(clips, {x, y}, {x + count * a_bar, y});
        app.wait_for(time_selected);
    };
    select_bars(11, 2);
    app.press("ctrl+shift+x");
    app.wait_value(clip("Wash"), "notes, at 11.1.1");
    CHECK(app.part(clip("Wash")).width == 2 * a_bar - 1);
    app.pick_from_menu({"Edit", "Undo Crop"});
    app.wait_value(clip("Wash"), "notes, at 9.1.1");

    // Before all of it, on every track.
    select_bars(8, 1);
    app.press("ctrl+i");
    app.wait_value(clip("Wash"), "notes, at 10.1.1");
    app.wait_value(clip("Chords"), "notes, off, at 10.1.1");
    app.pick_from_menu({"Edit", "Remove Time"});
    app.wait_value(clip("Wash"), "notes, at 9.1.1");
    app.wait_value(clip("Chords"), "notes, off, at 9.1.1");
}
