// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Perform and Build, the two layouts of the window (UI-51, UI-52, UI-100 to UI-104).

#include "material.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

TEST_CASE("Perform enlarges the Grid, and is there again after a restart",
          "[ui][UI-51][UI-52][UI-100]")
{
    AppWindow app;
    const Path slot{"Grid", "slot:Audio 1, 1"};
    const Path perform{"Transport", "button:Perform"};
    const Path build{"Transport", "button:Build"};
    CHECK(app.part(build).on); // the first time
    const int small = app.part(slot).height;
    app.click({"Mixer", "Show all rows"});
    CHECK(app.shows({"Mixer", "Audio 1 pan"}));

    app.click(perform);
    wait_on(app, perform);
    CHECK_FALSE(app.part(build).on);
    CHECK(app.part(slot).height >= small + 16);
    // The strips have level, Mute and Solo, under their columns.
    CHECK_FALSE(app.shows({"Mixer", "Audio 1 pan"}));
    CHECK(app.shows({"Mixer", "slider:Audio 1 volume"}));
    CHECK(app.shows({"Mixer", "button:Audio 1 solo"}));
    const Part head = app.part({"Grid", "track:Audio 1"});
    const Part mute = app.part({"Mixer", "button:Audio 1 mute"});
    CHECK(mute.x >= head.x);
    CHECK(mute.x < head.x + head.width);
    CHECK(app.shows({"Grid", "button:Stop all clips"}));
    CHECK(app.shows({"Grid", "button:Cancel waiting"}));

    app.press("ctrl+q");
    app.restart_after_quit();
    wait_on(app, perform);
    app.pick_from_menu({"View", "Build"});
    wait_on(app, build);
    CHECK(app.part(slot).height == small);
    CHECK(app.shows({"Mixer", "Audio 1 pan"})); // as it was left
    app.pick_from_menu({"View", "Perform"});
    wait_on(app, perform);
}

TEST_CASE("Changing the layout leaves what plays, waits and is selected, and Lock",
          "[ui][UI-52][UI-101][UI-111][acceptance][scenario-27][sound]")
{
    AppWindow app{{.sound = true}};
    add_midi_track(app);
    for (const char* const scene : {"1", "2"}) {
        app.right_click({"Grid", std::string("slot:MIDI 1, ") + scene});
        app.pick({"New MIDI clip"});
        app.wait_until({"Grid", std::string("slot:MIDI 1, ") + scene}, "has a clip",
                       [](const Part& part) { return !part.value.empty(); });
    }
    // The second clip has to wait until the end of the test, however slow the computer is.
    app.set({"Transport", "slider:Tempo"}, "20");
    app.choose({"Transport", "choice:Launch quantization"}, "8 bars");
    launch(app, {"Grid", "slot:MIDI 1, 1"});
    wait_on(app, {"Grid", "slot:MIDI 1, 1"});
    launch(app, {"Grid", "slot:MIDI 1, 2"});
    const auto waits = [](const Part& part) { return part.pending; };
    app.wait_until({"Grid", "slot:MIDI 1, 2"}, "waits", waits);
    // A control held by hand.
    add_source(app, "LFO", "LFO 1");
    app.click({"component:CV", "button:Map LFO 1"});
    app.click({"Mixer", "Map MIDI 1 volume"});
    const std::string mapped = "MIDI 1: Volume as a Range";
    show_source(app);
    const Path range{"component:CV", mapped};
    app.wait_for(range);
    app.click(range);
    wait_on(app, range);
    app.set({"Mixer", "slider:MIDI 1 volume"}, "-12");
    app.wait_for({"Mixer", "Release L1"});

    app.click({"Transport", "button:Lock"});
    wait_on(app, {"Transport", "button:Lock"});
    const bool selected = app.part({"Grid", "slot:MIDI 1, 2"}).selected;

    for (const char* const layout : {"button:Perform", "button:Build", "button:Perform"}) {
        CAPTURE(layout);
        app.click({"Transport", layout});
        wait_on(app, {"Transport", layout});
        CHECK(app.part({"Grid", "slot:MIDI 1, 1"}).on);
        CHECK(app.part({"Grid", "slot:MIDI 1, 2"}).pending);
        CHECK(app.part({"Grid", "slot:MIDI 1, 2"}).selected == selected);
        CHECK(app.part({"Transport", "button:Lock"}).on);
        CHECK(app.part({"Transport", "button:Play"}).on);
        CHECK(app.shows({"Mixer", "Release L1"}));
        CHECK(app.value({"Mixer", "slider:MIDI 1 volume"}) == "-12.0 dB");
    }
    CHECK(app.shows({"Grid", "next change:MIDI 1: MIDI clip"}));
}

