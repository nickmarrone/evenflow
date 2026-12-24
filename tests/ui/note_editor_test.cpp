// SPDX-License-Identifier: AGPL-3.0-or-later

// The note editor, worked with the mouse and the keyboard (MID-20 to MID-29).

#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

using namespace evenflow::test::ui;

namespace {

Path in_editor(const std::string& part)
{
    return {"component:Clip", "component:Notes", part};
}

const Path notes = in_editor("notes:Notes");

// A MIDI Track with a clip of one bar, shown in the note editor. The bar fills
// the width, and the grid that follows the zoom is of sixteenths.
void make_clip(AppWindow& app)
{
    add_midi_track(app);
    app.double_click({"Grid", "slot:MIDI 1, 1"});
    app.wait_for(notes);
}

// Gives the notes the whole window, for keys further from C4 than the few that show.
void fill_window(AppWindow& app)
{
    app.click({"Fill the window"});
    app.wait_until(notes, "is taller", [](const Part& part) { return part.height > 300; });
}

// Where a note of `key` at `beat` (from 0) is in the note area.
Point at(const AppWindow& app, const std::string& key, double beat)
{
    const Part area = app.part(notes);
    const Part row = app.part(in_editor("key:" + key));
    return {static_cast<int>(beat * area.width / 4), row.centre().y - area.y};
}

// The notes in sight as "C4 at 1.00: 100 for 0.25", sorted.
std::vector<std::string> all_notes(const AppWindow& app)
{
    std::vector<std::string> found;
    const Look now = app.look();
    for (const Part& part : now.parts()) {
        if (part.role == "note") {
            found.push_back(part.name + ": " + part.value + (part.selected ? " *" : ""));
        }
    }
    std::ranges::sort(found);
    return found;
}

// Waits for just these notes; a star marks a selected one.
void wait_notes(const AppWindow& app, std::vector<std::string> wanted)
{
    std::ranges::sort(wanted);
    std::string text;
    for (const std::string& note : wanted) {
        text += "\n  " + note;
    }
    app.wait_until("the notes are" + text, [&] { return all_notes(app) == wanted; });
}

void add_note(AppWindow& app, const std::string& key, double beat)
{
    app.double_click_at(notes, at(app, key, beat));
    app.wait_until("there is a note on " + key, [&] {
        return std::ranges::any_of(all_notes(app), [&](const std::string& note) {
            return note.starts_with(key + " at ");
        });
    });
}

// Drags from one place in the note area to another.
void drag(AppWindow& app, Point from, Point to, const std::string& held = {})
{
    app.drag_at(notes, from, to, held);
}

} // namespace

TEST_CASE("Notes are added and deleted in the note editor", "[ui][MID-20][MID-21][MID-29]")
{
    AppWindow app;
    make_clip(app);
    app.wait_for(in_editor("time:1.3"));
    app.wait_for(in_editor("lane:Velocities"));

    // One grid step long, from the line before the pointer.
    add_note(app, "C4", 1.1);
    wait_notes(app, {"C4 at 1.00: 100 for 0.25"});
    add_note(app, "E4", 2.6);
    wait_notes(app, {"C4 at 1.00: 100 for 0.25", "E4 at 2.50: 100 for 0.25"});
    app.double_click_at(notes, at(app, "C4", 1.1));
    wait_notes(app, {"E4 at 2.50: 100 for 0.25"});
    app.press("ctrl+z");
    wait_notes(app, {"C4 at 1.00: 100 for 0.25", "E4 at 2.50: 100 for 0.25"});
    app.press("ctrl+shift+z");
    wait_notes(app, {"E4 at 2.50: 100 for 0.25"});
}

