// SPDX-License-Identifier: AGPL-3.0-or-later

// The mixer's strips (MIX-1 to MIX-7, UI-3).

#include "material.hpp"
#include "steps.hpp"

#include <evenflow/app/audio_settings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>

using namespace evenflow::test::ui;

namespace {

// Four outputs: the first two, which Main takes, and a pair named Cue. And three inputs: a
// pair named Field, and In 3.
void offer_cue(const AppWindow& app)
{
    evenflow::app::AudioSettings settings;
    settings.outputs.set_count(4, "Out");
    REQUIRE(settings.outputs.make_pair(2, 3, "Cue"));
    settings.inputs = evenflow::app::ChannelLayout("In", 3);
    REQUIRE(settings.inputs.make_pair(0, 1, "Field"));
    REQUIRE(evenflow::app::save_audio_settings(app.settings() / "audio.conf", settings));
}

// The same outputs, the second pair being the cue output.
void take_cue(const AppWindow& app)
{
    evenflow::app::AudioSettings settings;
    settings.outputs.set_count(4, "Out");
    REQUIRE(settings.outputs.make_pair(2, 3, "Phones"));
    settings.cue_output = {2, 3};
    REQUIRE(evenflow::app::save_audio_settings(app.settings() / "audio.conf", settings));
}

} // namespace

TEST_CASE("A strip's volume and pan are typed, dragged and reset", "[ui][MIX-1][MIX-2]")
{
    AppWindow app;
    heighten(app);
    for (const char* strip : {"Audio 1 volume", "Main volume"}) {
        INFO(strip);
        const Path volume{"Mixer", std::string{"slider:"} + strip};
        app.set(volume, "-6");
        app.wait_value(volume, "-6.0 dB");
        app.set(volume, "40");
        app.wait_value(volume, "6.0 dB");
        app.drag_at(volume, {14, 40}, {14, 250}); // 200 pixels are all of it
        app.wait_value(volume, "-inf dB");
        // The whole drag is one step.
        app.press("ctrl+z");
        app.wait_value(volume, "6.0 dB");
        app.double_click_at(volume, {14, 40});
        app.wait_value(volume, "0.0 dB");
    }

    const Path pan{"Mixer", "slider:Audio 1 pan"};
    app.set(pan, "-30");
    app.wait_value(pan, "-30%");
    app.drag_at(pan, {15, 12}, {75, 12});
    app.wait_value(pan, "30%");
    app.double_click_at(pan, {30, 12});
    app.wait_value(pan, "0%");

    // Escape leaves it as it was.
    app.right_click(pan);
    app.pick({"Type a value..."});
    app.wait_until({"Mixer", "slider:Audio 1 pan", "editor:Value"}, "has the keyboard",
                   [](const Part& part) { return part.focused; });
    app.type("40");
    app.press("escape");
    app.wait_gone({"Mixer", "slider:Audio 1 pan", "editor:Value"});
    CHECK(app.value(pan) == "0%");
}

TEST_CASE("Mute and Solo work from the strips", "[ui][MIX-3][MIX-4]")
{
    AppWindow app;
    add_midi_track(app);
    const Path mute{"Mixer", "Audio 1 mute"};
    const Path solo_1{"Mixer", "Audio 1 solo"};
    const Path solo_2{"Mixer", "MIDI 1 solo"};
    app.click(mute);
    wait_on(app, mute);
    app.click(mute);
    wait_off(app, mute);

    app.click(solo_1);
    wait_on(app, solo_1);
    // One at a time, or several with Shift.
    app.click(solo_2);
    wait_on(app, solo_2);
    wait_off(app, solo_1);
    app.click(solo_1, "shift");
    wait_on(app, solo_1);
    wait_on(app, solo_2);
    app.click(solo_1, "shift");
    wait_off(app, solo_1);
    app.click(solo_2);
    wait_off(app, solo_2);
}