TEST_CASE("Perform shows where each CV output is within its span", "[ui][UI-102][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_cv_outputs}};
    app.click({"Grid", "track:Audio 1"});
    widen(app);
    // Two devices on one output add up.
    for (const char* const device : {"CV level 1", "CV level 2"}) {
        const std::string card = std::string("component:") + device;
        app.click({"Chain", "+ Device"});
        app.pick({"CV level"});
        app.wait_for({"Chain", card, "Output"});
        app.click({"Chain", card, "Output"});
        app.pick({"CV 3"});
        app.wait_value({"Chain", card, "Output"}, "CV 3");
    }
    // The levels are set in Build, where the cards are.
    const auto set_level = [&app](const std::string& device, const std::string& level) {
        app.click({"Transport", "button:Build"});
        wait_on(app, {"Transport", "button:Build"});
        app.set({"Chain", "component:" + device, "slider:Level"}, level);
        app.click({"Transport", "button:Perform"});
        wait_on(app, {"Transport", "button:Perform"});
    };
    app.click({"Transport", "button:Perform"});
    wait_on(app, {"Transport", "button:Perform"});
    const Path volts{"Left panel", "CV 3 CV 3"};
    const Path place{"Left panel", "CV 3 place"};
    app.wait_value(volts, "0.00 V");
    app.wait_value(place, "0% of the span");
    set_level("CV level 1", "-5");
    app.wait_value(volts, "-5.00 V");
    app.wait_value(place, "-50% of the span");
    set_level("CV level 1", "8");
    set_level("CV level 2", "8");
    app.wait_value(volts, "10.00 V, clipping");
    app.wait_value(place, "100% of the span");
}

TEST_CASE("Controls are chosen for Perform with a right-click, and played there",
          "[ui][UI-103][PRJ-43]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "Track"}, "Audio 1");
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    const std::string settings = "component:Effect 1 settings";
    app.wait_for({"Chain", settings, "slider:Feedback"});
    // A slider, a switch, a list, and what is on the strip.
    for (const Path& control :
         {Path{"Chain", settings, "slider:Feedback"}, Path{"Chain", settings, "toggle:Freeze"},
          Path{"Chain", settings, "choice:Left Note"}, Path{"Mixer", "slider:Audio 1 volume"},
          Path{"Mixer", "button:Audio 1 mute"}}) {
        app.right_click(control);
        app.pick({"Show in Perform"});
    }
    CHECK_FALSE(app.part({"Mixer", "button:Audio 1 mute"}).on); // the right button is not a click

    app.click({"Transport", "button:Perform"});
    const Path feedback{"Perform", "slider:Feedback"};
    app.wait_for(feedback);
    CHECK_FALSE(app.shows({"component:Chain"}));
    const Path volume{"Perform", "slider:Volume"};
    const Path mute{"Perform", "button:Mute"};
    const Path note{"Perform", "button:Left Note"};
    CHECK(app.part(feedback).x < app.part(volume).x); // as they were chosen
    CHECK(app.part(feedback).height >= 46);

    app.set(feedback, "62");
    app.wait_value(feedback, "62%");
    app.drag(volume, -40, 0);
    app.wait_until({"Mixer", "slider:Audio 1 volume"}, "follows",
                   [](const Part& part) { return part.value != "0.0 dB"; });
    app.click(mute);
    wait_on(app, {"Mixer", "button:Audio 1 mute"});
    app.click(note);
    app.pick({"1/2"});
    app.wait_value(note, "1/2");

    // Its own menu takes it out, and that is undone.
    app.right_click(feedback);
    app.pick({"Show in Perform"});
    app.wait_gone(feedback);
    app.press("ctrl+z");
    app.wait_value(feedback, "62%");

    // Another track shows its own, here none.
    app.click({"Grid", "track:Main"});
    app.wait_gone(feedback);
    app.wait_value({"Perform", "Track in Perform"}, "Main");
    app.click({"Grid", "track:Audio 1"});
    app.wait_for(feedback);

    // They are mapped there too: the Source picked in Build waits.
    app.click({"Transport", "button:Build"});
    add_source(app, "LFO", "LFO 1");
    app.click({"component:CV", "button:Map LFO 1"});
    app.click({"Transport", "button:Perform"});
    app.click({"Perform", "Map Feedback"});
    app.wait_gone({"Perform", "Map Feedback"});
    app.pick_from_menu({"Edit", "Undo Map Modulation"});
}

