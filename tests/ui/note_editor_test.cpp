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

TEST_CASE("The start, the end and the loop are dragged over the notes", "[ui][UI-172][MID-10]")
{
    AppWindow app;
    make_clip(app);
    const int beat = app.part(notes).width / 4;
    const auto value = [](const std::string& field) {
        return Path{"component:Clip", "editor:" + field};
    };
    app.drag(in_editor("handle:Start handle"), beat, 0);
    app.wait_value(value("Start"), "1.2");
    app.drag(in_editor("handle:End handle"), -beat, 0);
    app.wait_value(value("End"), "1.4");
    app.drag(in_editor("handle:Loop end handle"), -beat, 0);
    app.wait_value(value("Loop length"), "1 beat");
    app.drag(in_editor("handle:Loop handle"), beat, 0);
    app.wait_value(value("Loop start"), "1.3");
    app.keep_picture("notes-handles");
    app.press("ctrl+z");
    app.wait_value(value("Loop start"), "1.2");
    app.drag(in_editor("handle:Loop start handle"), beat / 2, 0);
    app.wait_value(value("Loop start"), "1.2.40320");
}

TEST_CASE("Notes are duplicated, cut and pasted, also into another clip", "[ui][NOTE-12][PRJ-42]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 0.1);
    app.click_at(notes, at(app, "C4", 0.1));
    wait_notes(app, {"C4 at 0.00: 100 for 0.25 *"});

    app.press("ctrl+d");
    wait_notes(app, {"C4 at 0.00: 100 for 0.25", "C4 at 0.25: 100 for 0.25 *"});
    app.pick_from_menu({"Edit", "Duplicate"});
    wait_notes(app, {"C4 at 0.00: 100 for 0.25", "C4 at 0.25: 100 for 0.25",
                     "C4 at 0.50: 100 for 0.25 *"});
    app.press("ctrl+x");
    wait_notes(app, {"C4 at 0.00: 100 for 0.25", "C4 at 0.25: 100 for 0.25"});
    app.press("ctrl+v"); // where it was
    wait_notes(app, {"C4 at 0.00: 100 for 0.25", "C4 at 0.25: 100 for 0.25",
                     "C4 at 0.50: 100 for 0.25 *"});

    // The same from the menu of the notes.
    app.right_click(in_editor("note:C4 at 0.50"));
    app.pick({"Copy"});
    app.press("shift+f10");
    app.pick({"Duplicate"});
    app.wait_until("there are four", [&] { return all_notes(app).size() == 4; });
    app.press("shift+f10");
    app.pick({"Cut"});
    app.wait_until("there are three", [&] { return all_notes(app).size() == 3; });
    app.press("shift+f10");
    app.pick({"Paste Note"});
    app.wait_until("there are four again", [&] { return all_notes(app).size() == 4; });

    // None of it was the clip, which has no neighbour yet.
    app.click({"Grid", "slot:MIDI 1, 2"});
    app.wait_until("another clip is shown", [&] { return all_notes(app).empty(); });
    app.press("ctrl+v"); // the Grid has the keys, and the editor shows the clip
    wait_notes(app, {"C4 at 0.75: 100 for 0.25 *"});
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

TEST_CASE("Notes are heard as they are worked on, once preview is on", "[ui][MID-28][sound]")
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
    app.keep_picture("controller-below-the-notes");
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

TEST_CASE("One note of a chord is bent, and its bend thinned and cleared", "[ui][MPE-4]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 1.1);
    add_note(app, "E4", 1.1);
    add_note(app, "D4", 1.1);
    app.click(in_editor("note:E4 at 1.00"));
    app.click({"component:Clip", "Note below the notes"});
    const Path which{"component:Clip", "choice:Which of the note"};
    app.wait_value(which, "Bend");
    const Path bend{"component:Clip", "Points: Bend"};
    app.wait_for(bend);
    const int left = app.part(in_editor("note:E4 at 1.00")).x - app.part(bend).x;
    app.double_click_at(bend, {left + 1, app.part(bend).height / 2});
    app.wait_for({"component:Clip", "Points: Bend", "point:1.2"});
    app.double_click_at(bend, {left + app.part(in_editor("note:E4 at 1.00")).width - 2, 8});
    app.wait_until("there are two points", [&] {
        return app.look().find({"component:Clip", "Points: Bend", "point:"}).size() == 2;
    });
    app.keep_picture("note-bend");

    // The others have none.
    app.click(in_editor("note:C4 at 1.00"));
    app.wait_until("C4 is not bent", [&] {
        return app.look().find({"component:Clip", "Points: Bend", "point:"}).empty();
    });
    app.choose({"component:Clip", "choice:Range of the bend"}, "\xC2\xB1" "2 semitones");
    app.choose(which, "Pressure (not drawn yet)");
    app.wait_for({"component:Clip", "Points: Pressure"});
    app.wait_gone({"component:Clip", "choice:Range of the bend"});
    app.choose(which, "Slide (not drawn yet)");
    app.wait_for({"component:Clip", "Points: Slide"});
    app.choose(which, "Bend (not drawn yet)");

    app.click(in_editor("note:E4 at 1.00"));
    app.wait_for({"component:Clip", "Points: Bend", "point:1.2"});
    app.right_click(in_editor("note:E4 at 1.00"));
    app.pick({"Transform", "Expression", "Thin within 2 %"});
    app.wait_for({"component:Clip", "Points: Bend", "point:1.2"}); // two points are as few as it takes
    app.right_click(in_editor("note:E4 at 1.00"));
    app.pick({"Transform", "Expression", "Clear"});
    app.wait_gone({"component:Clip", "Points: Bend", "point:1.2"});
}

TEST_CASE("Notes are quantized, humanized, split, joined and switched off, from the menu",
          "[ui][NOTE-1][NOTE-2][NOTE-3][NOTE-4]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 0.1);
    add_note(app, "D4", 1.1);
    app.press("escape");
    wait_notes(app, {"C4 at 0.00: 100 for 0.25", "D4 at 1.00: 100 for 0.25"});

    // The one that is clicked, which the menu is then for.
    const Path c = in_editor("note:C4 at 0.00");
    app.right_click(c);
    app.pick({"Split into", "2 Parts"});
    app.wait_until("there are three", [&] { return all_notes(app).size() == 3; });
    app.press("shift+f10");
    app.pick({"Join"});
    wait_notes(app, {"C4 at 0.00: 100 for 0.25 *", "D4 at 1.00: 100 for 0.25"});
    app.press("alt+right"); // longer by a step, so that a line of the grid is in its middle
    app.wait_value(c, "100 for 0.50");
    app.right_click(c);
    app.pick({"Split Here"});
    app.wait_until("it is cut in two", [&] { return all_notes(app).size() == 3; });
    app.press("ctrl+z");
    app.wait_until("it is whole", [&] { return all_notes(app).size() == 2; });
    app.press("ctrl+z");
    app.wait_value(c, "100 for 0.25");
    app.right_click(c);
    app.pick({"Switch Off"});
    app.wait_value(c, "100 for 0.25, off");
    app.keep_picture("note-editor-switched-off");
    app.press("shift+f10");
    app.pick({"Switch On"});
    app.wait_value(c, "100 for 0.25");

    // All of them, where none is selected, to a grid that is chosen first.
    app.press("escape");
    app.press("shift+f10");
    app.pick({"How to Quantize", "Grid", "1/4"});
    app.press("shift+f10");
    app.pick({"How to Quantize", "Moves", "Starts and Ends"});
    app.press("shift+f10");
    app.pick({"Quantize to 1/4"});
    app.wait_until("both are where they were, and end on the grid or where they did",
                   [&] { return all_notes(app).size() == 2; });
    app.press("shift+f10");
    app.pick({"How to Humanize", "Starts by up to", "0 ms"});
    app.press("shift+f10");
    app.pick({"How to Humanize", "Velocities by up to", "30"});
    app.press("shift+f10");
    app.pick({"Humanize"});
    app.wait_until("they are as if played", [&] {
        for (const std::string& note : all_notes(app)) {
            if (note.find(": 100 for") == std::string::npos) {
                return true;
            }
        }
        return false;
    });
    app.press("ctrl+z");
    app.wait_until("they are as before", [&] {
        for (const std::string& note : all_notes(app)) {
            if (note.find(": 100 for") == std::string::npos) {
                return false;
            }
        }
        return true;
    });
}

TEST_CASE("A clip gets a scale, its notes are fitted, folded and transformed, from the menu",
          "[ui][NOTE-5][NOTE-8][NOTE-9]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 0.1);
    add_note(app, "C#4", 1.1);
    app.press("escape");
    const auto pick = [&app](const std::vector<std::string>& items) {
        app.press("shift+f10");
        app.pick(items);
    };
    pick({"Scale", "Major"});
    app.wait_until(in_editor("key:D4"), "is in the scale", [](const Part& part) { return part.on; });
    CHECK_FALSE(app.part(in_editor("key:C#4")).on);
    pick({"Scale", "Root", "D"});
    app.wait_until(in_editor("key:C#4"), "is in the scale", [](const Part& part) { return part.on; });
    pick({"Scale", "Root", "C"});
    app.wait_until(in_editor("key:C#4"), "is beside it", [](const Part& part) { return !part.on; });
    pick({"Scale", "Own Choice", "D"});
    app.wait_until(in_editor("key:D4"), "is beside it", [](const Part& part) { return !part.on; });
    pick({"Scale", "For New Clips Too"});
    pick({"Transform", "Fit to Scale"});
    wait_notes(app, {"C4 at 0.00: 100 for 0.25", "C4 at 1.00: 100 for 0.25"});
    pick({"Transform", "Reverse"});
    wait_notes(app, {"C4 at 2.75: 100 for 0.25", "C4 at 3.75: 100 for 0.25"});
    pick({"Transform", "A Step of the Scale Up"});
    wait_notes(app, {"E4 at 2.75: 100 for 0.25", "E4 at 3.75: 100 for 0.25"});
    pick({"Transform", "Velocities", "To 50 %"});
    wait_notes(app, {"E4 at 2.75: 50 for 0.25", "E4 at 3.75: 50 for 0.25"});
    pick({"Transform", "Lengths", "1/8"});
    app.wait_value(in_editor("note:E4 at 2.75"), "50 for 0.50");
    app.keep_picture("note-editor-scale");

    pick({"Show", "Pitches of the Clip"});
    app.wait_gone(in_editor("key:C4"));
    CHECK(app.shows(in_editor("key:E4")));
    pick({"Show", "Pitches of the Scale"});
    app.wait_for(in_editor("key:C4"));
    CHECK_FALSE(app.shows(in_editor("key:D4")));
    pick({"Show", "All Pitches"});
    app.wait_for(in_editor("key:D4"));
    // The same from the bar above the notes.
    app.choose(in_editor("Fold"), "Used");
    app.wait_gone(in_editor("key:C4"));
    app.choose(in_editor("Fold"), "All pitches");
    app.wait_for(in_editor("key:C4"));
}

TEST_CASE("A note is left to chance, repeated and put in a group from the menu", "[ui][NOTE-6][NOTE-7]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 0.1);
    app.press("escape");
    const auto pick = [&app](const std::vector<std::string>& items) {
        app.press("shift+f10");
        app.pick(items);
    };
    pick({"Chance", "50 %"});
    const auto there = in_editor("note:C4 at 0.00");
    app.wait_value(there, "100 for 0.25, 50 %");
    pick({"Chance", "Velocity Spread", "Up to 20"});
    pick({"Chance", "Repeats", "3 Times"});
    pick({"Chance", "Make a Chance Group"});
    app.wait_value(there, "100 for 0.25, 50 %, velocity +20, 3 times, group 1");
    app.keep_picture("note-editor-chance");
    pick({"Chance", "Leave the Chance Group"});
    pick({"Chance", "Repeats", "Once"});
    pick({"Chance", "Velocity Spread", "None"});
    pick({"Chance", "100 %"});
    app.wait_value(there, "100 for 0.25");
}

TEST_CASE("Notes are quantized, folded and given a chance without the mouse", "[ui][UI-161][NOTE-1][NOTE-6][NOTE-8]")
{
    AppWindow app;
    make_clip(app);
    app.press("escape"); // its name stays
    app.tab_to({"component:Clip", "component:Notes"});
    app.press("ctrl+return"); // at the start, with the keys
    app.wait_until("there is a note", [&] { return all_notes(app).size() == 1; });
    app.press("alt+right"); // longer by a step
    app.press("ctrl+shift+right");
    const auto shown = [&](const std::string& what) {
        app.wait_until("a note says " + what, [&] {
            const auto now = all_notes(app);
            return std::ranges::any_of(now, [&](const std::string& note) {
                return note.find(what) != std::string::npos;
            });
        });
    };
    const auto press = [&](const Path& control, const std::string& key) {
        app.tab_to(control);
        app.press(key);
    };
    press({"component:Clip", "button:Tools page"}, "return");
    app.wait_for({"component:Clip", "button:Quantize"});
    press({"component:Clip", "slider:Chance"}, "left");
    shown("99 %");
    press({"component:Clip", "slider:Repeats"}, "right");
    shown("2 times");
    press({"component:Clip", "button:Quantize"}, "return");
    // The rows of the notes there are, and no others.
    app.tab_to(in_editor("Fold"));
    app.press("down");
    app.wait_until("only the rows of its notes are there", [&] {
        const Look now = app.look();
        return std::ranges::count_if(now.parts(),
                                     [](const Part& part) { return part.role == "key"; }) == 1;
    });
    app.press("down"); // to Scale, which it has none of
    app.press("up");
    app.wait_value(in_editor("Fold"), "All pitches");
    app.wait_for(in_editor("key:D4"));
}

TEST_CASE("The pages of a MIDI clip have its scale and the tools for its notes", "[ui][UI-161][NOTE-9]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C#4", 0.1);
    app.press("escape");
    const auto on_page = [](const std::string& control) {
        return Path{"component:Clip", control};
    };
    app.click(on_page("button:Scale page"));
    app.wait_gone(on_page("toggle:Active"));
    app.choose(on_page("Scale"), "Major");
    app.wait_until(in_editor("key:D4"), "is in the scale", [](const Part& part) { return part.on; });
    app.choose(on_page("Root"), "D");
    app.wait_until(in_editor("key:C#4"), "is in the scale", [](const Part& part) { return part.on; });
    app.choose(on_page("Root"), "C");
    app.click(on_page("button:D in the scale"));
    app.wait_until(in_editor("key:D4"), "is beside it", [](const Part& part) { return !part.on; });
    app.wait_value(on_page("Scale"), "Own choice");
    app.click(on_page("button:For new clips too"));
    app.keep_picture("note-tabs-scale");
    app.click(on_page("button:Fit to scale"));
    wait_notes(app, {"C4 at 0.00: 100 for 0.25"});
    app.click(on_page("button:Step up"));
    wait_notes(app, {"E4 at 0.00: 100 for 0.25"});
    app.click(on_page("button:Step down"));
    app.click(on_page("button:Octave up"));
    app.click(on_page("button:Octave down"));
    wait_notes(app, {"C4 at 0.00: 100 for 0.25"});

    app.click(on_page("button:Tools page"));
    app.choose(on_page("Quantize to"), "1/8");
    app.choose(on_page("Quantize moves"), "Both");
    app.click(on_page("Leave near ones"));
    app.click(on_page("Leave near ones"));
    app.click(on_page("button:Quantize"));
    wait_notes(app, {"C4 at 0.00: 100 for 0.50"});
    app.drag(on_page("slider:Quantize strength"), -200, 0);
    app.drag(on_page("slider:Quantize swing"), 200, 0);
    app.drag(on_page("slider:Humanize starts"), -200, 0);
    app.drag(on_page("slider:Humanize velocities"), -200, 0);
    app.click(on_page("button:Humanize")); // by nothing
    app.click(on_page("button:Split"));
    wait_notes(app, {"C4 at 0.00: 100 for 0.25", "C4 at 0.25: 100 for 0.25"});
    app.click(on_page("button:Join"));
    wait_notes(app, {"C4 at 0.00: 100 for 0.50"});
    app.click(on_page("Lengths"));
    app.pick({"1/4"});
    wait_notes(app, {"C4 at 0.00: 100 for 1.00"});
    app.click(on_page("button:Half"));
    app.click(on_page("button:Twice"));
    app.click(on_page("button:Reverse"));
    wait_notes(app, {"C4 at 3.00: 100 for 1.00"});
    app.click(on_page("button:Reverse"));
    app.click(on_page("button:Turn over"));
    app.click(on_page("button:Legato"));
    app.click(on_page("button:Group"));
    app.wait_value(in_editor("note:C4 at 0.00"), "100 for 1.00, group 1");
    app.click(on_page("button:Ungroup"));
    app.drag(on_page("slider:Velocity spread"), 200, 0);
    app.wait_value(in_editor("note:C4 at 0.00"), "100 for 1.00, velocity +127");
    app.keep_picture("note-tabs-tools");
    app.click(on_page("button:Switch off"));
    app.wait_value(in_editor("note:C4 at 0.00"), "100 for 1.00, velocity +127, off");
    app.click(on_page("button:Switch on"));
    app.wait_value(in_editor("note:C4 at 0.00"), "100 for 1.00, velocity +127");

    // The lane under the notes has their chance too.
    app.click({"component:Clip", "Chance below the notes"});
    app.wait_for(in_editor("lane:Chances"));
    const Part bar = app.part(in_editor("chance:C4 at 0.00"));
    CHECK(bar.value == "100");
    app.drag_at(in_editor("lane:Chances"), {2, 2}, {2, bar.height / 2});
    app.wait_until(in_editor("chance:C4 at 0.00"), "is lower",
                   [](const Part& part) { return part.value != "100"; });
    app.click(on_page("button:Scale page"));
    app.choose(on_page("Scale"), "None");
    app.wait_until(in_editor("key:D4"), "is in no scale", [](const Part& part) { return !part.on; });
    app.click(on_page("button:Clip page"));
    app.wait_for(on_page("toggle:Active"));
}

