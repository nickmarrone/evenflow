// SPDX-License-Identifier: AGPL-3.0-or-later

// The Lanes of the Timeline (AUT-11 to AUT-13, UI-126, UI-127), by mouse and by keys.

#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

using namespace evenflow::test::ui;

namespace {

evenflow::engine::TrackId track_named(const evenflow::engine::Project& project,
                                      const std::string& name)
{
    return std::ranges::find(project.tracks(), name, &evenflow::engine::Track::name)->id;
}

double decibels(const std::string& text)
{
    return std::stod(text);
}

const Path curve{"Timeline", "Points: Volume"};

Point corner_of(const AppWindow& app, const Path& path)
{
    const Part part = app.part(path);
    return {part.x, part.y};
}

Path point(const std::string& at)
{
    return {"Timeline", "Points: Volume", "point:" + at};
}

// One of the points there, of which a jump has two, is what `is` says.
void wait_point(AppWindow& app, const std::string& at, const std::string& what,
                const std::function<bool(const std::string&)>& is)
{
    app.wait_until("a point at " + at + " " + what, [&] {
        return std::ranges::any_of(app.look().find(point(at)),
                                   [&](const Part& part) { return is(part.value); });
    });
}

} // namespace

TEST_CASE("A lane is opened for any parameter of a track, and its points made with the mouse",
          "[ui][AUT-11][AUT-12][UI-126][sound]")
{
    SongStage song({.sound = true});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Bass"});
    app.click({"Timeline", "Add lane: Bass"});
    app.pick({"Volume"});
    const Path lane{"Timeline", "lane:Volume"};
    app.wait_value(lane, "0.0 dB, No automation yet");
    app.double_click_at(curve, song.at(curve, 5, 10)); // the first point changes nothing
    app.wait_value(point("5.1"), "0.0 dB");
    app.wait_value(lane, "0.0 dB");
    app.double_click_at(curve, song.at(curve, 9, 38));
    app.wait_for(point("9.1"));
    CHECK(decibels(app.value(point("9.1"))) < -10.0);
}

TEST_CASE("Points are moved, bent, held, typed and deleted with the mouse",
          "[ui][AUT-12][AUT-13][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        project.set_automation(
            evenflow::engine::TrackVolumeDestination{track_named(project, "Bass")},
            {{.tick = 0, .value = 0.0}, {.tick = 4 * song_bar, .value = -20.0},
             {.tick = 8 * song_bar, .value = 0.0}, {.tick = 20 * song_bar, .value = 0.0}});
    }});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Bass"});
    app.wait_value(point("5.1"), "-20.0 dB");

    // Two bars later, and only up a little.
    app.drag(point("5.1"), song.bars(2), -6);
    app.wait_for(point("7.1"));
    CHECK(decibels(app.value(point("7.1"))) > -20.0);
    CHECK(decibels(app.value(point("7.1"))) < 0.0);
    app.press("ctrl+z");
    app.wait_value(point("5.1"), "-20.0 dB");

    // Over the next one, which gives way.
    app.drag(point("5.1"), song.bars(6), 0);
    app.wait_gone(point("9.1"));
    app.wait_value(point("11.1"), "-20.0 dB");
    app.press("ctrl+z");
    app.wait_for(point("9.1"));

    // A line, by its middle, and straight again.
    const auto from = app.part(point("5.1")).centre();
    const auto to = app.part(point("9.1")).centre();
    const auto origin = corner_of(app, curve);
    const Point middle{(from.x + to.x) / 2 - origin.x, (from.y + to.y) / 2 - origin.y};
    app.drag_at(curve, middle, {middle.x, middle.y - 8}, "alt");
    app.wait_value(point("5.1"), "-20.0 dB, bent");
    app.double_click_at(curve, {middle.x, middle.y - 8}, "alt");
    app.wait_value(point("5.1"), "-20.0 dB");
    app.press("ctrl+z");
    app.wait_value(point("5.1"), "-20.0 dB, bent");
    app.right_click(point("5.1"));
    app.pick({"Straight Line"});
    app.wait_value(point("5.1"), "-20.0 dB");
    app.right_click(point("5.1"));
    app.pick({"Hold"});
    app.wait_value(point("5.1"), "-20.0 dB, holds");

    app.right_click(point("5.1"));
    app.pick({"Type Position and Value..."});
    app.enter({"Timeline", "Position of the point"}, "6.3");
    app.wait_value(point("6.3"), "-20.0 dB, holds");
    app.right_click(point("6.3"));
    app.pick({"Type Position and Value..."});
    app.enter({"Timeline", "Value of the point"}, "-12");
    app.wait_value(point("6.3"), "-12.0 dB, holds");

    app.double_click(point("6.3"));
    app.wait_gone(point("6.3"));
    // Those in a rectangle.
    app.drag_at(curve, song.at(curve, 7.25, 48), song.at(curve, 11, 2));
    app.wait_until(point("9.1"), "is selected", [](const Part& part) { return part.selected; });
    app.press("delete");
    app.wait_gone(point("9.1"));
    CHECK(app.shows(point("1.1")));
    app.right_click_at(curve, song.at(curve, 9.33, 3));
    app.pick({"Select All Points"});
    app.wait_until(point("21.1"), "is selected", [](const Part& part) { return part.selected; });
    app.right_click(point("1.1"));
    app.pick({"Delete Points"});
    app.wait_gone(point("21.1"));
}