TEST_CASE("Solo makes a Return solo safe with Ctrl", "[ui][MIX-13]")
{
    AppWindow app;
    app.click({"Grid", "+ Track"});
    app.pick({"Add Return"});
    const Path track{"Mixer", "Audio 1 solo"};
    const Path solo{"Mixer", "Return 1 solo"};
    const auto safe = [](const Part& part) { return part.tip.starts_with("Solo safe"); };
    const auto not_safe = [&](const Part& part) { return !safe(part); };
    app.wait_until(solo, "is not solo safe", not_safe);
    app.click(solo, "ctrl");
    app.wait_until(solo, "is solo safe", safe);
    wait_off(app, solo);
    // Apart from being soloed.
    app.click(solo);
    wait_on(app, solo);
    app.click(track);
    wait_on(app, track);
    wait_off(app, solo);
    CHECK(safe(app.part(solo)));
    app.click(solo, "ctrl");
    app.wait_until(solo, "is not solo safe", not_safe);
    wait_on(app, track);
    // A track has no such thing: Ctrl changes nothing there.
    app.click(track, "ctrl");
    wait_off(app, track);
    CHECK_FALSE(safe(app.part(track)));
}

TEST_CASE("The meters show what plays, and keep a clip until it is cleared",
          "[ui][MIX-5][SIG-2][sound]")
{
    AppWindow app{{.sound = true}};
    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 1");
    const Path track{"Mixer", "Audio 1 level", "meter:Peak"};
    const Path main{"Mixer", "Main level", "meter:Peak"};
    CHECK(app.value(track) == "silent");
    app.choose({"Transport", "choice:Launch quantization"}, "None");
    launch(app, {"Grid", "slot:Audio 1, 1"});
    const auto sounds = [](const Part& part) { return part.value != "silent"; };
    app.wait_until(track, "shows the tone", sounds);
    app.wait_until(main, "shows the tone", sounds);
    CHECK_FALSE(app.part(main).on);

    // The tone is at -12 dB; its clip 18 dB louder goes above 0 dBFS.
    app.set({"component:Clip", "slider:Gain"}, "18");
    app.wait_until(track, "has clipped", is_on);
    app.wait_until(main, "has clipped", is_on);
    app.click({"Transport", "button:Stop"});
    app.wait_value(track, "silent");
    CHECK(app.part(track).on);
    app.click({"Mixer", "Audio 1 level"});
    wait_off(app, track);
    app.click({"Mixer", "Main level"});
    wait_off(app, main);
}

TEST_CASE("The strips follow the tracks", "[ui][UI-3]")
{
    AppWindow app;
    heighten(app);
    add_midi_track(app);
    app.set({"Mixer", "slider:MIDI 1 volume"}, "-3");
    app.right_click({"Grid", "track:MIDI 1"});
    app.pick({"Move left"});
    app.wait_until("the MIDI Track's strip is first", [&] {
        const Look now = app.look();
        const auto midi = now.find({"Mixer", "MIDI 1 volume"});
        const auto audio = now.find({"Mixer", "Audio 1 volume"});
        return midi.size() == 1 && audio.size() == 1 && midi[0].x < audio[0].x;
    });
    CHECK(app.value({"Mixer", "slider:MIDI 1 volume"}) == "-3.0 dB");
    app.right_click({"Grid", "track:MIDI 1"});
    app.pick({"Delete track"});
    app.wait_gone({"Mixer", "MIDI 1 volume"});

    // The wheel moves the strips and the Grid together.
    for (int n = 2; n <= 14; ++n) {
        app.click({"Grid", "+ Track"});
        app.pick({"Add Audio Track"});
        app.wait_for({"Grid", "track:Audio " + std::to_string(n)});
    }
    CHECK_FALSE(app.shows({"Grid", "track:Audio 1"}));
    app.scroll({"Mixer", "Audio 13 volume"}, 30, "shift");
    app.wait_for({"Mixer", "Audio 1 volume"});
    CHECK(app.shows({"Grid", "track:Audio 1"}));
}

