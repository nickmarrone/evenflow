// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The Timeline in the window (UI-120 to UI-125, UI-128, UI-135).

#include "song.hpp"
#include "steps.hpp"

#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::test::ui;

namespace {

const Path grid_shown{"Grid", "button:Show Grid"};
const Path timeline_shown{"Grid", "button:Show Timeline"};
const Path ruler{"Timeline", "component:Ruler", "ruler:Position"};
const Path loop{"Timeline", "loop:Loop range"};
const Path position{"Transport", "Position"};

AppWindow::Options with_song(int more = 0, bool sound = false)
{
    return {.sound = sound,
            .prepare = [more](const AppWindow& app) { write_song(app.home() / "Song", more); }};
}

Path clip(const std::string& name)
{
    return {"Timeline", "clip:" + name};
}

// The middle of the ruler's `bar`, from the ruler's own corner. The song is seen from bar 1 on
// at the zoom it starts with, a bar of 24 points.
Point at_bar(const AppWindow& app, int bar)
{
    const Part mark = app.part({"Timeline", "mark:" + std::to_string(bar)});
    const Part whole = app.part(ruler);
    return {mark.x - whole.x, whole.height / 2};
}

} // namespace

TEST_CASE("The switch and Ctrl+T show the Timeline or the Grid, and nothing else changes",
          "[ui][UI-120][UI-121]")
{
    AppWindow app(with_song());
    CHECK(app.part({"Transport", "button:Build"}).on);
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.click({"Grid", "track:Keys"});
    wait_on(app, grid_shown);
    app.click(timeline_shown);
    wait_on(app, timeline_shown);
    // The rows are the columns, in their order, with what was selected.
    app.wait_until({"Timeline", "track:Keys"}, "is selected",
                   [](const Part& part) { return part.selected; });
    int last = 0;
    for (const char* const name : {"Drums", "Kick", "Breaks", "Bass"}) {
        CAPTURE(name);
        const Part head = app.part({"Timeline", std::string("track:") + name});
        CHECK(head.y > last);
        last = head.y;
        CHECK(app.shows({"Timeline", std::string("slider:") + name + " volume"}));
    }
    CHECK_FALSE(app.shows({"Grid", "slot:Keys, 1"}));
    CHECK_FALSE(app.shows({"Mixer", "Keys mute"}));
    CHECK(app.shows({"Mixer", "slider:Main volume"}));
    CHECK(app.shows({"Grid", "track:Main"}));
    CHECK(app.shows({"component:Chain"}));

    // Mute in a row is the strip's.
    app.click({"Timeline", "button:Keys mute"});
    wait_on(app, {"Timeline", "button:Keys mute"});
    app.press("ctrl+t");
    wait_on(app, grid_shown);
    wait_on(app, {"Mixer", "button:Keys mute"});
    CHECK(app.shows({"Grid", "slot:Keys, 1"}));
    app.pick_from_menu({"Edit", "Undo Mute Track"});

    // Remembered on the computer.
    app.pick_from_menu({"View", "Timeline"});
    wait_on(app, timeline_shown);
    app.pick_from_menu({"File", "Save"});
    app.press("ctrl+q");
    app.restart_after_quit();
    wait_on(app, timeline_shown);
    app.wait_for({"Timeline", "track:Audio 1"});
    app.click(grid_shown);
    app.wait_for({"Grid", "slot:Audio 1, 1"});
}