TEST_CASE("A rhythm, a line and chords are made, and made again", "[ui][NOTE-10][UI-161]")
{
    AppWindow app;
    make_clip(app);
    const auto on_page = [](const std::string& control) {
        return Path{"component:Clip", control};
    };
    app.click(on_page("button:Make page"));
    app.click(on_page("button:Make rhythm")); // five hits in sixteen steps
    app.wait_until("there are five hits", [&] { return all_notes(app).size() == 5; });
    app.drag(on_page("slider:Rhythm hits"), -200, 0);
    app.click(on_page("button:Make rhythm"));
    app.wait_until("they are gone", [&] { return all_notes(app).empty(); });
    app.drag(on_page("slider:Line rests"), -200, 0);
    app.click(on_page("button:Make line"));
    app.wait_value(in_editor("text:Notes chosen"), "16 notes chosen"); // not all in sight
    app.keep_picture("note-tabs-make");
    app.click(on_page("button:Make chords")); // it needs a scale
    CHECK(app.part(in_editor("text:Notes chosen")).value == "16 notes chosen");
    app.press("ctrl+z");
    app.click(on_page("button:Scale page"));
    app.choose(on_page("Scale"), "Minor");
    app.click(on_page("button:Make page"));
    app.enter(on_page("Chords on"), "1 4");
    app.choose(on_page("Chords step"), "1/2");
    fill_window(app);
    app.click(on_page("button:Make chords"));
    app.wait_until("there are two chords", [&] { return all_notes(app).size() == 6; });
}

