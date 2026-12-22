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

// Four outputs: the first two, which Main takes, and a pair named Cue.
void offer_cue(const AppWindow& app)
{
    evenflow::app::AudioSettings settings;
    settings.outputs.set_count(4, "Out");
    REQUIRE(settings.outputs.make_pair(2, 3, "Cue"));
    REQUIRE(evenflow::app::save_audio_settings(app.settings() / "audio.conf", settings));
}

} // namespace

TEST_CASE("A strip's volume and pan are typed, dragged and reset", "[ui][MIX-1][MIX-2]")
{
    AppWindow app;
    for (const char* strip : {"Audio 1 volume", "Main volume"}) {
        INFO(strip);
        const Path volume{"Mixer", std::string{"slider:"} + strip};
        app.set(volume, "-6");
        app.wait_value(volume, "-6.0 dB");
        app.set(volume, "40");
        app.wait_value(volume, "6.0 dB");
        app.drag_at(volume, {60, 13}, {-150, 13}); // 200 pixels are all of it
        app.wait_value(volume, "-inf dB");
        // The whole drag is one step.
        app.press("ctrl+z");
        app.wait_value(volume, "6.0 dB");
        app.double_click_at(volume, {30, 13});
        app.wait_value(volume, "0.0 dB");
    }

    const Path pan{"Mixer", "slider:Audio 1 pan"};
    app.set(pan, "-30");
    app.wait_value(pan, "-30%");
    app.drag_at(pan, {35, 13}, {95, 13});
    app.wait_value(pan, "30%");
    app.double_click_at(pan, {30, 13});
    app.wait_value(pan, "0%");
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
    app.wait_value(solo, "Solo");
    app.click(solo, "ctrl");
    app.wait_value(solo, "Solo safe");
    wait_off(app, solo);
    // Apart from being soloed.
    app.click(solo);
    wait_on(app, solo);
    app.click(track);
    wait_on(app, track);
    wait_off(app, solo);
    app.wait_value(solo, "Solo safe");
    app.click(solo, "ctrl");
    app.wait_value(solo, "Solo");
    wait_on(app, track);
    // A track has no such thing: Ctrl changes nothing there.
    app.click(track, "ctrl");
    wait_off(app, track);
    app.wait_value(track, "Solo");
}

TEST_CASE("The meters show what plays, and keep a clip until it is cleared",
          "[ui][MIX-5][SIG-2][serial]")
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
        const auto midi = now.find({"Mixer", "MIDI 1 name"});
        const auto audio = now.find({"Mixer", "Audio 1 name"});
        return midi.size() == 1 && audio.size() == 1 && midi[0].x < audio[0].x;
    });
    CHECK(app.value({"Mixer", "slider:MIDI 1 volume"}) == "-3.0 dB");
    app.right_click({"Grid", "track:MIDI 1"});
    app.pick({"Delete track"});
    app.wait_gone({"Mixer", "MIDI 1 name"});

    // The wheel moves the strips and the Grid together.
    for (int n = 2; n <= 9; ++n) {
        app.click({"Grid", "+ Track"});
        app.pick({"Add Audio Track"});
        app.wait_for({"Grid", "track:Audio " + std::to_string(n)});
    }
    app.scroll({"Mixer", "Audio 8 name"}, 20);
    app.wait_for({"Mixer", "Audio 1 name"});
    CHECK(app.shows({"Grid", "track:Audio 1"}));
}