TEST_CASE("Rows select, rename, fold and mix, and are made higher", "[ui][UI-121]")
{
    AppWindow app(with_song());
    open_song(app);
    const auto selected = [](const Part& part) { return part.selected; };
    app.click({"Timeline", "track:Pad"});
    app.wait_until({"Timeline", "track:Pad"}, "is selected", selected);
    app.click(clip("Stabs"));
    app.wait_until({"Timeline", "track:Keys"}, "is selected", selected);

    app.double_click({"Timeline", "track:Keys"});
    app.enter({"Timeline", "editor:Name"}, "Piano");
    app.wait_for({"Timeline", "track:Piano"});
    app.right_click({"Timeline", "track:Piano"});
    app.pick({"Rename track..."});
    app.enter({"Timeline", "editor:Name"}, "Keys");
    app.wait_for({"Timeline", "track:Keys"});

    app.set({"Timeline", "slider:Bass volume"}, "-12");
    app.press("ctrl+t");
    app.wait_value({"Mixer", "slider:Bass volume"}, "-12.0 dB");
    app.press("ctrl+t");
    app.click({"Timeline", "button:Bass solo"});
    wait_on(app, {"Timeline", "button:Bass solo"});

    // A Group folds from its triangle.
    app.click_at({"Timeline", "track:Drums"}, {8, 10});
    app.wait_gone({"Timeline", "track:Kick"});
    app.click_at({"Timeline", "track:Drums"}, {8, 10});
    app.wait_for({"Timeline", "track:Kick"});

    // One row, by the lower edge of its head; and all of them.
    const auto pitch = [&app] {
        return app.part({"Timeline", "track:Kick"}).y - app.part({"Timeline", "track:Drums"}).y;
    };
    REQUIRE(pitch() == 50);
    const Part head = app.part({"Timeline", "track:Drums"});
    app.drag_at({"Timeline", "component:Tracks"}, {60, 47}, {60, 77});
    CHECK(head.y == app.part({"Timeline", "track:Drums"}).y);
    CHECK(pitch() == 80);
    CHECK(app.part({"Timeline", "track:Breaks"}).y - app.part({"Timeline", "track:Kick"}).y == 50);
    app.set({"Timeline", "slider:Row height"}, "20");
    app.wait_until("all rows are as high", [&] { return pitch() == 70; });
}

TEST_CASE("The clips of the Timeline show what they are", "[ui][UI-122]")
{
    AppWindow app(with_song());
    open_song(app);
    CHECK(app.value(clip("Root")) == "notes, at 1.1.1");
    CHECK(app.value(clip("Chords")) == "notes, off, at 9.1.1");
    const Part root = app.part(clip("Root"));
    const Part chords = app.part(clip("Chords"));
    CHECK(root.width == 4 * chords.width + 3); // sixteen bars and four, each a point short
    CHECK(root.colour == "D9A584");
    // Far out, a clip can still be seen.
    for (int n = 0; n < 16; ++n) {
        app.press("ctrl+minus");
    }
    app.wait_until(clip("Stabs"), "is as narrow as it gets",
                   [](const Part& part) { return part.width >= 3 && part.width <= 4; });
}

TEST_CASE("A click on the ruler and a typed position go there", "[ui][UI-124][sound]")
{
    AppWindow app(with_song(0, true));
    open_song(app);
    app.click_at(ruler, at_bar(app, 9));
    app.wait_value(position, "9.1.1");
    app.double_click(position);
    app.enter({"Transport", "editor:Position"}, "5.3");
    app.wait_value(position, "5.3.1");
    // What is no position changes nothing.
    app.double_click(position);
    app.enter({"Transport", "editor:Position"}, "soon");
    app.wait_value(position, "5.3.1");

    app.click(ruler);
    app.click_at(ruler, at_bar(app, 5));
    app.wait_value(position, "5.1.1");
    app.press("right");
    app.wait_value(position, "6.1.1");
    app.press("shift+left");
    app.wait_value(position, "5.4.1");
    app.press("left");
    app.wait_value(position, "5.1.1");

    app.choose({"Timeline", "choice:What the ruler counts"}, "Time");
    app.wait_for({"Timeline", "mark:0:30"});
    app.choose({"Timeline", "choice:What the ruler counts"}, "Bars");
    app.wait_gone({"Timeline", "mark:0:30"});
    // It plays from there, and the clip under it lights.
    app.click({"Transport", "button:Play"});
    wait_on(app, clip("Stabs"));
}