TEST_CASE("Points are made, moved and deleted with the keys", "[ui][AUT-12][UI-64][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        project.set_automation(
            evenflow::engine::TrackVolumeDestination{track_named(project, "Bass")},
            {{.tick = 0, .value = -6.0}, {.tick = 4 * song_bar, .value = -20.0}});
    }});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Bass"});
    app.wait_for(point("5.1"));
    app.click({"Timeline", "lane:Volume"}); // the keys go to its curve
    app.press("right");
    app.wait_until(point("1.1"), "is selected", [](const Part& part) { return part.selected; });
    app.press("ctrl+right"); // to the next; without Ctrl it moves
    app.wait_until(point("5.1"), "is selected", [](const Part& part) { return part.selected; });
    app.press("right");
    app.wait_value(point("6.1"), "-20.0 dB");
    app.press("up");
    app.wait_until(point("6.1"), "has gone up",
                   [](const Part& part) { return decibels(part.value) > -20.0; });
    const double up = decibels(app.value(point("6.1")));
    app.press("shift+up");
    app.wait_until(point("6.1"), "has gone up a little", [&](const Part& part) {
        return decibels(part.value) > up && decibels(part.value) < up + 1.0;
    });
    app.press("ctrl+return");
    app.wait_for(point("7.1"));
    app.press("delete");
    app.wait_gone(point("7.1"));
    app.press("ctrl+a");
    app.press("delete");
    app.wait_value({"Timeline", "lane:Volume"}, "0.0 dB, No automation yet");
}

TEST_CASE("The menu of a lane deletes a point or all of them, and copies and pastes",
          "[ui][AUT-12][AUT-15][AUT-17][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        project.set_automation(
            evenflow::engine::TrackVolumeDestination{track_named(project, "Bass")},
            {{.tick = 0, .value = -6.0}, {.tick = 4 * song_bar, .value = -20.0}});
    }});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Bass"});
    app.wait_for(point("5.1"));
    app.right_click(point("5.1"));
    app.pick({"Delete Point"});
    app.wait_gone(point("5.1"));
    app.press("ctrl+z");
    app.wait_for(point("5.1"));

    // Time is selected: what is in it goes on behind it, and to where it is pasted.
    app.drag_at(curve, song.at(curve, 5.05, 3), song.at(curve, 8.95, 12));
    const Path time{"Timeline", "Points: Volume", "Time selected"};
    app.wait_value(time, "5.1 to 9.1");
    app.right_click_at(curve, song.at(curve, 6.8, 3));
    app.pick({"Copy"});
    app.right_click_at(curve, song.at(curve, 6.8, 3));
    app.pick({"Duplicate"});
    app.wait_value(time, "9.1 to 13.1");
    app.wait_for(point("9.1"));
    app.drag_at(curve, song.at(curve, 15.05, 3), song.at(curve, 16.95, 12));
    app.wait_value(time, "15.1 to 17.1");
    app.right_click_at(curve, song.at(curve, 16, 3));
    app.pick({"Paste"});
    app.wait_for(point("15.1"));

    app.right_click_at(curve, song.at(curve, 19, 3));
    app.pick({"Select All Points"});
    app.wait_until(point("1.1"), "is selected", [](const Part& part) { return part.selected; });
    app.right_click(point("1.1"));
    app.pick({"Delete Points"});
    app.wait_value({"Timeline", "lane:Volume"}, "0.0 dB, No automation yet");
}