TEST_CASE("The strips' Sends are set, made pre-fader, hidden and scrolled to",
          "[ui][SEND-2][SEND-3][SEND-4][UI-31]")
{
    AppWindow app;
    heighten(app);
    const Path show{"Mixer", "button:Sends"};
    CHECK_FALSE(app.part(show).enabled);
    app.click({"Grid", "+ Track"});
    app.pick({"Add Return"});
    const Path send{"Mixer", "slider:Audio 1 send to Return 1"};
    app.wait_value(send, "-inf dB");
    app.wait_value({"Mixer", "Audio 1 send to Return 1 name"}, "Return 1");
    app.wait_value({"Mixer", "slider:Return 1 send to Return 1"}, "-inf dB");
    app.set(send, "-6");
    app.wait_value(send, "-6.0 dB");
    app.drag_at(send, {60, 11}, {98, 11});
    app.wait_value(send, "0.0 dB");
    app.press("ctrl+z");
    app.wait_value(send, "-6.0 dB");
    app.double_click_at(send, {30, 11});
    app.wait_value(send, "-inf dB");

    const Path pre{"Mixer", "button:Audio 1 send to Return 1 pre-fader"};
    app.wait_value(pre, "Post");
    app.click(pre);
    app.wait_value(pre, "Pre");
    wait_on(app, pre);
    app.click(pre);
    app.wait_value(pre, "Post");
    wait_off(app, pre);

    wait_on(app, show);
    app.click(show);
    wait_off(app, show);
    app.wait_gone(send);
    app.wait_gone(pre);
    app.click(show);
    app.wait_for(send);

    // With more of them than there is room for, the strips scroll up and down.
    for (int n = 2; n <= 6; ++n) {
        app.click({"Grid", "+ Track"});
        app.pick({"Add Return"});
        app.wait_for({"Grid", "track:Return " + std::to_string(n)});
    }
    const Path last{"Mixer", "slider:Return 6 send to Return 6"};
    CHECK_FALSE(app.shows(last));
    app.scroll({"Mixer", "Return 6 name"}, -20);
    app.wait_for(last);
    CHECK_FALSE(app.shows({"Mixer", "Return 6 name"}));
    // The wheel changes nothing that comes under the pointer.
    app.scroll(last, 3);
    app.wait_until("the strips scrolled back", [&] {
        const auto found = app.look().find({"Mixer", "Return 6 send to Return 5 name"});
        return !found.empty();
    });
    app.scroll({"Mixer", "Return 6 send to Return 5 name"}, -20);
    app.wait_value(last, "-inf dB");
    app.set(last, "-12");
    app.wait_value(last, "-12.0 dB");
    app.drag({"Mixer", "scroll bar:Strips"}, 0, -300);
    app.wait_for({"Mixer", "Return 6 name"});
    app.wait_value({"Mixer", "slider:Return 6 volume"}, "0.0 dB");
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

    const Path show{"Mixer", "button:Outputs"};
    wait_on(app, show);
    app.click(show);
    wait_off(app, show);
    app.wait_gone(output);
    app.click(show);
    app.wait_for(output);
}

TEST_CASE("A strip's delay is set in ms or samples, and hidden", "[ui][TRK-30][UI-31]")
{
    AppWindow app;
    heighten(app);
    const Path delay{"Mixer", "slider:Audio 1 delay"};
    const Path unit{"Mixer", "button:Audio 1 delay unit"};
    const Path show{"Mixer", "button:Delays"};
    // They start hidden.
    wait_off(app, show);
    CHECK_FALSE(app.shows(delay));
    app.click(show);
    wait_on(app, show);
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

    app.click(show);
    wait_off(app, show);
    app.wait_gone(delay);
    app.wait_gone(unit);
}

TEST_CASE("A strip shows its output missing while the device lacks it",
          "[ui][TRK-22][serial]")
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
          "[ui][TRK-23][TRK-24][TRK-25][UI-31]")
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
    app.wait_value(tap, "After effects");
    app.choose(tap, "Before effects");
    app.wait_value(tap, "Before effects");
    wait_on(app, monitor);
    app.click(monitor);
    wait_off(app, monitor);
    app.press("ctrl+z");
    wait_on(app, monitor);

    const Path show{"Mixer", "button:Inputs"};
    wait_on(app, show);
    app.click(show);
    wait_off(app, show);
    app.wait_gone(input);
    app.wait_gone(tap);
    app.click(show);
    app.wait_for(input);
    app.choose(input, "No input");
    app.wait_value(input, "No input");
    app.wait_gone(tap);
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
          "[ui][PLG-60][PLG-61][PLG-62][TRK-23][serial]")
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

    // The menu says how many are left, and gives them tracks.
    app.click(outputs);
    const Path count{"menu item:1 of 2 further outputs not heard"};
    app.wait_for(count);
    CHECK_FALSE(app.part(count).enabled);
    app.pick({"Add tracks for outputs"});
    app.wait_value({"Mixer", "choice:Low input"}, "MIDI 1: Low");
    app.click(outputs);
    app.wait_for({"menu item:Each further output has a track"});
    CHECK_FALSE(app.part({"menu item:Add tracks for outputs"}).enabled);
    app.press("escape");
    app.wait_gone({"menu item:Add tracks for outputs"});
    app.press("ctrl+z");
    app.wait_gone({"Mixer", "choice:Low input"});
}