TEST_CASE("The strips' Sends are set, made pre-fader, hidden and scrolled to",
          "[ui][SEND-2][SEND-3][SEND-4][UI-31][UI-75][UI-76]")
{
    AppWindow app;
    heighten(app);
    CHECK_FALSE(app.shows({"Mixer", "Hide sends"}));
    app.click({"Grid", "+ Track"});
    app.pick({"Add Return"});
    const Path send{"Mixer", "slider:Audio 1 send to Return 1"};
    app.wait_value(send, "-inf dB");
    app.wait_value({"Mixer", "slider:Return 1 send to Return 1"}, "-inf dB");
    app.set(send, "-6");
    app.wait_value(send, "-6.0 dB");
    app.drag_at(send, {10, 11}, {48, 11});
    app.wait_value(send, "0.0 dB");
    app.press("ctrl+z");
    app.wait_value(send, "-6.0 dB");
    app.double_click_at(send, {20, 11});
    app.wait_value(send, "-inf dB");

    const Path pre{"Mixer", "button:Audio 1 send to Return 1 pre-fader"};
    app.wait_value(pre, "Post");
    app.click(pre);
    app.wait_value(pre, "Pre");
    wait_on(app, pre);
    app.click(pre);
    app.wait_value(pre, "Post");
    wait_off(app, pre);

    app.click({"Mixer", "Hide sends"});
    app.wait_gone(send);
    app.wait_gone(pre);
    show_rows(app, "Sends");
    app.wait_for(send);

    // With more of them than there is room for, the rows scroll under the levels, and with
    // room for few there are none.
    for (int n = 2; n <= 6; ++n) {
        app.click({"Grid", "+ Track"});
        app.pick({"Add Return"});
        app.wait_for({"Grid", "track:Return " + std::to_string(n)});
    }
    const Path last{"Mixer", "slider:Audio 1 send to Return 6"};
    const Path pan{"Mixer", "slider:Audio 1 pan"};
    app.wait_for(last);
    app.resize_window("Untitled - Evenflow", {1280, 740});
    app.wait_gone(pan);
    CHECK_FALSE(app.shows(last));
    app.click({"Mixer", "Show all rows"});
    app.wait_for(pan);
    CHECK_FALSE(app.shows(last));
    app.scroll(pan, -20);
    app.wait_for(last);
    app.wait_gone(pan);
    CHECK(app.shows({"Mixer", "Audio 1 volume"}));
    // The wheel changes nothing that comes under the pointer.
    app.wait_value(last, "-inf dB");
    app.scroll(last, 20);
    app.wait_for(pan);
    app.wait_value(pan, "0%");
    // By its thumb: beside it, the bar goes on by pages for as long as the button is held.
    const Path bar{"Mixer", "scroll bar:Strips"};
    app.drag_at(bar, {5, 10}, {5, 210});
    app.wait_for(last);
    app.set(last, "-12");
    app.wait_value(last, "-12.0 dB");
    const Part marked = app.part(last);
    app.wait_until("the Send has the mark of the keys", [&] {
        return app.colour_at({marked.x - 4, marked.y + marked.height / 2}) == "f4e04d";
    });
    app.drag_at(bar, {5, app.part(bar).height - 10}, {5, -200});
    app.wait_for(pan);
    // Out of sight it has no mark over what is below the Mixer (UI-63).
    const Part mixer = app.part({"Mixer"});
    for (int y = mixer.y + mixer.height + 6; y < mixer.y + mixer.height + 160; y += 8) {
        INFO("at " << y);
        CHECK(app.colour_at({marked.x - 4, y}) != "f4e04d");
    }

    app.click({"Mixer", "Show all rows"});
    app.wait_gone(pan);
    CHECK_FALSE(app.shows({"Mixer", "scroll bar:Strips"}));
    CHECK(app.shows({"Mixer", "Audio 1 volume"}));
    CHECK(app.shows({"Mixer", "Audio 1 mute"}));
    CHECK(app.shows({"Mixer", "Audio 1 solo"}));
}

TEST_CASE("A strip's output is chosen and hidden", "[ui][TRK-20][UI-31]")
{
    AppWindow app{{.prepare = offer_cue}};
    heighten(app);
    const Path output{"Mixer", "choice:Audio 1 output"};
    app.wait_value(output, "Main");
    app.choose(output, "Cue");
    app.wait_value(output, "Cue");
    app.press("ctrl+z");
    app.wait_value(output, "Main");
    app.choose(output, "Sends only");
    app.wait_value(output, "Sends only");

    app.click({"Mixer", "Hide outputs"});
    app.wait_gone(output);
    show_rows(app, "Outputs");
    app.wait_for(output);
}