TEST_CASE("A lane says that it is held, rests or is driven", "[ui][UI-126][AUT-8][AUT-9][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        const auto kick = track_named(project, "Kick");
        project.set_automation(evenflow::engine::TrackVolumeDestination{kick},
                               {{.tick = 0, .value = -20.0}});
        const evenflow::engine::TrackPanDestination pan{kick};
        project.set_automation(pan, {{.tick = 0, .value = 0.5}});
        const auto lfo = project.add_lfo(kick);
        project.set_amount_range(project.add_offset(lfo, pan, 0.5), -1.0, 1.0);
    }});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Kick"});
    const Path volume{"Timeline", "lane:Volume"};
    app.wait_value(volume, "-20.0 dB");
    app.wait_until({"Timeline", "lane:Pan"}, "says what drives it", [](const Part& part) {
        return part.value.find("L1 drives it") != std::string::npos;
    });

    app.set({"Timeline", "slider:Kick volume"}, "-6");
    app.wait_value(volume, "-6.0 dB, Held");
    app.wait_value({"Timeline", "Points: Volume", "hand:Held at"}, "-6.0 dB");
    app.click({"Timeline", "Release lane: Volume"});
    app.wait_value(volume, "-20.0 dB");

    // With the Grid it rests, and the control has its own value.
    app.press("ctrl+t");
    app.click_at({"Grid", "slot:Kick, 1"}, {10, 10});
    app.wait_for({"Grid", "button:Back to Timeline: Kick"});
    app.press("ctrl+t");
    app.wait_value(volume, "0.0 dB, Rests");
}

TEST_CASE("Show Automation opens the lane of a control, whose sign leads there",
          "[ui][AUT-11][AUT-19][UI-127][sound]")
{
    SongStage song({.sound = true});
    AppWindow& app = song.app;
    app.press("ctrl+t");
    app.right_click({"Mixer", "slider:Main volume"});
    app.pick({"Show Automation"});
    const Path lane{"Timeline", "lane:Volume, Main"};
    app.wait_value(lane, "0.0 dB, No automation yet");
    const Path of_main{"Timeline", "Points: Volume, Main"};
    app.double_click_at(of_main, song.at(of_main, 5, 10));
    app.wait_value(lane, "0.0 dB");
    app.click({"Timeline", "Close lane: Volume, Main"});
    app.wait_gone(lane);

    // The bent line beside the fader.
    app.click({"Mixer", "button:Automation"});
    app.wait_value(lane, "0.0 dB");

    app.right_click(lane);
    app.pick({"Delete Automation"});
    app.wait_value(lane, "0.0 dB, No automation yet");
    app.wait_gone({"Mixer", "button:Automation"});
}

TEST_CASE("The list of what moves a control leads to its lane", "[ui][UI-92][UI-127][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        const auto kick = track_named(project, "Kick");
        const evenflow::engine::TrackVolumeDestination volume{kick};
        project.set_automation(volume, {{.tick = 0, .value = -20.0}});
        (void)project.add_offset(project.add_lfo(kick), volume, 0.1);
    }});
    AppWindow& app = song.app;
    app.press("ctrl+t");
    app.click_at({"Mixer", "button:Moved by automation, L1"}, {24, 6}); // beside the sign
    app.pick({"Automation"});
    app.wait_for({"Timeline", "lane:Volume"});
}