TEST_CASE("A groove is taken from a clip and put on another", "[ui][UI-161][GRV-2][GRV-3][GRV-5]")
{
    AppWindow app;
    make_clip(app);
    const auto on_page = [](const std::string& control) {
        return Path{"component:Clip", control};
    };
    // A note that is late: added freely, half a step behind the second sixteenth.
    app.click(in_editor("toggle:Snap"));
    add_note(app, "C4", 0.35);
    app.press("escape");
    app.click(on_page("button:Groove page"));
    app.click(on_page("button:From this clip..."));
    app.pick({"1/16"});
    app.wait_until("it says how it is called", [&] {
        return app.look().text({}).find("Saved as the groove") != std::string::npos;
    });

    app.click(in_editor("toggle:Snap"));
    app.double_click({"Grid", "slot:MIDI 1, 2"});
    app.wait_until("another clip shows", [&] { return all_notes(app).empty(); });
    app.press("escape");
    add_note(app, "C4", 0.3);
    app.press("escape");
    wait_notes(app, {"C4 at 0.25: 100 for 0.25"});
    app.choose(on_page("choice:Groove"), "MIDI clip 1-16");
    app.wait_for(in_editor("heard:"));
    const int later = app.part(in_editor("heard:")).x - app.part(in_editor("note:C4 at 0.25")).x;
    CHECK(later > 0);
    app.drag(on_page("slider:Groove timing"), 200, 0); // twice as much
    app.wait_until(in_editor("heard:"), "is farther off", [&](const Part& part) {
        return part.x > app.part(in_editor("note:C4 at 0.25")).x + later + 2;
    });
    app.keep_picture("note-tabs-groove");
    app.drag(on_page("slider:Groove velocity"), -40, 0);
    app.drag(on_page("slider:Quantize first"), 40, 0);
    app.drag(on_page("slider:Groove random"), 20, 0);
    app.drag(on_page("slider:Groove random"), -200, 0);
    app.drag(on_page("slider:Groove amount"), -200, 0);
    app.wait_gone(in_editor("heard:"));
    app.press("ctrl+z");
    app.wait_for(in_editor("heard:"));
    app.click(on_page("button:Write groove"));
    app.wait_gone(in_editor("heard:"));
    app.wait_until("the note is where it was heard", [&] {
        const auto now = all_notes(app);
        return now.size() == 1 && now.front().find("C4 at 0.25") == std::string::npos;
    });
    app.wait_value(on_page("choice:Groove"), "None");
}

