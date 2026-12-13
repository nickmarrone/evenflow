// SPDX-License-Identifier: AGPL-3.0-or-later

// The mixer's strips (MIX-1 to MIX-7, UI-3).

#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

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
        app.drag_at(volume, {60, 13}, {2, 13});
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
    app.wait_value(pan, "100%");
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
        app.click({"Grid", "Add..."});
        app.pick({"Add Audio Track"});
        app.wait_for({"Grid", "track:Audio " + std::to_string(n)});
    }
    app.scroll({"Mixer", "Audio 8 name"}, 20);
    app.wait_for({"Mixer", "Audio 1 name"});
    CHECK(app.shows({"Grid", "track:Audio 1"}));
}