TEST_CASE("The loop range is dragged, switched and undone", "[ui][UI-124][TR-18]")
{
    AppWindow app(with_song());
    open_song(app);
    CHECK(app.value(loop) == "1.1.1 to 5.1.1");
    app.drag(loop, 96, 0); // four bars
    app.wait_value(loop, "5.1.1 to 9.1.1");
    app.drag({"Timeline", "loop end:End of the loop"}, 96, 0);
    app.wait_value(loop, "5.1.1 to 13.1.1");
    app.drag({"Timeline", "loop start:Start of the loop"}, -96, 0);
    app.wait_value(loop, "1.1.1 to 13.1.1");
    app.press("ctrl+z");
    app.wait_value(loop, "5.1.1 to 13.1.1");

    app.click({"Timeline", "button:Loop"});
    wait_on(app, loop);
    // With the keys: down from the position to the range.
    app.click(ruler);
    app.press("down");
    app.press("right");
    app.wait_value(loop, "6.1.1 to 14.1.1");

    app.click({"Transport", "button:Lock"});
    wait_on(app, {"Transport", "button:Lock"});
    app.press("right");
    app.wait_until({"Status bar", "Message"}, "says why", [](const Part& part) {
        return part.value.find("Lock is on") != std::string::npos;
    });
    CHECK(app.value(loop) == "6.1.1 to 14.1.1");
    app.click({"Timeline", "button:Loop"}); // is part of playing
    wait_off(app, loop);
}

TEST_CASE("The Timeline is zoomed and scrolled, and the Project's view is remembered",
          "[ui][UI-125]")
{
    AppWindow app(with_song());
    open_song(app);
    const Part before = app.part(clip("Chords"));
    const Part clips = app.part({"Timeline", "component:Clips"});
    // Around the pointer: what is under it stays.
    app.scroll_at({"Timeline", "component:Clips"}, {before.x - clips.x, 8}, 1, "ctrl");
    app.wait_until(clip("Chords"), "is wider",
                   [&](const Part& part) { return part.width > before.width + 5; });
    CHECK(std::abs(app.part(clip("Chords")).x - before.x) <= 1);
    app.scroll_at({"Timeline", "component:Clips"}, {300, 8}, -1, "shift");
    app.wait_until(clip("Chords"), "is further left",
                   [&](const Part& part) { return part.x < before.x - 20; });

    app.click({"Timeline", "button:Show all"});
    app.wait_until(clip("Root"), "is all in sight", [&](const Part& part) {
        return part.x >= clips.x && part.width > clips.width * 9 / 10;
    });
    app.press("ctrl+equal");
    app.wait_until(clip("Chords"), "is out of the middle", [&](const Part& part) {
        return part.width > clips.width / 4 + 10;
    });
    const int once = app.part(clip("Stabs")).width;
    app.pick_from_menu({"View", "Zoom In"});
    app.wait_until(clip("Stabs"), "is wider still",
                   [once](const Part& part) { return part.width > once; });
    app.pick_from_menu({"View", "Zoom Out"});
    app.pick_from_menu({"View", "Show Whole Timeline"});
    app.wait_until(clip("Root"), "is all in sight again", [&](const Part& part) {
        return part.x >= clips.x && part.width > clips.width * 9 / 10;
    });
    const int wide = app.part(clip("Chords")).width;

    app.press("ctrl+q");
    app.restart_after_quit();
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.wait_until(clip("Chords"), "is as wide as it was",
                   [wide](const Part& part) { return part.width == wide; });
}

TEST_CASE("Follow keeps the position in sight, and waits while the user looks elsewhere",
          "[ui][UI-125][sound]")
{
    AppWindow app(with_song(0, true));
    open_song(app);
    const Path follow{"Timeline", "button:Follow"};
    CHECK(app.part(follow).on);
    // Near the right edge, zoomed in: the position leaves the view soon.
    app.set({"Transport", "slider:Tempo"}, "300");
    for (int n = 0; n < 5; ++n) {
        app.press("ctrl+equal");
    }
    const auto first_bar = [&app] {
        for (const Part& part : app.look().find({"Timeline", "mark:"})) {
            return part.name;
        }
        return std::string();
    };
    CHECK(first_bar() == "1");
    app.click({"Transport", "button:Play"});
    app.wait_until("the view has moved on", [&] { return first_bar() != "1"; });
    // To the start again: it waits, until a click.
    app.scroll_at({"Timeline", "component:Clips"}, {300, 8}, 40, "shift");
    wait_off(app, follow);
    CHECK(first_bar() == "1");
    app.click(follow);
    wait_on(app, follow);
    app.wait_until("the view is with it again", [&] { return first_bar() != "1"; });
    app.click(follow);
    wait_off(app, follow);
}