TEST_CASE("A strip's delay is set in ms or samples, and hidden", "[ui][TRK-30][UI-31]")
{
    AppWindow app;
    heighten(app);
    const Path delay{"Mixer", "slider:Audio 1 delay"};
    const Path unit{"Mixer", "button:Audio 1 delay unit"};
    // They start hidden.
    CHECK_FALSE(app.shows(delay));
    show_rows(app, "Delays");
    app.wait_value(delay, "0.0 ms");
    app.set(delay, "-12.5");
    app.wait_value(delay, "-12.5 ms");
    // The other unit keeps the time, at the device's rate.
    app.click(unit);
    app.wait_value(delay, "-600 smp");
    app.press("ctrl+z");
    app.wait_value(delay, "-12.5 ms");
    app.press("ctrl+z");
    app.wait_value(delay, "0.0 ms");

    app.click({"Mixer", "Hide delays"});
    app.wait_gone(delay);
    app.wait_gone(unit);
}

TEST_CASE("An Audio Track takes a hardware input, and shows it missing while the device lacks it",
          "[ui][TRK-31][TRK-32][TRK-34][UI-142][REC-13][LAT-8][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_cue}};
    heighten(app);
    const Path input{"Mixer", "choice:Audio 1 input"};
    const Path monitor{"Mixer", "button:Audio 1 input monitor"};
    app.wait_value(input, "No input");
    CHECK_FALSE(app.shows(monitor));
    app.choose(input, "In 3");
    app.wait_value(input, "In 3");
    app.wait_value(monitor, "Auto");
    app.click(monitor);
    app.pick({"On"});
    app.wait_value(monitor, "On");
    app.click(monitor);
    app.pick({"Placed as heard"});
    app.pick_from_menu({"Edit", "Undo Place Recordings"});
    const Path waits{"Mixer", "label:Audio 1 waits"};
    CHECK_FALSE(app.shows(waits));
    app.click({"Grid", "track:Main"});
    app.click({"Chain", "+ Device"});
    app.pick({"Compressor"});
    app.choose({"Chain", "component:Effect 1 settings", "choice:Look Ahead"}, "5 ms");
    app.wait_value(waits, "+5.0 ms");
    app.choose(input, "Field");
    app.wait_value(input, "Field");
    app.wait_value(monitor, "On");
    app.choose(input, "Main"); // which cannot be monitored
    app.wait_value(input, "Main");
    app.wait_gone(monitor);
    app.choose(input, "Field");
    app.wait_value(input, "Field");
    CHECK_FALSE(app.shows({"Mixer", "choice:Audio 1 input tap point"}));

    const auto settings = [](const std::string& part) { return Path{"window:Settings", part}; };
    app.pick_from_menu({"File", "Settings..."});
    app.click(settings("button:Audio"));
    app.enter(settings("editor:In 1+2 name"), "Room");
    app.click(settings("button:Apply"));
    app.wait_value(input, "Field (missing)");
}

TEST_CASE("A strip shows its output missing while the device lacks it",
          "[ui][TRK-22][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_cue}};
    heighten(app);
    const Path output{"Mixer", "choice:Audio 1 output"};
    app.choose(output, "Cue");
    app.wait_value(output, "Cue");

    // Renamed on the device, the pair the track names is missing, and kept.
    const auto settings = [](const std::string& part) { return Path{"window:Settings", part}; };
    app.pick_from_menu({"File", "Settings..."});
    app.click(settings("button:Audio"));
    app.enter(settings("editor:Out 3+4 name"), "Phones");
    app.click(settings("button:Apply"));
    app.wait_value(output, "Cue (missing)");
    app.enter(settings("editor:Out 3+4 name"), "Cue");
    app.click(settings("button:Apply"));
    app.wait_value(output, "Cue");
}