TEST_CASE("A groove of one's own is removed on the page Groove, and its clip plays without",
          "[ui][GRV-8]")
{
    AppWindow app;
    make_clip(app);
    const auto on_page = [](const std::string& control) {
        return Path{"component:Clip", control};
    };
    app.click(in_editor("toggle:Snap"));
    add_note(app, "C4", 0.35);
    app.press("escape");
    app.click(on_page("button:Groove page"));
    app.click(on_page("button:Remove one..."));
    app.wait_for({"None but those of Evenflow"});
    app.press("escape");
    app.click(on_page("button:From this clip..."));
    app.pick({"1/16"});
    app.wait_until("it says how it is called", [&] {
        return app.look().text({}).find("Saved as the groove") != std::string::npos;
    });
    app.choose(on_page("choice:Groove"), "MIDI clip 1-16");
    app.wait_value(on_page("choice:Groove"), "MIDI clip 1-16");

    const Path question{"dialog:Remove \"MIDI clip 1-16\"?"};
    app.click(on_page("button:Remove one..."));
    app.pick({"MIDI clip 1-16"});
    app.wait_for(question);
    app.keep_picture("groove-remove");
    app.click({"dialog:Remove \"MIDI clip 1-16\"?", "button:Keep"});
    app.wait_gone(question);
    app.wait_value(on_page("choice:Groove"), "MIDI clip 1-16");

    app.click(on_page("button:Remove one..."));
    app.pick({"MIDI clip 1-16"});
    app.click({"dialog:Remove \"MIDI clip 1-16\"?", "button:Remove"});
    app.wait_value(on_page("choice:Groove"), "None");
    app.press("ctrl+z");
    app.wait_value(on_page("choice:Groove"), "MIDI clip 1-16");
}