TEST_CASE("In the smallest window four rows are in sight, and any is brought there",
          "[ui][UI-128][UI-131][UI-135]")
{
    AppWindow app(with_song(20));
    open_song(app);
    app.resize_window("Song - Evenflow", {1280, 720});
    const Path last{"Timeline", "track:More 20"};
    app.wait_until("the window is small", [&] {
        return app.part({"Timeline", "component:Clips"}).width < 800;
    });
    CHECK(app.part({"Timeline", "component:Clips"}).height >= 4 * 50 - 2);
    CHECK(app.shows(ruler));
    CHECK_FALSE(app.shows(last));
    // The strip of all tracks brings a row into sight; so does the wheel.
    app.click({"Grid", "component:All tracks", "block:More 20"});
    app.wait_until(last, "is selected", [](const Part& part) { return part.selected; });
    CHECK_FALSE(app.shows({"Timeline", "track:Drums"}));
    app.scroll({"Timeline", "component:Clips"}, 80);
    app.wait_for({"Timeline", "track:Drums"});

    app.resize_window("Song - Evenflow", {1440, 800});
    app.click({"Transport", "button:Perform"});
    app.wait_until("the rows are large", [&] {
        return app.part({"Timeline", "track:Kick"}).y - app.part({"Timeline", "track:Drums"}).y
               == 76;
    });
}

TEST_CASE("What only the Grid shows is not changed from the Timeline", "[ui][UI-120]")
{
    AppWindow app(with_song());
    open_song(app);
    app.press("ctrl+t");
    app.click_at({"Grid", "slot:Keys, 1"}, {60, 10});
    app.press("ctrl+t");
    app.wait_for({"Timeline", "track:Keys"});
    app.press("delete");
    app.press("ctrl+t");
    app.wait_until({"Grid", "slot:Keys, 1"}, "still has its clip",
                   [](const Part& part) { return !part.value.empty(); });
    // Find goes to a clip of the Grid there.
    app.press("ctrl+t");
    app.press("ctrl+f");
    app.type("Verse");
    app.press("return");
    app.wait_for({"Grid", "slot:Keys, 2  Verse"});
}

TEST_CASE("The Timeline keeps up with 2000 clips", "[ui][UI-23][UI-125][serial]")
{
#ifdef NDEBUG
    constexpr std::chrono::milliseconds frame{50};
#else
    constexpr std::chrono::milliseconds frame{3000}; // a debug build only has to keep up
#endif
    AppWindow app({.sound = true, .prepare = [](const AppWindow& window) {
                       write_long_song(window.home() / "Song");
                   }});
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.wait_for({"Grid", "track:Track 1"});
    app.press("ctrl+t");
    app.wait_for({"Timeline", "track:Track 1"});
    app.click({"Transport", "button:Play"});
    // As in "The window keeps up": a description comes between two frames.
    const auto measure = [&](const char* what, const auto& move) {
        INFO(what);
        std::vector<std::chrono::steady_clock::duration> waits;
        for (int n = 0; n < 60; ++n) {
            const auto asked = std::chrono::steady_clock::now();
            move(n); // which ends once the app has dealt with it
            REQUIRE_FALSE(app.look_now().parts().empty());
            waits.push_back(std::chrono::steady_clock::now() - asked);
            std::this_thread::sleep_for(std::chrono::milliseconds(7));
        }
        std::ranges::sort(waits);
        const auto in_ms = [](auto wait) {
            return std::chrono::duration<double, std::milli>(wait).count();
        };
        INFO("median " << in_ms(waits[30]) << " ms, longest " << in_ms(waits.back()) << " ms");
        CHECK(waits[56] < frame);
    };
    const Part clips = app.part({"Timeline", "component:Clips"});
    const auto turned = [&](int up, const char* held) {
        return [&app, &clips, up, held](int n) {
            app.scroll_at({clips.x + 300, clips.y + 100}, n % 20 < 10 ? up : -up, held);
        };
    };
    measure("Playing", [](int) {});
    measure("Scrolled sideways", turned(-1, "shift"));
    measure("Scrolled down", turned(-1, ""));
    app.click({"Timeline", "button:Show all"});
    measure("The whole of it", [](int) {});
    measure("Zoomed", turned(1, "ctrl"));
}