TEST_CASE("Notes are selected by clicks, a rectangle and the keys", "[ui][MID-22][UI-20][UI-85]")
{
    AppWindow app;
    make_clip(app);
    fill_window(app);
    add_note(app, "C4", 0.1);
    add_note(app, "D4", 1.1);
    add_note(app, "E4", 2.1);
    app.press("escape");
    const std::string c = "C4 at 0.00: 100 for 0.25";
    const std::string d = "D4 at 1.00: 100 for 0.25";
    const std::string e = "E4 at 2.00: 100 for 0.25";
    wait_notes(app, {c, d, e});

    app.click_at(notes, at(app, "C4", 0.1));
    wait_notes(app, {c + " *", d, e});
    app.click_at(notes, at(app, "E4", 2.1), "shift");
    wait_notes(app, {c + " *", d, e + " *"});
    app.wait_value({"component:Notes", "Notes chosen"}, "2 notes chosen: C4 and E4");
    app.click_at(notes, at(app, "C4", 0.1), "shift");
    wait_notes(app, {c, d, e + " *"});
    app.click_at(notes, at(app, "D4", 1.1));
    wait_notes(app, {c, d + " *", e});

    // Around the first two.
    drag(app, at(app, "F4", 1.6), at(app, "B3", 0.02));
    wait_notes(app, {c + " *", d + " *", e});
    app.press("ctrl+a");
    wait_notes(app, {c + " *", d + " *", e + " *"});
    app.press("escape");
    wait_notes(app, {c, d, e});

    // Delete takes the notes, not the clip.
    app.click_at(notes, at(app, "D4", 1.1));
    app.press("delete");
    wait_notes(app, {c, e});
    app.press("ctrl+a");
    app.press("backspace");
    wait_notes(app, {});
    app.press("delete");
    app.click({"Fill the window"}); // the Grid is back
    app.wait_for({"Grid", "slot:MIDI 1, 1"});
    CHECK(app.value({"Grid", "slot:MIDI 1, 1"}) == "MIDI clip");
}

TEST_CASE("Notes are moved and copied", "[ui][MID-23][MID-25][MID-26]")
{
    AppWindow app;
    make_clip(app);
    fill_window(app);
    add_note(app, "C4", 0.1);
    app.click_at(notes, at(app, "C4", 0.1));

    drag(app, at(app, "C4", 0.1), at(app, "E4", 1.1));
    wait_notes(app, {"E4 at 1.00: 100 for 0.25 *"});
    drag(app, at(app, "E4", 1.1), at(app, "D4", 2.1), "ctrl");
    wait_notes(app, {"D4 at 2.00: 100 for 0.25 *", "E4 at 1.00: 100 for 0.25"});
    // Onto the other: that one goes.
    drag(app, at(app, "D4", 2.1), at(app, "E4", 1.1));
    wait_notes(app, {"E4 at 1.00: 100 for 0.25 *"});

    app.press("right");
    wait_notes(app, {"E4 at 1.25: 100 for 0.25 *"});
    app.press("left");
    app.press("left");
    wait_notes(app, {"E4 at 0.75: 100 for 0.25 *"});
    app.press("up");
    wait_notes(app, {"F4 at 0.75: 100 for 0.25 *"});
    app.press("down");
    app.press("down");
    wait_notes(app, {"D#4 at 0.75: 100 for 0.25 *"});
    app.press("shift+down");
    app.press("shift+up");
    app.press("down");
    wait_notes(app, {"D4 at 0.75: 100 for 0.25 *"});
    app.press("ctrl+z");
    wait_notes(app, {"D#4 at 0.75: 100 for 0.25"});
}

TEST_CASE("Snapping is ignored for one drag, or switched off", "[ui][MID-26]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 0.1);
    app.click_at(notes, at(app, "C4", 0.1));

    const Point from = at(app, "C4", 0.1);
    const int beat = at(app, "C4", 1.1).x - from.x;
    drag(app, from, {from.x + beat / 3, from.y});
    wait_notes(app, {"C4 at 0.25: 100 for 0.25 *"});
    drag(app, {from.x + beat / 4, from.y}, {from.x + beat / 4 + beat / 3, from.y}, "alt");
    wait_notes(app, {"C4 at 0.58: 100 for 0.25 *"});
    // Snapped, it keeps its distance from the grid.
    app.press("right");
    wait_notes(app, {"C4 at 0.83: 100 for 0.25 *"});

    app.click(in_editor("toggle:Snap"));
    wait_off(app, in_editor("toggle:Snap"));
    const Point now = at(app, "C4", 0.93);
    drag(app, now, {now.x + beat / 10, now.y});
    wait_notes(app, {"C4 at 0.93: 100 for 0.25 *"});
}