TEST_CASE("The Macros of the first Stack are in Perform, and more rows as it is made taller",
          "[ui][UI-103]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "Track"}, "Audio 1");
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    app.wait_for({"Chain", "slider:Macro 1 value"});
    // A Source that waits maps to the tiles as to every control.
    add_source(app, "LFO", "LFO 1");
    app.click({"Transport", "button:Perform"});
    app.wait_for({"Perform", "slider:Macro 8"});
    app.click({"Left panel", listed("LFO 1").back()});
    const Part first = app.part({"Perform", "slider:Macro 1"});
    CHECK(app.part({"Perform", "slider:Macro 8"}).y == first.y);
    app.right_click({"Mixer", "slider:Audio 1 volume"});
    app.pick({"Show in Perform"});
    app.wait_for({"Perform", "slider:Volume"});
    CHECK(app.part({"Perform", "slider:Volume"}).y > first.y);

    // Dragged down, it has one row and says what is left; Build keeps its own height.
    app.drag({"Lower area", "Height of the lower area"}, 0, 300);
    app.wait_value({"Lower area", "More in Perform"}, "1 more: drag this edge up");
    CHECK_FALSE(app.shows({"Perform", "slider:Volume"}));
    app.click({"Transport", "button:Build"});
    wait_on(app, {"Transport", "button:Build"});
    CHECK(app.part({"Lower area"}).height > 250);
}

TEST_CASE("Devices are switched, frozen and cleared one by one in Perform",
          "[ui][UI-104][sound]")
{
    AppWindow app{{.sound = true}};
    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 2");
    app.choose({"Transport", "choice:Launch quantization"}, "None");
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "Track"}, "Audio 1");
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Utility");
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, "Delay");
    app.set({"Chain", "component:Effect 2 settings", "slider:Feedback"}, "100");

    app.click({"Transport", "button:Perform"});
    app.click({"Lower area", "button:Show the Devices"});
    const Path utility{"Perform", "button:Utility on"};
    const Path freeze{"Perform", "button:Delay Freeze"};
    wait_on(app, utility);
    CHECK_FALSE(app.shows({"Perform", "button:Utility Freeze"}));
    app.click(utility);
    wait_off(app, utility);
    app.click(freeze);
    wait_on(app, freeze);
    app.click(freeze);
    wait_off(app, freeze);
    app.click(utility);
    wait_on(app, utility);

    const Path level{"Mixer", "Audio 1 level", "meter:Peak"};
    const auto sounds = [](const Part& part) { return part.value != "silent"; };
    const auto is_silent = [](const Part& part) { return part.value == "silent"; };
    for (const Path& clear : {Path{"Perform", "button:Delay Clear"},
                              Path{"Lower area", "button:Clear sound of the track"}}) {
        CAPTURE(clear.back());
        launch(app, {"Grid", "slot:Audio 1, 2"});
        app.wait_until(level, "shows the tone", sounds);
        app.click({"Grid", "Stop Audio 1"});
        app.wait_until({"Grid", "slot:Audio 1, 2"}, "has stopped",
                       [](const Part& part) { return !part.on; });
        app.click({"Perform", "button:Utility Clear"}); // which holds nothing
        app.wait_until(level, "still sounds", sounds);
        app.click(clear);
        app.wait_until(level, "is silent", is_silent);
    }
    app.click({"Lower area", "button:Show the controls"});
    app.wait_gone(utility);
}