TEST_CASE("All lanes with automation are opened at once, each of its own height",
          "[ui][UI-126][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        for (const auto* const name : {"Kick", "Bass"}) {
            project.set_automation(
                evenflow::engine::TrackVolumeDestination{track_named(project, name)},
                {{.tick = 0, .value = -20.0}});
        }
        project.set_automation(evenflow::engine::MainVolumeDestination{},
                               {{.tick = 0, .value = -3.0}});
    }});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Keys"}); // which has none
    app.click({"Timeline", "Show all with automation"});
    app.wait_for({"Timeline", "lane:Volume, Main"});
    app.wait_until("both tracks have theirs", [&] {
        return app.look().find({"Timeline", "Points: Volume"}).size() == 2;
    });
    app.click({"Timeline", "Lanes: Kick"});
    app.wait_until("one is folded away", [&] {
        return app.look().find({"Timeline", "Points: Volume"}).size() == 1;
    });
    // Main's stays where it is while the rows scroll, and is made higher at its lower edge.
    const Path main{"Timeline", "Lane: Volume, Main"};
    const auto before = corner_of(app, main);
    app.scroll({"Timeline", "Lanes: Bass"}, -3);
    CHECK(corner_of(app, main).y == before.y);
    const Part low = app.part(main);
    app.drag_at(main, {60, low.height - 2}, {60, low.height + 28});
    app.wait_until(main, "is higher", [&](const Part& part) { return part.height > low.height; });
    // Higher than there is room for, they have a bar of their own.
    const int now = app.part(main).height;
    app.drag_at(main, {60, now - 2}, {60, now + 400});
    const Path bar{"Timeline", "scroll bar:Lanes of Main and Returns"};
    app.wait_for(bar);
    const auto top = corner_of(app, {"Timeline", "Points: Volume"});
    app.drag_at(bar, {5, 10}, {5, 200});
    CHECK(corner_of(app, {"Timeline", "Points: Volume"}).y == top.y);
    app.drag_at(main, {60, app.part(main).height - 2}, {60, 20});
    app.wait_gone(bar);
    app.right_click(main);
    app.pick({"Close Lane"});
    app.wait_gone(main);
}

TEST_CASE("The parameter last moved in a plugin's window has its lane opened from the card",
          "[ui][AUT-11][sound]")
{
    // The test plugin's window moves its Gain when it opens, as a hand would.
    AppWindow app{{.sound = true, .test_plugins = true, .plugin_editor = "edits"}};
    add_midi_track(app);
    choose_instrument(app, test_instrument + " (CLAP)");
    app.click({"Chain", "component:Instrument", "Editor"});
    const Path menu{"Chain", "component:Instrument", "Device menu"};
    app.wait_until("Gain is touched", [&] {
        app.click(menu);
        const bool there = app.shows({"Show Automation of Gain"});
        if (!there) {
            app.press("escape");
        }
        return there;
    });
    app.pick({"Show Automation of Gain"});
    app.wait_for({"Timeline", "Points: Gain"});
}

TEST_CASE("Automation is drawn by the grid, and with Alt as the hand goes", "[ui][AUT-14][sound]")
{
    SongStage song({.sound = true});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Bass"});
    app.click({"Timeline", "Add lane: Bass"});
    app.pick({"Volume"});
    const Path draw{"Timeline", "Draw"};
    app.click(draw);
    app.wait_until(draw, "is on", [](const Part& part) { return part.on; });
    app.choose({"Timeline", "Snap"}, "1 bar");
    app.drag_at(curve, song.at(curve, 5.2, 40), song.at(curve, 8.1, 20));
    const auto low = [](const std::string& value) {
        return value.find("holds") != std::string::npos && decibels(value) < -10.0;
    };
    wait_point(app, "5.1", "holds a low value", low);
    CHECK_FALSE(app.look().find(point("6.1")).empty());
    wait_point(app, "8.1", "holds a higher one", [](const std::string& value) {
        return value.find("holds") != std::string::npos && decibels(value) > -10.0;
    });
    app.press("ctrl+z"); // it was one step
    app.wait_value({"Timeline", "lane:Volume"}, "0.0 dB, No automation yet");

    app.drag_at(curve, song.at(curve, 5.2, 40), song.at(curve, 8.1, 20), "alt");
    app.wait_until("there is a line", [&] {
        const auto points = app.look().find({"Timeline", "Points: Volume", "point:"});
        return points.size() >= 2 && std::ranges::none_of(points, [](const Part& part) {
            return part.value.find("holds") != std::string::npos;
        });
    });
}