TEST_CASE("A note's edges are dragged", "[ui][MID-24][MID-25]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 1.1);

    drag(app, at(app, "C4", 1.24), at(app, "C4", 1.99)); // its end
    wait_notes(app, {"C4 at 1.00: 100 for 1.00 *"});
    drag(app, at(app, "C4", 1.01), at(app, "C4", 1.51)); // its start
    wait_notes(app, {"C4 at 1.50: 100 for 0.50 *"});

    // Into the end of another, which is cut short.
    add_note(app, "C4", 3.1);
    wait_notes(app, {"C4 at 1.50: 100 for 0.50", "C4 at 3.00: 100 for 0.25"});
    drag(app, at(app, "C4", 3.01), at(app, "C4", 1.76));
    wait_notes(app, {"C4 at 1.50: 100 for 0.25", "C4 at 1.75: 100 for 1.50 *"});
}

TEST_CASE("Velocities are dragged, typed and changed together", "[ui][MID-20][MID-27]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 0.1);
    add_note(app, "D4", 1.1);
    const Path c = in_editor("note:C4 at 0.00");
    const Path d = in_editor("note:D4 at 1.00");
    const Path velocity = in_editor("Velocity"); // an "editor:" only while it is on
    app.press("escape");
    CHECK_FALSE(app.part(velocity).enabled);

    // From 100 down by about 30, however high the lane is.
    const int height = app.part(in_editor("lane:Velocities")).height;
    app.drag(in_editor("velocity:C4 at 0.00"), 0, height * 30 / 127);
    app.wait_until(c, "is softer", [](const Part& part) {
        return part.value.starts_with("7") || part.value.starts_with("6");
    });
    CHECK(app.value(d) == "100 for 0.25");

    app.click_at(notes, at(app, "C4", 0.1));
    app.enter(velocity, "64");
    app.wait_value(c, "64 for 0.25");
    app.wait_value(velocity, "64");
    app.enter(velocity, "200");
    app.wait_value({"component:Clip", "text:Message"}, "Velocity is a number from 1 to 127.");
    CHECK(app.value(c) == "64 for 0.25");

    // Both, by the same amount.
    app.click_at(notes, at(app, "D4", 1.1), "shift");
    app.wait_until(velocity, "is empty for two that differ",
                   [](const Part& part) { return part.value.empty(); });
    const Point from = at(app, "D4", 1.1);
    app.drag_at(notes, from, {from.x, from.y + 30}, "shift+alt");
    app.wait_until("both are softer", [&] {
        return app.value(c) != "64 for 0.25" && app.value(d) != "100 for 0.25";
    });
    const int soft = std::stoi(app.value(c));
    const int loud = std::stoi(app.value(d));
    CHECK(loud - soft == 36);
    CHECK(loud < 100);
    app.enter(velocity, "90");
    app.wait_value(c, "90 for 0.25");
    app.wait_value(d, "90 for 0.25");
    app.press("escape");
    app.press("ctrl+z");
    app.wait_value(c, std::to_string(soft) + " for 0.25");
}

TEST_CASE("The grid step is chosen, or follows the zoom", "[ui][MID-20][MID-26]")
{
    AppWindow app;
    make_clip(app);
    const Path step = in_editor("button:Grid step");
    CHECK(app.value(step) == "Follow zoom");
    const auto choose = [&](const std::string& item) {
        app.click(step);
        app.pick({item});
        app.wait_value(step, item);
    };
    choose("1/8T");
    add_note(app, "C4", 1.4);
    wait_notes(app, {"C4 at 1.33: 100 for 0.33"});
    choose("1/1");
    add_note(app, "D4", 1.4);
    wait_notes(app, {"C4 at 1.33: 100 for 0.33", "D4 at 0.00: 100 for 4.00"});
    choose("Follow zoom");

    // Closer, around the pointer; the step gets shorter with it.
    const int before = app.part(in_editor("note:C4 at 1.33")).width;
    app.scroll(notes, 3, "ctrl");
    app.wait_until("the notes are wider", [&] {
        const Look now = app.look();
        const std::vector<Part> note = now.find(in_editor("note:C4 at 1.33"));
        return note.empty() || note.front().width > before * 3 / 2;
    });
    app.scroll(notes, -20, "ctrl");
    app.wait_until(in_editor("note:C4 at 1.33"), "is as wide as at first",
                   [&](const Part& note) { return note.width == before; });

    // Up and down the pitches, and along the time once there is more than fits.
    app.scroll(notes, 4);
    app.wait_gone(in_editor("key:C4"));
    app.scroll(notes, -4);
    app.wait_for(in_editor("key:C4"));
    app.scroll(notes, 12, "ctrl");
    app.wait_gone(in_editor("time:1.2"));
    app.scroll(notes, 40, "shift");
    app.wait_for(in_editor("time:1"));
    app.scroll(notes, -80, "shift");
    app.wait_gone(in_editor("time:1"));
}