TEST_CASE("What still sounds is listed in Perform, and cleared there", "[ui][UI-105][sound]")
{
    AppWindow app{{.sound = true}};
    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 2");
    app.choose({"Transport", "choice:Launch quantization"}, "None");
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "Track"}, "Audio 1");
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    const Path feedback{"Chain", "component:Effect 1 settings", "slider:Feedback"};
    app.set(feedback, "110");
    app.click({"Transport", "button:Perform"});

    // A delay that never ends is there also before anything has sounded in it.
    const Path row{"Still sounding", "still sounding:Audio 1"};
    app.wait_value(row, "Delay, 110% feedback");
    app.click({"Transport", "button:Build"});
    app.wait_gone(row);
    app.set(feedback, "95");
    app.click({"Transport", "button:Perform"});
    wait_on(app, {"Transport", "button:Perform"});
    app.wait_gone(row);
    CHECK_FALSE(app.shows({"Still sounding"}));

    launch(app, {"Grid", "slot:Audio 1, 2"});
    const Path level{"Mixer", "Audio 1 level", "meter:Peak"};
    app.wait_until(level, "shows the tone", [](const Part& part) { return part.value != "silent"; });
    CHECK_FALSE(app.shows(row));
    app.click({"Grid", "Stop Audio 1"});
    app.wait_value(row, "rings out");
    app.click({"Still sounding", "button:Clear sound of Audio 1"});
    app.wait_gone(row);
    app.wait_until(level, "is silent", [](const Part& part) { return part.value == "silent"; });
}

TEST_CASE("Perform has larger rows in the Timeline, six in sight, and no lanes", "[ui][UI-131]")
{
    AppWindow app({.prepare = [](const AppWindow& starts) {
        write_song(starts.home() / "Song", 6);
    }});
    open_song(app);
    app.resize_window("Song - Evenflow", {1440, 800});
    app.click({"Timeline", "track:Kick"});
    app.press("ctrl+t");
    app.right_click({"Mixer", "slider:Kick volume"});
    app.pick({"Show Automation"});
    const Path lane{"Timeline", "lane:Volume"};
    app.wait_for(lane);
    const int small = app.part({"Timeline", "track:Kick"}).height;

    app.click({"Transport", "button:Perform"});
    app.wait_gone(lane);
    const Part kick = app.part({"Timeline", "track:Kick"});
    CHECK(kick.height > small + 8);
    const Part clips = app.part({"Timeline", "component:Clips"});
    const Part below = app.part({"Timeline", "track:Breaks"});
    CHECK(clips.height >= 6 * (below.y - kick.y) - 2);

    // A click and the keys do what they do in Build.
    app.click({"Timeline", "clip:Stabs"});
    app.wait_until({"Timeline", "track:Keys"}, "is selected",
                   [](const Part& part) { return part.selected; });
    app.press("delete");
    app.wait_gone({"Timeline", "clip:Stabs"});
    app.press("ctrl+z");
    app.wait_for({"Timeline", "clip:Stabs"});
    app.click({"Transport", "button:Build"});
    app.wait_for(lane); // as it was
}