TEST_CASE("A launched clip takes its track to the Grid, and Back to Timeline brings it back",
          "[ui][UI-123][UI-128][sound]")
{
    AppWindow app(with_song(0, true));
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    const Path on_timeline{"Grid", "timeline:Bass"};
    app.wait_until(on_timeline, "is there", [](const Part&) { return true; });
    const Path all_back{"button:All back to Timeline"};
    const Path back{"Grid", "button:Back to Timeline: Bass"};
    CHECK_FALSE(app.shows(all_back));
    CHECK_FALSE(app.shows(back));
    app.click({"Transport", "button:Play"});
    app.wait_value(on_timeline, "Root");
    // The strip of all tracks shows what plays from the Timeline.
    wait_on(app, {"All tracks", "block:Bass"});

    // Launched, it leaves the Timeline at the boundary.
    app.click_at({"Grid", "slot:Bass, 1"}, {10, 10});
    app.wait_for(back);
    app.wait_for(all_back);
    CHECK_FALSE(app.shows(on_timeline));
    app.press("ctrl+t");
    const Path head{"Timeline", "track:Bass"};
    app.wait_value(head, "with the Grid, plays Root");
    CHECK(app.value(clip("Root")) == "notes, waits, as its track is with the Grid, at 1.1.1");
    CHECK_FALSE(app.part(clip("Root")).on);
    CHECK(app.shows(all_back));

    // And comes back at the next one.
    app.click({"Timeline", "button:Back to Timeline: Bass"});
    app.wait_until(clip("Root"), "plays", [](const Part& part) { return part.on; });
    app.wait_gone(all_back);
    app.wait_gone({"Timeline", "button:Back to Timeline: Bass"});
    CHECK(app.value(head).empty());
}

TEST_CASE("All tracks go back to the Timeline together, or those that are selected",
          "[ui][UI-123][GRID-63][sound]")
{
    AppWindow app(with_song(0, true));
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.wait_for({"Grid", "timeline:Bass"});
    const Path bass{"Grid", "button:Back to Timeline: Bass"};
    const Path keys{"Grid", "button:Back to Timeline: Keys"};
    const Path kick{"Grid", "button:Back to Timeline: Kick"};
    launch(app, {"Grid", "scene:1"});
    app.wait_for(kick);
    app.wait_for(keys);
    // Stopped, it happens at once.
    app.click({"Transport", "button:Stop"});
    app.right_click({"Grid", "track:Drums"});
    app.pick({"Back to Timeline"});
    app.wait_gone(kick);
    CHECK(app.shows(bass));
    app.click(bass);
    app.wait_gone(bass);
    CHECK(app.shows(keys));
    app.click({"button:All back to Timeline"});
    app.wait_gone(keys);
    CHECK_FALSE(app.shows({"button:All back to Timeline"}));

    launch(app, {"Grid", "scene:1"});
    app.wait_for(keys);
    app.click({"Transport", "button:Stop"});
    app.pick_from_menu({"Edit", "Launching", "All Back to Timeline"});
    app.wait_gone(keys);

    // The menu launches as the Return key does.
    app.pick_from_menu({"Edit", "Launching", "Launch Selection"});
    app.wait_for(keys);
}

TEST_CASE("A fader follows its Lane, is taken over from it by hand, and given back",
          "[ui][AUT-10][MOD-26][sound]")
{
    AppWindow app({.sound = true, .prepare = [](const AppWindow& window) {
                       const auto folder = window.home() / "Song";
                       write_song(folder);
                       evenflow::engine::Project project = evenflow::engine::open_project(folder);
                       const auto kick = std::ranges::find(project.tracks(), "Kick",
                                                           &evenflow::engine::Track::name);
                       project.set_automation(
                           evenflow::engine::TrackVolumeDestination{kick->id},
                           {{.tick = 0, .value = -20.0}});
                       evenflow::engine::save_project(project);
                   }});
    open_song(app);
    app.press("ctrl+t"); // the Grid, with the mixer
    const Path volume{"Mixer", "slider:Kick volume"};
    app.wait_value(volume, "-20.0 dB");
    app.set(volume, "-6");
    const Path release{"Mixer", "Release automation"};
    app.wait_for(release);
    app.wait_value(volume, "-6.0 dB");
    app.wait_for({"Release all"});
    app.click(release);
    app.wait_gone(release);
    app.wait_value(volume, "-20.0 dB");
    app.set(volume, "-6");
    app.click({"Release all"});
    app.wait_gone(release);
    app.wait_value(volume, "-20.0 dB");
}