TEST_CASE("Notes are heard as they are worked on, once preview is on", "[ui][MID-28][serial]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    make_clip(app);
    app.click({"Grid", "track:MIDI 1"});
    choose_instrument(app, test_instrument + " (CLAP)");
    app.wait_value({"Chain", "component:Instrument", "Caption"},
                   test_instrument);
    app.click({"Grid", "slot:MIDI 1, 1"});
    app.wait_for(notes);

    const Path level{"Mixer", "MIDI 1 level", "meter:Peak"};
    add_note(app, "C4", 1.1);
    app.click_at(notes, at(app, "C4", 1.1));
    CHECK(app.value(level) == "silent");

    app.click(in_editor("toggle:Preview"));
    wait_on(app, in_editor("toggle:Preview"));
    app.click_at(notes, at(app, "C4", 1.1));
    app.wait_until(level, "shows the note",
                   [](const Part& part) { return part.value != "silent"; });

    // Folded, the Instrument's card shows its level (UI-81).
    app.click({"Lower area", "Show the chain"});
    app.click({"Chain", "Instrument head", "Fold " + test_instrument});
    app.wait_until({"Chain", "component:Instrument", "meter:Level"}, "shows the note",
                   [](const Part& part) { return part.value != "silent"; });
}

TEST_CASE("A clip's curve is under its notes, and stays there as they are zoomed",
          "[ui][UI-129][CLA-3]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 1.1);
    const Path note = in_editor("note:C4 at 1.00");
    app.wait_for(note);
    app.click({"component:Clip", "Curve below the notes"});
    app.click({"component:Clip", "+ Clip Automation"});
    app.pick({"Pan"});
    const Path curve{"component:Clip", "Points: Pan"};
    app.wait_for(curve);
    const auto over = [&] {
        return app.part(note).x - app.part(curve).x;
    };
    app.double_click_at(curve, {over(), 10});
    const Path point{"component:Clip", "Points: Pan", "point:1.2"};
    app.wait_for(point);
    const auto together = [&] {
        const Look now = app.look();
        const auto notes_there = now.find(note);
        const auto points_there = now.find(point);
        return !notes_there.empty() && !points_there.empty()
               && std::abs(notes_there[0].x - points_there[0].centre().x) <= 1;
    };
    app.wait_until("the point is under the note", together);
    const int before = over();
    app.scroll(notes, 1, "ctrl");
    app.wait_until(note, "is elsewhere", [&](const Part&) { return over() != before; });
    app.wait_until("the point is still under the note", together);
}

TEST_CASE("The velocities, a controller or a curve show below the notes", "[ui][UI-150][MID-43]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 1.1);
    app.wait_for(in_editor("lane:Velocities"));
    app.click({"component:Clip", "Controller below the notes"});
    app.wait_gone(in_editor("lane:Velocities"));
    const Path which{"component:Clip", "choice:Which controller"};
    app.wait_value(which, "Pitch bend");
    const Path bend{"component:Clip", "Points: Pitch bend"};
    app.wait_for(bend);
    const Part area = app.part(bend);
    app.double_click_at(bend, {app.part(in_editor("note:C4 at 1.00")).x - area.x, 6});
    app.wait_for({"component:Clip", "Points: Pitch bend", "point:1.2"});
    const auto folder = std::filesystem::path(EVENFLOW_UI_FAILURES).parent_path() / "ui-pictures";
    std::filesystem::create_directories(folder);
    app.save_picture(folder / "controller-below-the-notes.png");
    app.choose(which, "CC 1: Modulation wheel (not drawn yet)");
    app.wait_for({"component:Clip", "Points: CC 1: Modulation wheel"});
    app.choose(which, "Pitch bend");
    app.wait_for({"component:Clip", "Points: Pitch bend", "point:1.2"});
    app.press("ctrl+z");
    app.wait_gone({"component:Clip", "Points: Pitch bend", "point:1.2"});

    app.click({"component:Clip", "Curve below the notes"});
    app.wait_for({"component:Clip", "+ Clip Automation"});
    app.wait_gone(bend);
    app.click({"component:Clip", "Velocities below the notes"});
    app.wait_for(in_editor("lane:Velocities"));
    app.wait_gone({"component:Clip", "+ Clip Automation"});
}