TEST_CASE("A strip's input, tap point and monitor are chosen and hidden",
          "[ui][TRK-23][TRK-24][TRK-25][TRK-33][UI-31]")
{
    AppWindow app;
    heighten(app);
    add_midi_track(app);
    const Path input{"Mixer", "choice:Audio 1 input"};
    const Path tap{"Mixer", "choice:Audio 1 input tap point"};
    const Path monitor{"Mixer", "button:Audio 1 input monitor"};
    app.wait_value(input, "No input");
    CHECK_FALSE(app.shows({"Mixer", "choice:MIDI 1 input"}));
    CHECK_FALSE(app.shows(tap));

    app.choose(input, "MIDI 1");
    app.wait_value(input, "MIDI 1");
    app.wait_value(tap, "Post fx");
    app.choose(tap, "Pre fx");
    app.wait_value(tap, "Pre fx");
    app.wait_value(monitor, "On");
    for (const char* name : {"Auto", "Off"}) {
        app.click(monitor);
        app.pick({name});
        app.wait_value(monitor, name);
    }
    app.press("ctrl+z");
    app.wait_value(monitor, "Auto");

    app.click({"Mixer", "Hide inputs"});
    app.wait_gone(input);
    app.wait_gone(tap);
    show_rows(app, "Inputs");
    app.wait_for(input);
    app.choose(input, "Main"); // recorded alone, so there is no monitor (TRK-33)
    app.wait_value(input, "Main");
    app.wait_gone(tap);
    app.wait_gone(monitor);
    app.choose(input, "No input");
    app.wait_value(input, "No input");
}

TEST_CASE("A track goes into an Audio Track, and what would close a loop says so",
          "[ui][TRK-20][TRK-27]")
{
    AppWindow app;
    heighten(app);
    app.click({"Grid", "+ Track"});
    app.pick({"Add Audio Track"});
    const Path output{"Mixer", "choice:Audio 1 output"};
    app.wait_value(output, "Main");
    app.choose(output, "Audio 2");
    app.wait_value(output, "Audio 2");

    // Listed on both sides, with the loop, but not to be chosen.
    for (const auto& [box, loop] :
         {std::pair{"choice:Audio 2 output", "Audio 2 > Audio 1 > Audio 2"},
          std::pair{"choice:Audio 1 input", "Audio 2 > Audio 1 > Audio 2"}}) {
        INFO(box);
        const bool is_input = std::string{box}.ends_with("input");
        const Path item{"menu item:" + std::string{is_input ? "Audio 2" : "Audio 1"}
                        + " (closes a loop: " + loop + ")"};
        app.click({"Mixer", box});
        app.wait_for(item);
        CHECK_FALSE(app.part(item).enabled);
        app.press("escape");
        app.wait_gone(item);
    }
    CHECK(app.value({"Mixer", "choice:Audio 2 output"}) == "Main");
}

TEST_CASE("A plugin's further outputs go to tracks of their own, or are chosen as inputs",
          "[ui][PLG-60][PLG-61][PLG-62][TRK-23][UI-83][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    widen(app);
    add_midi_track(app);
    app.click({"Grid", "track:MIDI 1"});
    choose_instrument(app, "Evenflow Test Several Outputs (CLAP)");
    const Path outputs{"Chain", "component:Instrument", "Outputs..."};
    app.wait_for(outputs);

    // One is chosen from a strip. It has no tap point.
    const Path input{"Mixer", "choice:Audio 1 input"};
    app.choose(input, "MIDI 1: High");
    app.wait_value(input, "MIDI 1: High");
    CHECK_FALSE(app.shows({"Mixer", "choice:Audio 1 input tap point"}));

    // What folds out of the card says which are left, and gives them tracks.
    const Path part{"Chain", "component:Instrument outputs"};
    CHECK_FALSE(app.shows(part));
    app.click(outputs);
    const auto in_part = [&part](const char* name) {
        Path path = part;
        path.push_back(name);
        return path;
    };
    app.wait_value(in_part("text:Outputs not heard"), "1 of 2 not heard");
    CHECK(app.value(in_part("text:High")) == "Audio 1");
    CHECK(app.value(in_part("text:Low")) == "not heard");
    app.click(in_part("Add tracks for outputs"));
    app.wait_value({"Mixer", "choice:Low input"}, "MIDI 1: Low");
    app.wait_value(in_part("text:Outputs not heard"), "Each has a track");
    CHECK_FALSE(app.part(in_part("Add tracks for outputs")).enabled);
    app.click(in_part("Fold Outputs"));
    app.wait_gone(part);
    app.press("ctrl+z");
    app.wait_gone({"Mixer", "choice:Low input"});
}