TEST_CASE("The time selected in a lane is filled, stretched, scaled, copied and simplified",
          "[ui][AUT-15][AUT-16][AUT-17][AUT-18][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        const auto bass = track_named(project, "Bass");
        project.set_automation(evenflow::engine::TrackVolumeDestination{bass},
                               {{.tick = 0, .value = -20.0}});
        project.set_automation(evenflow::engine::TrackPanDestination{bass},
                               {{.tick = 0, .value = 0.0}});
    }});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Bass"});
    app.wait_for(point("1.1"));
    app.drag_at(curve, song.at(curve, 5.05, 3), song.at(curve, 8.95, 12));
    const Path time{"Timeline", "Points: Volume", "Time selected"};
    app.wait_value(time, "5.1 to 9.1");
    app.right_click_at(curve, song.at(curve, 6.8, 3));
    app.pick({"Insert Shape", "Square", "2 cycles"});
    app.wait_for(point("6.1"));
    app.wait_for(point("8.1"));
    const auto loudest = [](const std::string& value) { return decibels(value) == 6.0; };
    wait_point(app, "5.1", "is the loudest", loudest);

    const Path volume{"Timeline", "Points: Volume"};
    app.drag({"Timeline", "Points: Volume", "handle:Stretch at the end"}, song.bars(4), 0);
    app.wait_value(time, "5.1 to 13.1");
    app.wait_for(point("7.1"));
    app.wait_for(point("11.1"));
    app.drag({"Timeline", "Points: Volume", "handle:Scale from below"}, 0, 12);
    app.wait_until("nothing is so loud", [&] {
        return std::ranges::none_of(app.look().find(point("5.1")),
                                    [&](const Part& part) { return loudest(part.value); });
    });
    // The other handles, each undone again.
    const std::string before = app.value(point("7.1"));
    app.drag({"Timeline", "Points: Volume", "handle:Scale from above"}, 0, -12);
    app.wait_until(point("7.1"), "has moved",
                   [&](const Part& part) { return part.value != before; });
    app.press("ctrl+z");
    app.wait_value(point("7.1"), before);
    for (const char* const skew : {"handle:Skew at the start", "handle:Skew at the end"}) {
        const auto values = [&app] {
            std::string all;
            for (const char* const at : {"5.1", "7.1", "9.1", "11.1"}) {
                for (const Part& part : app.look().find(point(at))) {
                    all += part.value + ';';
                }
            }
            return all;
        };
        const std::string flat = values();
        app.drag({"Timeline", "Points: Volume", skew}, 0, 8);
        app.wait_until("the points are skewed", [&] { return values() != flat; });
        app.press("ctrl+z");
        app.wait_until("the points are as they were", [&] { return values() == flat; });
    }
    app.drag({"Timeline", "Points: Volume", "handle:Stretch at the start"}, song.bars(2), 0);
    app.wait_value(time, "7.1 to 13.1");
    app.drag({"Timeline", "Points: Volume", "handle:Stretch at the start"}, -song.bars(2), 0);
    app.wait_value(time, "5.1 to 13.1");

    // Into the lane of another parameter, by the keys, where the position is.
    app.press("ctrl+c");
    app.click({"Timeline", "lane:Pan"});
    app.press("ctrl+v");
    const Path pan_time{"Timeline", "Points: Pan", "Time selected"};
    app.wait_value(pan_time, "1.1 to 9.1");
    app.press("ctrl+d");
    app.wait_value(pan_time, "9.1 to 17.1");
    app.wait_for({"Timeline", "Points: Pan", "point:15.1"});

    app.press("ctrl+a");
    app.press("delete");
    app.wait_value({"Timeline", "lane:Pan"}, "0%, No automation yet");
}