TEST_CASE("The amount of groove is mapped, and shows what moves it", "[ui][GRV-4][UI-92]")
{
    AppWindow app;
    make_clip(app);
    add_source(app, "LFO", "LFO 1");
    app.click({"component:CV", "button:Map LFO 1"});
    app.double_click({"Grid", "slot:MIDI 1, 1"}); // the tab Clip, while the LFO waits
    const Path page{"component:Clip"};
    app.click({"component:Clip", "button:Groove page"});
    app.click({"component:Clip", "Map Groove amount"});
    app.wait_for({"component:Clip", "Moved by L1"});
    app.wait_for({"component:Clip", "Groove amount now"});
    app.keep_picture("groove-amount-mapped");
}

TEST_CASE("The clips that play with one are seen behind its notes", "[ui][NOTE-11]")
{
    AppWindow app;
    make_clip(app);
    add_note(app, "C4", 0.1);
    add_midi_track(app, "MIDI 2");
    app.double_click({"Grid", "slot:MIDI 2, 1"});
    app.wait_until("another clip shows", [&] { return all_notes(app).empty(); });
    app.click(in_editor("Behind"));
    app.wait_for(in_editor("behind:C4 at 0.00"));
    app.keep_picture("note-editor-behind");
    app.click(in_editor("Behind"));
    app.wait_gone(in_editor("behind:C4 at 0.00"));
}