TEST_CASE("A track is cued and faded with the crossfader, without the mouse",
          "[ui][UI-160][CUE-2][CUE-3][XFD-1]")
{
    AppWindow app{{.prepare = take_cue}};
    heighten(app);
    show_rows(app, "Cue and crossfader");
    const Path cue{"Mixer", "button:Audio 1 cue"};
    const Path side_a{"Mixer", "button:Audio 1 side A"};
    const Path side_b{"Mixer", "button:Audio 1 side B"};
    app.wait_for(cue);
    app.click({"Grid", "track:Audio 1"});
    app.press("f6");
    app.tab_to(cue);
    app.press("return");
    wait_on(app, cue);
    app.tab_to(side_a);
    app.press("return");
    wait_on(app, side_a);
    // On one side at a time, and off it by the same button.
    app.tab_to(side_b);
    app.press("return");
    wait_on(app, side_b);
    wait_off(app, side_a);
    app.press("return");
    wait_off(app, side_b);
    app.press("ctrl+z");
    wait_on(app, side_b);
    // What is cued is no edit.
    CHECK(app.part(cue).on);

    const Path fader{"Cue and crossfader", "slider:Crossfader"};
    app.wait_value(fader, "0%");
    app.press("shift+f6"); // to the Grid, which it is beside
    app.tab_to(fader);
    app.press("right");
    app.wait_value(fader, "2%"); // a hundredth of the way
    app.press("return");
    app.type("-40");
    app.press("return");
    app.wait_value(fader, "-40%");
    app.press("delete");
    app.wait_value(fader, "0%");
    app.set({"Cue and crossfader", "slider:Cue volume"}, "-12");
    app.wait_value({"Cue and crossfader", "slider:Cue volume"}, "-12.0 dB");
    app.set({"Cue and crossfader", "slider:Cue Mix"}, "25");
    app.wait_value({"Cue and crossfader", "slider:Cue Mix"}, "25%");
    app.set(fader, "-40");
    app.keep_picture("mixer-cue-and-crossfader");
}

TEST_CASE("Cue and the crossfader are hidden, and stay in Perform", "[ui][UI-160][UI-75][XFD-2]")
{
    AppWindow app;
    heighten(app);
    const Path fader{"Cue and crossfader", "slider:Crossfader"};
    const Path side{"Mixer", "button:Audio 1 side A"};
    CHECK_FALSE(app.shows(fader));
    CHECK_FALSE(app.shows(side));
    show_rows(app, "Cue and crossfader");
    app.wait_for(fader);
    app.wait_for(side);
    // Nothing to cue without a cue output (CUE-1).
    CHECK_FALSE(app.shows({"Mixer", "button:Audio 1 cue"}));
    CHECK_FALSE(app.shows({"Cue and crossfader", "slider:Cue volume"}));

    app.right_click(fader);
    app.pick({"Cut"});
    app.right_click(fader);
    app.pick({"Straight"});
    app.right_click(fader);
    app.pick({"Even power"});
    app.pick_from_menu({"Edit", "Undo Change Crossfader Curve"});
    app.click(side);
    wait_on(app, side);
    app.drag(fader, 40, 0);
    app.wait_until(fader, "has gone to B", [](const Part& part) {
        return !part.value.empty() && part.value != "0%" && part.value.front() != '-';
    });
    app.double_click(fader);
    app.wait_value(fader, "0%");

    app.click({"Transport", "button:Perform"});
    app.wait_for(side);
    app.wait_for(fader);
    app.keep_picture("perform-crossfader");
    app.click({"Transport", "button:Build"});
    app.click({"Mixer", "Hide crossfader"});
    app.wait_gone(side);
    app.wait_gone(fader);
}