TEST_CASE("A lane is simplified from its menu", "[ui][AUT-17][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        evenflow::engine::AutomationPoints points;
        for (int n = 0; n <= 8; ++n) {
            points.push_back({.tick = n * song_bar, .value = -6.0 + 0.01 * (n % 2)});
        }
        project.set_automation(
            evenflow::engine::TrackVolumeDestination{track_named(project, "Bass")}, points);
    }});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Bass"});
    app.wait_for(point("5.1"));
    app.right_click_at(curve, song.at(curve, 13.5, 3));
    app.pick({"Simplify", "Within 1 %"});
    app.wait_gone(point("5.1"));
    CHECK(app.shows(point("1.1")));
}

TEST_CASE("Clips take their automation along until that is switched off", "[ui][TED-17][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        project.set_automation(
            evenflow::engine::TrackVolumeDestination{track_named(project, "Keys")},
            {{.tick = 0, .value = -20.0, .hold = true},
             {.tick = 4 * song_bar, .value = -10.0, .hold = true},
             {.tick = 5 * song_bar, .value = -20.0}});
    }});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Keys"});
    app.wait_value(point("5.1"), "-10.0 dB, holds");
    const Path stabs{"Timeline", "clip:Stabs"};
    app.drag(stabs, song.bars(2), 0);
    wait_point(app, "7.1", "has come along",
               [](const std::string& value) { return value == "-10.0 dB, holds"; });
    CHECK_FALSE(app.shows(point("5.1")));
    app.press("ctrl+z");
    app.wait_value(point("5.1"), "-10.0 dB, holds");

    app.pick_from_menu({"Edit", "Clips and Time", "Automation Follows Clips"});
    const int before = app.part(stabs).x;
    app.drag(stabs, song.bars(2), 0);
    app.wait_until(stabs, "has moved", [&](const Part& part) { return part.x > before + song.bars(1); });
    CHECK(app.value(point("5.1")) == "-10.0 dB, holds");
    CHECK_FALSE(app.shows(point("7.1")));
}

TEST_CASE("The lanes that were open are open again", "[ui][PRJ-44][UI-125][sound]")
{
    SongStage song({.sound = true});
    AppWindow& app = song.app;
    app.click({"Timeline", "Lanes: Bass"});
    app.click({"Timeline", "Add lane: Bass"});
    app.pick({"Pan"});
    app.wait_for({"Timeline", "lane:Pan"});
    app.press("ctrl+q");
    app.restart_after_quit();
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.wait_for({"Timeline", "lane:Pan"});
}

TEST_CASE("The keys show the lanes of the selected track, and release all",
          "[ui][UI-137][UI-139][AUT-9][TEST-16][sound]")
{
    SongStage song({.sound = true, .edit = [](auto& project) {
        project.set_automation(evenflow::engine::TrackVolumeDestination{track_named(project, "Kick")},
                               {{.tick = 0, .value = -20.0}});
    }});
    AppWindow& app = song.app;
    app.click({"Timeline", "track:Kick"});
    app.press("ctrl+shift+a");
    const Path volume{"Timeline", "lane:Volume"};
    app.wait_value(volume, "-20.0 dB");
    app.set({"Timeline", "slider:Kick volume"}, "-6");
    app.wait_value(volume, "-6.0 dB, Held");
    app.click({"Timeline", "track:Kick"});
    app.press("ctrl+shift+r");
    app.wait_value(volume, "-20.0 dB");
    app.press("ctrl+shift+a");
    app.wait_gone(volume);
}
