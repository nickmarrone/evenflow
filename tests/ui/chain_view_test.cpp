// SPDX-License-Identifier: AGPL-3.0-or-later

// The chain of the selected track: its Instrument, effects and CV devices (UI-4,
// UI-21), and the plugins' own windows.

#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <filesystem>
#include <cstdlib>
#include <string>
#include <vector>

using namespace evenflow::test::ui;

namespace {

// What stands on the cards, in their order along the chain.
std::string caption(const AppWindow& app, const std::string& card)
{
    return app.value({"Chain", "component:" + card, "Caption"});
}

void pick_for(AppWindow& app, const Path& button, const std::string& item,
              const std::string& shown)
{
    INFO(button.back() << ": " << item);
    app.click(button);
    app.pick({item});
    app.wait_value(button, shown);
}

} // namespace

TEST_CASE("Every slider is dragged alike, and finer with Shift", "[ui][UI-21]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    // A short one and a long one, both from 0 to 100 %.
    const Path click{"Transport", "slider:Metronome volume"};
    const Path mix{"Chain", "component:Effect 1 settings", "slider:Mix"};
    app.wait_value(click, "50%");
    app.wait_value(mix, "30%");
    REQUIRE(app.part(click).width < app.part(mix).width);
    // Pressing it beside its thumb moves nothing.
    app.click_at(click, {4, 14});
    app.click_at(mix, {4, 10});
    CHECK(app.value(click) == "50%");
    CHECK(app.value(mix) == "30%");
    // 40 pixels of 200 are a fifth of the range.
    app.drag_at(click, {8, 14}, {48, 14});
    app.wait_value(click, "70%");
    app.drag_at(mix, {8, 10}, {48, 10});
    app.wait_value(mix, "50%");
    app.drag_at(click, {8, 14}, {-52, 14}, "shift");
    app.wait_value(click, "67%");
    app.drag_at(mix, {8, 10}, {108, 10}, "shift");
    app.wait_value(mix, "55%");
}

TEST_CASE("An Instrument is chosen, switched off, replaced and removed",
          "[ui][TRK-1][PLG-4][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    add_midi_track(app);
    widen(app);
    const Path text{"Chain", "component:Instrument", "Caption"};
    const Path power = power_of("Instrument");
    CHECK_FALSE(app.shows({"Chain", "component:Instrument"}));

    choose_instrument(app, test_instrument + " (CLAP)");
    app.wait_value(text, test_instrument);
    app.click(power);
    app.wait_until(power, "is off", [](const Part& part) { return !part.on; });
    app.wait_value({"Chain", "component:Instrument", "State"}, "Off");
    app.click(power);
    app.wait_until(power, "is on", [](const Part& part) { return part.on; });

    // Off, so that it is told from the one that takes its place, which has the same name.
    app.click(power);
    app.wait_until(power, "is off", [](const Part& part) { return !part.on; });
    choose_instrument(app, test_instrument + " (VST3)");
    app.wait_until(power, "is on", [](const Part& part) { return part.on; });
    app.wait_value(text, test_instrument);
    app.press("ctrl+z");
    app.wait_until(power, "is off", [](const Part& part) { return !part.on; });

    pick_from_card(app, "Instrument", "Remove");
    app.wait_gone({"Chain", "component:Instrument"});
}

TEST_CASE("Effects are added, moved, switched off and removed",
          "[ui][TRK-1][TRK-3][PLG-4][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    const std::string latent = "Evenflow Test Latent Effect";
    app.click({"Chain", "+ Device"});
    app.pick({test_effect + " (VST3)"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, test_effect);
    app.click({"Chain", "+ Device"});
    app.pick({latent + " (CLAP)"});
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, latent);

    app.click({"Chain", "component:Effect 1", "Device menu"});
    app.wait_for({"menu item:Move left"});
    CHECK_FALSE(app.part({"menu item:Move left"}).enabled);
    app.press("escape");
    app.wait_gone({"menu item:Move left"});
    pick_from_card(app, "Effect 1", "Move right");
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, latent);
    CHECK(caption(app, "Effect 2") == test_effect);
    pick_from_card(app, "Effect 2", "Move left");
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, test_effect);

    const Path power = power_of("Effect 1");
    app.click(power);
    app.wait_until(power, "is off", [](const Part& part) { return !part.on; });
    app.wait_value({"Chain", "component:Effect 1", "State"}, "Off");
    app.click(power);
    app.wait_until(power, "is on", [](const Part& part) { return part.on; });

    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", "component:Effect 2"});
    CHECK(caption(app, "Effect 1") == latent);
}

TEST_CASE("A plugin's sidechain is set up from its card",
          "[ui][SIDE-1][SIDE-2][SIDE-3][SIDE-4][SIDE-5][SIDE-6][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    widen(app);
    app.click({"Grid", "+ Track"});
    app.pick({"Add Audio Track"});
    app.wait_for({"Grid", "track:Audio 2"});
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Evenflow Test Sidechain (CLAP)"});
    const std::string card = "component:Effect 1 sidechain";
    const Path text{"Chain", card, "Heading"};
    const Path source{"Chain", card, "Track"};
    const Path tap{"Chain", card, "choice:Tap point"};
    const Path gain{"Chain", card, "slider:Gain"};
    const Path listen{"Chain", card, "Listen"};
    app.wait_value(text, "Sidechain");
    CHECK_FALSE(app.shows(source)); // folded while there is none
    app.click({"Chain", card, "Open Sidechain"});
    app.wait_value(source, "No track");
    CHECK_FALSE(app.part(listen).enabled);
    CHECK_FALSE(app.part(tap).enabled);
    CHECK(app.part(source).y < app.part(tap).y);
    CHECK(app.part(tap).y < app.part(gain).y);
    CHECK(app.part(source).y > app.part(text).y + app.part(text).height - 4);

    pick_for(app, source, "Audio 2", "Audio 2");
    app.wait_until(listen, "enabled", [](const Part& part) { return part.enabled; });
    app.choose(tap, "Post");
    app.wait_value(tap, "Post");
    app.set(gain, "6");
    app.wait_value(gain, "6.0 dB");
    app.press("ctrl+z");
    app.wait_value(gain, "0.0 dB");
    app.press("ctrl+z");
    app.wait_value(tap, "Post fx");
    app.click(listen);
    wait_on(app, listen);
    app.click(listen);
    app.wait_until(listen, "off", [](const Part& part) { return !part.on; });

    // Its own track's sound comes back to it.
    pick_for(app, source, "Audio 1", "Audio 1");
    app.wait_value(text, "Sidechain: 1 block late");
    pick_for(app, source, "None: only what it plays", "No track");
    app.wait_value(text, "Sidechain");

    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", card});
}

TEST_CASE("The utility is set from its card", "[ui][FX-1][FX-2][FX-8][UI-21]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Utility");
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Parameters..."}));
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Editor"}));

    const std::string settings = "component:Effect 1 settings";
    const Path sides{"Chain", settings, "choice:Sides"};
    const Path left{"Chain", settings, "toggle:Phase Left"};
    const Path width{"Chain", settings, "slider:Width"};
    const Path gain{"Chain", settings, "slider:Gain"};
    app.wait_value(sides, "Stereo");
    app.choose(sides, "Mono");
    app.wait_value(sides, "Mono");
    app.click(left);
    wait_on(app, left);
    CHECK_FALSE(app.part({"Chain", settings, "toggle:Phase Right"}).on);
    app.set(width, "150");
    app.wait_value(width, "150%");
    app.set(gain, "-6.5");
    app.wait_value(gain, "-6.5 dB");
    app.set(gain, "-100");
    app.wait_value(gain, "-inf dB");
    app.press("ctrl+z");
    app.wait_value(gain, "-6.5 dB");

    app.click(power_of("Effect 1"));
    app.wait_value({"Chain", "component:Effect 1", "State"}, "Off");
    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", settings});
}

TEST_CASE("The EQ is set from its card", "[ui][FX-1][FX-2][EQ-1][EQ-2][UI-21]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"EQ"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "EQ");
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Parameters..."}));
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Editor"}));

    const std::string settings = "component:Effect 1 settings";
    const Path low{"Chain", settings, "slider:Low"};
    const Path kill_mid{"Chain", settings, "toggle:Kill Mid"};
    const Path low_split{"Chain", settings, "slider:Low Split"};
    const Path high_split{"Chain", settings, "slider:High Split"};
    const Path slope{"Chain", settings, "choice:Slope"};
    app.wait_value(low, "0.0 dB");
    app.set(low, "-6.5");
    app.wait_value(low, "-6.5 dB");
    app.set(low, "-100");
    app.wait_value(low, "-inf dB");
    app.click(kill_mid);
    wait_on(app, kill_mid);
    for (const char* const kill : {"toggle:Kill Low", "toggle:Kill High"}) {
        app.click({"Chain", settings, kill});
        wait_on(app, {"Chain", settings, kill});
    }
    app.set(low_split, "400");
    app.wait_value(low_split, "400 Hz");
    app.set(high_split, "5k");
    app.wait_value(high_split, "5.00 kHz");
    app.choose(slope, "48 dB/oct");
    app.wait_value(slope, "48 dB/oct");
    app.press("ctrl+z");
    app.wait_value(slope, "24 dB/oct");

    app.click(power_of("Effect 1"));
    app.wait_value({"Chain", "component:Effect 1", "State"}, "Off");
    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", settings});
}

TEST_CASE("The parametric EQ is set from its card",
          "[ui][FX-1][FX-2][PEQ-1][PEQ-2][PEQ-4][PEQ-5][UI-21]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Parametric EQ"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Parametric EQ");
    const std::string settings = "component:Effect 1 settings";

    // The settings are those of the band chosen by its number.
    app.wait_for({"Chain", settings, "toggle:1 On"});
    CHECK_FALSE(app.shows({"Chain", settings, "toggle:3 On"}));
    app.click({"Chain", "component:Effect 1", "button:Band 3"});
    app.wait_for({"Chain", settings, "toggle:3 On"});
    CHECK_FALSE(app.shows({"Chain", settings, "toggle:1 On"}));
    const Path on{"Chain", settings, "toggle:3 On"};
    app.click(on);
    wait_on(app, on);

    const Path type{"Chain", settings, "choice:3 Type"};
    app.choose(type, "Low Shelf");
    app.wait_value(type, "Low Shelf");

    const Path freq{"Chain", settings, "slider:3 Freq"};
    app.set(freq, "1.2k");
    app.wait_value(freq, "1.20 kHz");

    const Path gain{"Chain", settings, "slider:3 Gain"};
    app.set(gain, "-4.5");
    app.wait_value(gain, "-4.5 dB");

    const Path q{"Chain", settings, "slider:3 Q"};
    app.set(q, "2");
    app.wait_value(q, "2.00");

    const Path sides{"Chain", settings, "choice:3 Sides"};
    app.choose(sides, "Mid");
    app.wait_value(sides, "Mid");
    app.click({"Chain", "component:Effect 1", "button:Band 8"}); // the last one
    app.wait_value({"Chain", settings, "choice:8 Sides"}, "Both");
    app.click({"Chain", "component:Effect 1", "button:Band 3"});

    const Path output{"Chain", settings, "slider:Output"};
    app.set(output, "3");
    app.wait_value(output, "3.0 dB");
    app.press("ctrl+z");
    app.wait_value(output, "0.0 dB");

    const Path power = power_of("Effect 1");
    app.click(power);
    app.wait_value({"Chain", "component:Effect 1", "State"}, "Off");
    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", settings});
}

TEST_CASE("The parametric EQ's bands are dragged on its picture, and one is heard alone",
          "[ui][PEQ-7][PEQ-8][FX-8][sound]")
{
    AppWindow app{{.sound = true}};
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Parametric EQ"});
    const std::string graph = "component:Parametric EQ graph";
    app.wait_for({"Chain", graph});

    // The third band starts off: a bell at 250 Hz.
    const Path band{"Chain", graph, "marker:Band 3"};
    const std::string at_first = "250 Hz, 0.0 dB, Q 0.71 (off)";
    app.wait_value(band, at_first);
    const auto changed = [&](const char* what) {
        app.wait_until(band, what, [&](const Part& part) { return part.value != at_first; });
        return app.value(band);
    };

    // Dragged up and to the right, it is on, higher and louder; one undo step.
    app.drag(band, 40, -12);
    const std::string dragged = changed("is dragged");
    CHECK(dragged.find("(off)") == std::string::npos);
    CHECK(dragged.find(" 0.0 dB") == std::string::npos);
    CHECK(app.part(band).selected);
    app.press("ctrl+z");
    app.wait_value(band, at_first);

    // The wheel over it sets its Q.
    app.scroll(band, 2);
    const std::string turned = changed("has its Q turned");
    CHECK(turned.find("Q 0.71") == std::string::npos);
    CHECK(turned.find("250 Hz, 0.0 dB") == 0);
    app.press("ctrl+z");
    app.wait_value(band, at_first);

    // So does a drag with Ctrl held: up narrows it.
    app.drag(band, 0, -24, "ctrl");
    const std::string narrowed = changed("is narrowed");
    CHECK(narrowed.find("250 Hz, 0.0 dB, Q ") == 0);
    CHECK(narrowed.find("Q 0.71") == std::string::npos);

    // The spectrum of a tone, after the EQ and then before it.
    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 2");
    launch(app, {"Grid", "slot:Audio 1, 2"});
    app.click({"Show the chain"});
    const Path level{"Chain", graph, "text:Spectrum level"};
    app.wait_until(level, "shows the tone", [](const Part& part) {
        return part.value.ends_with(" Hz") && part.value != "Silent";
    });
    const Path spectrum{"Chain", graph, "Spectrum"};
    app.wait_value(spectrum, "After");
    app.click(spectrum);
    app.wait_value(spectrum, "Before");
    app.wait_until(level, "shows the tone", [](const Part& part) {
        return part.value.ends_with(" Hz");
    });

    // Listen plays the band alone while it is held.
    const Path listen{"Chain", graph, "Listen"};
    app.press_and_hold(listen, [&] { wait_on(app, band); });
    app.wait_until(band, "is heard with the rest", [](const Part& part) { return !part.on; });

    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", graph});
}

TEST_CASE("The delay is set from its card",
          "[ui][FX-1][FX-2][FX-4][FX-6][DLY-1][DLY-2][DLY-3][DLY-4][DLY-5][DLY-6][UI-21]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Delay");
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Parameters..."}));
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Editor"}));

    const std::string settings = "component:Effect 1 settings";
    app.wait_for({"Chain", settings});
    const Path mix{"Chain", settings, "slider:Mix"};
    app.wait_value(mix, "30%");

    // On a Return it starts at 100 %.
    app.click({"Grid", "+ Track"});
    app.pick({"Add Return"});
    app.click({"Grid", "track:Return 1"});
    app.wait_value({"Chain", "Track"}, "Return 1");
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Delay");
    app.wait_value(mix, "100%");

    // Back on the Audio Track, set every kind of control.
    app.click({"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "Track"}, "Audio 1");
    app.wait_value(mix, "30%");
    const Path left_note{"Chain", settings, "choice:Left Note"};
    const Path right_note{"Chain", settings, "choice:Right Note"};
    const Path link{"Chain", settings, "toggle:Link"};
    const Path sync{"Chain", settings, "toggle:Sync"};
    const Path left_time{"Chain", settings, "slider:Left Time"};
    CHECK_FALSE(app.shows(left_time)); // it is where the note is, without Sync
    const Path offset{"Chain", settings, "slider:Offset"};
    const Path change{"Chain", settings, "choice:Change"};
    const Path ping_pong{"Chain", settings, "toggle:Ping-pong"};
    const Path feedback{"Chain", settings, "slider:Feedback"};
    const Path low_cut{"Chain", settings, "toggle:Low Cut"};
    const Path low_freq{"Chain", settings, "slider:Low Cut Freq"};
    const Path high_cut{"Chain", settings, "toggle:High Cut"};
    const Path high_freq{"Chain", settings, "slider:High Cut Freq"};
    const Path freeze{"Chain", settings, "toggle:Freeze"};

    app.choose(left_note, "1/4");
    app.wait_value(left_note, "1/4");
    app.click(link);
    wait_off(app, link);
    app.choose(right_note, "1/8 triplet");
    app.wait_value(right_note, "1/8 triplet");
    app.click(sync);
    wait_off(app, sync);
    app.set(left_time, "350");
    app.wait_value(left_time, "350 ms");
    const Path right_time{"Chain", settings, "slider:Right Time"}; // its own, without Link
    app.set(right_time, "120");
    app.wait_value(right_time, "120 ms");
    app.wait_value(left_time, "350 ms");
    app.set(offset, "10");
    app.wait_value(offset, "10%");
    app.choose(change, "Fade");
    app.wait_value(change, "Fade");
    app.click(ping_pong);
    wait_on(app, ping_pong);
    app.set(feedback, "105");
    app.wait_value(feedback, "105%");
    app.click(low_cut);
    wait_on(app, low_cut);
    app.set(low_freq, "200");
    app.wait_value(low_freq, "200 Hz");
    app.click(high_cut);
    wait_on(app, high_cut);
    app.set(high_freq, "5k");
    app.wait_value(high_freq, "5.00 kHz");
    app.click(freeze);
    wait_on(app, freeze);
    app.click(freeze);
    wait_off(app, freeze);

    app.press("ctrl+z");
    wait_on(app, freeze);
    app.click(power_of("Effect 1"));
    app.wait_value({"Chain", "component:Effect 1", "State"}, "Off");
    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", settings});
}

TEST_CASE("The reverb is set from its card",
          "[ui][FX-1][FX-2][FX-4][FX-6][RVB-1][RVB-2][RVB-3][RVB-4][RVB-5][RVB-6][UI-21]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Reverb"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Reverb");
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Parameters..."}));

    const std::string settings = "component:Effect 1 settings";
    app.wait_for({"Chain", settings});
    const Path mix{"Chain", settings, "slider:Mix"};
    app.wait_value(mix, "30%");
    const Path pre_delay{"Chain", settings, "slider:Pre-delay"};
    const Path size{"Chain", settings, "slider:Size"};
    const Path decay{"Chain", settings, "slider:Decay"};
    const Path early{"Chain", settings, "slider:Early"};
    const Path density{"Chain", settings, "slider:Density"};
    const Path damping_low{"Chain", settings, "slider:Damping Low"};
    const Path damping_low_freq{"Chain", settings, "slider:Damping Low Freq"};
    const Path damping_high{"Chain", settings, "slider:Damping High"};
    const Path damping_high_freq{"Chain", settings, "slider:Damping High Freq"};
    const Path low_cut{"Chain", settings, "slider:Low Cut"};
    const Path high_cut{"Chain", settings, "slider:High Cut"};
    const Path width{"Chain", settings, "slider:Width"};
    const Path freeze{"Chain", settings, "toggle:Freeze"};

    app.set(pre_delay, "40");
    app.wait_value(pre_delay, "40 ms");
    app.set(size, "75");
    app.wait_value(size, "75%");
    app.set(decay, "3.5");
    app.wait_value(decay, "3.50 s");
    app.set(early, "-6");
    app.wait_value(early, "-6.0 dB");
    app.set(density, "40");
    app.wait_value(density, "40%");
    app.set(damping_low, "1.5");
    // "\xc3\x97" is the times sign, in UTF-8.
    app.wait_value(damping_low, "1.50 \xc3\x97");
    app.set(damping_low_freq, "300");
    app.wait_value(damping_low_freq, "300 Hz");
    app.set(damping_high, "0.5");
    app.wait_value(damping_high, "0.50 \xc3\x97");
    app.set(damping_high_freq, "8k");
    app.wait_value(damping_high_freq, "8.00 kHz");
    app.set(low_cut, "150");
    app.wait_value(low_cut, "150 Hz");
    app.set(high_cut, "9k");
    app.wait_value(high_cut, "9.00 kHz");
    app.set(width, "60");
    app.wait_value(width, "60%");
    app.set(mix, "45");
    app.wait_value(mix, "45%");
    app.click(freeze);
    wait_on(app, freeze);

    app.press("ctrl+z");
    wait_off(app, freeze);
    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", settings});
}

TEST_CASE("A compressor's and a filter's sidechains are set from their cards",
          "[ui][SIDE-1][SIDE-2][SIDE-4][CMP-6][FLT-4][sound]")
{
    AppWindow app{{.sound = true}};
    widen(app);
    app.click({"Grid", "+ Track"});
    app.pick({"Add Audio Track"});
    app.wait_for({"Grid", "track:Audio 2"});
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Compressor"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Compressor");

    const std::string card = "component:Effect 1 sidechain";
    const Path source{"Chain", card, "Track"};
    const Path listen{"Chain", card, "Listen"};
    app.click({"Chain", card, "Open Sidechain"});
    app.wait_value(source, "No track");
    CHECK_FALSE(app.part(listen).enabled);
    pick_for(app, source, "Audio 2", "Audio 2");
    app.wait_until(listen, "enabled", [](const Part& part) { return part.enabled; });

    const Path mix{"Chain", card, "slider:Sidechain Mix"};
    const Path low_cut{"Chain", card, "toggle:Sidechain Low Cut"};
    const Path low_cut_frequency{"Chain", card, "slider:Sidechain Low Cut Freq"};
    const Path high_cut{"Chain", card, "toggle:Sidechain High Cut"};
    const Path high_cut_frequency{"Chain", card, "slider:Sidechain High Cut Freq"};
    app.wait_value(mix, "100%");
    app.set(mix, "50");
    app.wait_value(mix, "50%");
    app.click(low_cut);
    wait_on(app, low_cut);
    app.set(low_cut_frequency, "200");
    app.wait_value(low_cut_frequency, "200 Hz");
    app.click(high_cut);
    wait_on(app, high_cut);
    app.set(high_cut_frequency, "4000");
    app.wait_value(high_cut_frequency, "4.00 kHz");
    app.click(listen);
    wait_on(app, listen);
    app.click(listen);
    app.wait_until(listen, "off", [](const Part& part) { return !part.on; });

    app.click({"Chain", "+ Device"});
    app.pick({"Filter"});
    app.click({"Chain", "component:Effect 2 sidechain", "Open Sidechain"});
    app.wait_value({"Chain", "component:Effect 2 sidechain", "Track"}, "No track");
    app.wait_value({"Chain", "component:Effect 2 sidechain", "slider:Sidechain Mix"}, "100%");
}

TEST_CASE("The compressor is set from its card",
          "[ui][FX-1][FX-2][FX-4][CMP-1][CMP-2][CMP-3][CMP-4][CMP-5][CMP-7][UI-21][sound]")
{
    AppWindow app{{.sound = true}};
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Compressor"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Compressor");
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Parameters..."}));
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Editor"}));

    const std::string settings = "component:Effect 1 settings";
    const Path threshold{"Chain", settings, "slider:Threshold"};
    const Path ratio{"Chain", settings, "slider:Ratio"};
    const Path limit{"Chain", settings, "toggle:Ratio inf:1"};
    const Path knee{"Chain", settings, "slider:Knee"};
    const Path attack{"Chain", settings, "slider:Attack"};
    const Path release{"Chain", settings, "slider:Release"};
    const Path release_auto{"Chain", settings, "toggle:Auto Release"};
    const Path detect{"Chain", settings, "choice:Detect"};
    const Path makeup{"Chain", settings, "slider:Make-up"};
    const Path makeup_auto{"Chain", settings, "toggle:Auto Make-up"};
    const Path look_ahead{"Chain", settings, "choice:Look Ahead"};
    const Path mix{"Chain", settings, "slider:Mix"};
    app.wait_value(threshold, "-20.0 dB");
    app.wait_value(ratio, "4.0:1");
    app.wait_value(knee, "6.0 dB");
    app.wait_value(attack, "10.00 ms");
    app.wait_value(release, "100 ms");
    app.wait_value(makeup, "0.0 dB");
    app.wait_value(mix, "100%");
    app.wait_value(detect, "Peak");
    app.wait_value(look_ahead, "Off");

    app.set(threshold, "-30");
    app.wait_value(threshold, "-30.0 dB");
    app.set(ratio, "8");
    app.wait_value(ratio, "8.0:1");
    app.click(limit);
    wait_on(app, limit);
    app.click(limit);
    wait_off(app, limit);
    app.set(knee, "3");
    app.wait_value(knee, "3.0 dB");
    app.set(attack, "0.5");
    app.wait_value(attack, "0.50 ms");
    app.set(release, "1.5k");
    app.wait_value(release, "1500 ms");
    app.click(release_auto);
    wait_on(app, release_auto);
    app.choose(detect, "RMS");
    app.wait_value(detect, "RMS");
    app.set(makeup, "4");
    app.wait_value(makeup, "4.0 dB");
    app.click(makeup_auto);
    wait_on(app, makeup_auto);
    app.choose(look_ahead, "5 ms");
    app.wait_value(look_ahead, "5 ms");
    app.set(mix, "70");
    app.wait_value(mix, "70%");

    app.press("ctrl+z");
    app.wait_value(mix, "100%");
    app.set(mix, "70");
    app.wait_value(mix, "70%");

    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 2");
    launch(app, {"Grid", "slot:Audio 1, 2"});
    app.click({"Show the chain"});
    CHECK_FALSE(app.shows({"Chain", "component:Compressor graph"})); // there is no room for it
    app.click({"Fill the window"});
    app.wait_for({"Chain", "component:Compressor graph"});
    const Path reduction{"Chain", "component:Compressor graph", "meter:Reduction"};
    app.wait_until(reduction, "shows reduction", [](const Part& part) {
        return part.value != "0.0 dB";
    });

    app.click(power_of("Effect 1"));
    app.wait_value({"Chain", "component:Effect 1", "State"}, "Off");
    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", settings});
    app.wait_gone({"Chain", "component:Compressor graph"});
}

TEST_CASE("The limiter and the gate are set from their cards, and show what they take off",
          "[ui][LIM-1][LIM-2][LIM-3][GAT-1][GAT-2][GAT-3][sound]")
{
    AppWindow app{{.sound = true}};
    widen(app);
    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 1");
    launch(app, {"Grid", "slot:Audio 1, 1"});
    app.click({"Show the chain"});
    app.click({"Fill the window"});
    const auto of = [](int number, const std::string& control) {
        return Path{"Chain", "component:Effect " + std::to_string(number) + " settings", control};
    };
    const auto turns_down = [&](const std::string& graph) {
        app.wait_until({"Chain", "component:" + graph, "meter:Reduction"}, "shows reduction",
                       [](const Part& part) { return part.value != "0.0 dB"; });
    };

    app.click({"Chain", "+ Device"});
    app.pick({"Limiter"});
    app.set(of(1, "slider:Ceiling"), "-20");
    app.wait_value(of(1, "slider:Ceiling"), "-20.0 dB");
    app.set(of(1, "slider:Gain"), "12");
    app.set(of(1, "slider:Release"), "50");
    app.click(of(1, "toggle:Auto Release"));
    app.click(of(1, "toggle:Between Samples"));
    app.choose(of(1, "choice:Look Ahead"), "5 ms");
    app.wait_value(of(1, "choice:Look Ahead"), "5 ms");
    app.set(of(1, "slider:Link"), "50");
    app.wait_value(of(1, "slider:Link"), "50%");
    turns_down("Limiter graph");
    app.keep_picture("limiter");
    app.click(power_of("Effect 1"));

    app.click({"Chain", "+ Device"});
    app.pick({"Gate"});
    app.set(of(2, "slider:Hysteresis"), "6");
    app.set(of(2, "slider:Range"), "-12");
    app.wait_value(of(2, "slider:Range"), "-12.0 dB");
    app.set(of(2, "slider:Attack"), "1");
    app.set(of(2, "slider:Hold"), "20");
    app.set(of(2, "slider:Release"), "50");
    app.choose(of(2, "choice:Look Ahead"), "1 ms");
    app.set(of(2, "slider:Mix"), "90");
    app.set(of(2, "slider:Threshold"), "-60");
    app.click(of(2, "toggle:Turn Over")); // then a loud sound shuts it
    turns_down("Gate graph");
    app.keep_picture("gate");
}

TEST_CASE("The saturator is set from its card, and shows its curve",
          "[ui][SAT-1][SAT-2][FX-9][UI-163]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Show the chain"});
    app.click({"Fill the window"});
    const auto of = [](const std::string& control) {
        return Path{"Chain", "component:Effect 1 settings", control};
    };
    const auto shows = [&](const std::string& words) {
        app.wait_until({"Chain", "component:Picture", "text:Shown"}, "shows " + words,
                       [&](const Part& part) { return part.value.find(words) != std::string::npos; });
    };
    app.click({"Chain", "+ Device"});
    app.pick({"Saturator"});
    shows("Soft, driven by 0.0 dB");
    app.set(of("slider:Drive"), "18");
    app.set(of("slider:Colour"), "15");
    app.set(of("slider:Bias"), "20");
    app.choose(of("choice:Curve"), "Tube");
    shows("Tube, driven by 18.0 dB");
    app.click(of("toggle:Same Loudness"));
    app.set(of("slider:Output"), "-3");
    app.choose(of("choice:Quality"), "8x");
    app.wait_value(of("choice:Quality"), "8x");
    app.set(of("slider:Mix"), "80");
    app.wait_value(of("slider:Mix"), "80%");
    app.keep_picture("saturator");
}

TEST_CASE("The Classic Filter is set from its card, which goes by its character",
          "[ui][CLF-1][CLF-2][UI-81]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Show the chain"});
    app.click({"Fill the window"});
    const auto of = [](const std::string& control) {
        return Path{"Chain", "component:Effect 1 settings", control};
    };
    app.click({"Chain", "+ Device"});
    app.pick({"Classic Filter"});
    app.wait_value(of("choice:Character"), "Ladder");
    app.set(of("slider:Frequency"), "800");
    app.set(of("slider:Resonance"), "70");
    app.set(of("slider:Drive"), "6");
    app.set(of("slider:Bass Compensation"), "50");
    app.wait_until({"Chain", "component:Picture", "text:Shown"}, "has its resonance",
                   [](const Part& part) { return part.value.starts_with("Loudest at "); });
    app.keep_picture("classic-filter");

    app.choose(of("choice:Character"), "Twin");
    app.set(of("slider:Low Cut"), "100");
    app.set(of("slider:Low Cut Resonance"), "40");
    app.wait_value(of("slider:Resonance"), "70%"); // as it was
    app.wait_gone(of("slider:Bass Compensation"));

    app.choose(of("choice:Character"), "Sweep");
    app.set(of("slider:Shape"), "0");
    app.click(of("toggle:Band Pass"));
    app.wait_gone(of("slider:Low Cut"));

    app.choose(of("choice:Character"), "Low Pass Gate");
    app.set(of("slider:Open"), "60");
    app.set(of("slider:Decay"), "400");
    app.choose(of("choice:Mode"), "Level");
    app.choose(of("choice:Quality"), "8x");
    app.set(of("slider:Mix"), "80");
    app.wait_gone(of("slider:Frequency"));

    app.choose(of("choice:Character"), "Raw");
    app.choose(of("choice:Type"), "Band Pass");
    app.choose(of("choice:Character"), "Howl"); // whose type is another, as it has one more
    app.wait_value(of("choice:Type"), "Low Pass");
    app.choose(of("choice:Type"), "High Pass");
    app.wait_value(of("slider:Frequency"), "800 Hz");

    app.choose(of("choice:Character"), "Diode Ladder");
    app.wait_value(of("choice:Peak"), "At Frequency");
    app.choose(of("choice:Peak"), "Original");

    app.choose(of("choice:Character"), "Ladder");
    app.wait_gone(of("choice:Peak"));
    app.wait_gone(of("choice:Type"));
    app.wait_value(of("slider:Bass Compensation"), "50%");
}

TEST_CASE("The distortion is set from its card", "[ui][DST-1][DST-2][DST-3][UI-163]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Show the chain"});
    app.click({"Fill the window"});
    const auto of = [](const std::string& control) {
        return Path{"Chain", "component:Effect 1 settings", control};
    };
    app.click({"Chain", "+ Device"});
    app.pick({"Distortion"});
    for (const auto& [slider, value] :
         {std::pair{"Drive", "32"}, std::pair{"Low Cut Freq", "100"}, std::pair{"Gain 1", "3"},
          std::pair{"Tightness", "40"}, std::pair{"Gain 2", "-3"}, std::pair{"Low", "2"},
          std::pair{"Middle", "-3"}, std::pair{"High", "2"}, std::pair{"Bits", "6"},
          std::pair{"Rate", "8000"}, std::pair{"Output", "-9"}, std::pair{"Mix", "90"}}) {
        app.set(of("slider:" + std::string(slider)), value);
    }
    app.choose(of("choice:Curve 1"), "Tube");
    app.choose(of("choice:Curve 2"), "Fold");
    app.click(of("toggle:Crush"));
    app.choose(of("choice:Speaker"), "Open Back");
    app.choose(of("choice:Quality"), "2x");
    app.wait_until({"Chain", "component:Picture", "text:Shown"}, "says how it is set",
                   [](const Part& part) {
                       return part.value == "Tube and Fold, driven by 32.0 dB";
                   });
    app.keep_picture("distortion");
}

TEST_CASE("The chorus, the phaser and the flanger are set from their cards",
          "[ui][CHO-1][PHA-1][FLA-1][FX-10][UI-163]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Show the chain"});
    app.click({"Fill the window"});
    const auto of = [](const std::string& control) {
        return Path{"Chain", "component:Effect 1 settings", control};
    };
    const auto shows = [&](const std::string& words) {
        app.wait_until({"Chain", "component:Picture", "text:Shown"}, "shows " + words,
                       [&](const Part& part) { return part.value.find(words) != std::string::npos; });
    };
    const auto next = [&](const std::string& name) {
        app.click({"Chain", "+ Device"});
        app.pick({name});
        app.wait_value({"Chain", "component:Effect 1", "Caption"}, name);
    };
    const auto lfo = [&] {
        app.choose(of("choice:LFO Wave"), "Triangle");
        app.choose(of("choice:LFO Cycle"), "1/2");
        app.click(of("toggle:LFO Sync"));
        app.set(of("slider:LFO Rate"), "0.5");
        app.set(of("slider:Stereo Phase"), "180");
        app.set(of("slider:Mix"), "60");
        app.wait_value(of("slider:Mix"), "60%");
    };

    next("Chorus");
    shows("3 voices a side, 11.0 ms to 17.0 ms late");
    app.choose(of("choice:Voices"), "4");
    app.set(of("slider:Delay"), "20");
    app.set(of("slider:Depth"), "5");
    app.set(of("slider:Feedback"), "20");
    app.set(of("slider:Width"), "150");
    app.set(of("slider:Low Dry"), "200");
    lfo();
    shows("4 voices a side, 15.0 ms to 25.0 ms late");
    app.keep_picture("chorus");

    app.click({"Chain", "component:Effect 1", "Caption"});
    app.press("delete");
    app.wait_gone({"Chain", "component:Effect 1"});
    next("Phaser");
    app.choose(of("choice:Stages"), "8");
    app.set(of("slider:Frequency"), "1000");
    app.set(of("slider:Depth"), "1");
    app.set(of("slider:Follow Input"), "10");
    app.set(of("slider:Feedback"), "40");
    lfo();
    shows("Notches at ");
    app.keep_picture("phaser");

    app.click({"Chain", "component:Effect 1", "Caption"});
    app.press("delete");
    app.wait_gone({"Chain", "component:Effect 1"});
    next("Flanger");
    app.set(of("slider:Delay"), "2");
    app.set(of("slider:Depth"), "1");
    app.set(of("slider:Feedback"), "50");
    lfo();
    shows(" more");
    app.click(of("toggle:Through Zero"));
    app.keep_picture("flanger");
}

TEST_CASE("Effects are put on Main from the mixer",
          "[ui][MIX-7][TRK-2][TRK-3][PLG-4][PLG-20][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    const Path main{"Grid", "track:Main"};
    app.click({"Grid", "track:Audio 1"});
    CHECK_FALSE(app.part(main).selected);
    app.click(main);
    app.wait_until(main, "is selected", [](const Part& part) { return part.selected; });
    app.wait_value({"Chain", "Track"}, "Main");
    // Main takes effects only.
    CHECK(app.part({"Chain", "+ Device"}).enabled);
    app.click({"Chain", "+ Device"});
    app.wait_for({"menu item:Delay"});
    CHECK_FALSE(app.shows({"menu item:CV level"}));
    CHECK_FALSE(app.shows({"menu item:Clock"}));
    app.press("escape");
    app.wait_gone({"menu item:Delay"});
    app.press("delete"); // there is nothing of the Grid to delete
    app.press("ctrl+d");

    const std::string latent = "Evenflow Test Latent Effect";
    app.click({"Chain", "+ Device"});
    app.pick({test_effect + " (CLAP)"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, test_effect);
    app.click({"Chain", "+ Device"});
    app.pick({latent + " (CLAP)"});
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, latent);
    pick_from_card(app, "Effect 2", "Move left");
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, latent);
    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", "component:Effect 2"});
    CHECK(caption(app, "Effect 1") == test_effect);

    // It changes what Main sends out, not what the track plays.
    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 2");
    app.choose({"Transport", "choice:Launch quantization"}, "None");
    launch(app, {"Grid", "slot:Audio 1, 2"});
    const Path track_level{"Mixer", "Audio 1 level", "meter:Peak"};
    const Path main_level{"Mixer", "Main level", "meter:Peak"};
    const auto sounds = [](const Part& part) { return part.value != "silent"; };
    app.wait_until(main_level, "shows the tone", sounds);
    app.click(main);
    app.click({"Chain", "component:Effect 1", "Parameters..."});
    const std::string title = "Main: " + test_effect;
    app.wait_for({"window:Parameters"});
    app.move_window(title, {50, 50});
    app.set({"window:Parameters", "component:Gain", "slider:Value"}, "-60");
    app.close_window(title);
    app.pick_from_menu({"Edit", "Undo Change Gain"});
    app.pick_from_menu({"Edit", "Redo Change Gain"});
    app.wait_until(main_level, "is 60 dB quieter", [](const Part& part) {
        return part.value == "silent" || std::stod(part.value) < -60.0;
    });
    CHECK(app.value(track_level) != "silent");
    const Path power = power_of("Effect 1");
    app.click(power);
    app.wait_until(power, "is off", [](const Part& part) { return !part.on; });
    app.wait_until(main_level, "shows the tone again", [](const Part& part) {
        return part.value != "silent" && std::stod(part.value) > -60.0;
    });

    app.click({"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "Track"}, "Audio 1");
    wait_off(app, main);
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1"}));
}

TEST_CASE("Clear sound ends what goes round in the effects of a track and of Main",
          "[ui][SIG-6][sound]")
{
    AppWindow app{{.sound = true}};
    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 2");
    app.choose({"Transport", "choice:Launch quantization"}, "None");
    widen(app); // after that: at the top of the screen the list is cut off
    const Path clip{"Grid", "slot:Audio 1, 2"};
    const Path track{"Grid", "track:Audio 1"};
    const Path main{"Grid", "track:Main"};
    const Path track_level{"Mixer", "Audio 1 level", "meter:Peak"};
    const Path main_level{"Mixer", "Main level", "meter:Peak"};
    const auto sounds = [](const Part& part) { return part.value != "silent"; };
    const auto is_silent = [](const Part& part) { return part.value == "silent"; };
    const auto add_endless_delay = [&] {
        app.click({"Chain", "+ Device"});
        app.pick({"Delay"});
        app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Delay");
        app.set({"Chain", "component:Effect 1 settings", "slider:Feedback"}, "100");
    };
    const auto play_and_stop = [&](const Path& level) {
        launch(app, clip);
        app.wait_until(level, "shows the tone", sounds);
        app.click({"Grid", "Stop Audio 1"});
        app.wait_until(clip, "has stopped", [](const Part& part) { return !part.on; });
    };

    app.click(track);
    app.wait_value({"Chain", "Track"}, "Audio 1");
    add_endless_delay();
    play_and_stop(track_level);
    app.wait_until(track_level, "still sounds", sounds);
    app.right_click(track);
    app.pick({"Clear sound"});
    app.wait_until(track_level, "is silent", is_silent);
    pick_from_card(app, "Effect 1", "Remove");

    app.click(main);
    app.wait_value({"Chain", "Track"}, "Main");
    add_endless_delay();
    play_and_stop(main_level);
    app.wait_until(track_level, "is silent", is_silent);
    CHECK(sounds(app.part(main_level)));
    app.right_click(main);
    app.pick({"Clear sound"});
    app.wait_until(main_level, "is silent", is_silent);
}

TEST_CASE("A device just added is in sight", "[ui][UI-4]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    add_midi_track(app);
    choose_instrument(app, pitch_and_gate);
    app.wait_for({"Chain", "component:Instrument"});
    app.click({"Chain", "+ Device"});
    app.pick({"CV level"});
    app.wait_for({"Chain", "component:CV level 1"});
    for (const char* const clock : {"Clock 1", "Clock 2", "Clock 3", "Clock 4"}) {
        app.click({"Chain", "+ Device"});
        app.pick({"Clock"});
        app.wait_for({"Chain", std::string("component:") + clock});
    }

    // The rest is a scroll away.
    CHECK_FALSE(app.shows({"Chain", "component:MIDI in"}));
    for (int turn = 0; turn < 40 && !app.shows({"Chain", "component:MIDI in"}); ++turn) {
        app.scroll({"Chain", "component:Clock 4"}, 10);
        if (!app.shows({"Chain", "component:Clock 4"})) {
            break;
        }
    }
    CHECK_FALSE(app.shows({"Chain", "component:Clock 4"}));
}

TEST_CASE("A voice of the pitch and gate device takes a pitch table", "[ui][TUN-10]")
{
    AppWindow app{{.prepare = [](const AppWindow& window) {
        offer_cv_outputs(window);
        const auto file = window.settings() / "audio.conf";
        auto settings = evenflow::app::load_audio_settings(file);
        REQUIRE(settings);
        REQUIRE(settings->set_pitch_table(
            "CV 1", {.name = "Oscillator left", .points = {{0.0, 0.0}, {1.0, 0.01}}}));
        REQUIRE(evenflow::app::save_audio_settings(file, *settings));
    }}};
    add_midi_track(app);
    widen(app);
    choose_instrument(app, pitch_and_gate);
    const Path voice{"Chain", "component:Voice 1"};
    const Path table{"Chain", "component:Voice 1", "Pitch table"};
    pick_for(app, {"Chain", "component:Voice 1", "Pitch output"}, "CV 1", "CV 1");
    app.wait_for(table);
    pick_for(app, table, "Oscillator left", "Oscillator left");
    app.keep_picture("pitch-table");
    // Another output does not have it.
    pick_for(app, {"Chain", "component:Voice 1", "Pitch output"}, "CV 2", "CV 2");
    app.wait_value(table, "Oscillator left (missing)");
    app.click(table);
    app.pick({"None: 1 V per octave"});
    app.wait_gone(table); // there is none to choose
}

TEST_CASE("A Hardware Instrument is joined to a port and an input", "[ui][HWD-1][HWD-2][HWD-8]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    add_midi_track(app);
    widen(app);
    choose_instrument(app, "Hardware Instrument");
    const auto on_card = [](const std::string& part) {
        return Path{"Chain", "component:Instrument", part};
    };
    app.wait_value(on_card("Caption"), "Hardware Instrument");
    app.wait_value(on_card("button:MIDI port"), "MIDI Out");
    pick_for(app, on_card("button:MIDI channel"), "10", "Ch 10");
    app.wait_value(on_card("button:Audio in"), "No audio in");
    pick_for(app, on_card("button:Audio in"), "In 1", "In: In 1");
    pick_for(app, on_card("button:MIDI port"), "None", "No MIDI port");
    app.set(on_card("slider:Gain"), "6");
    app.wait_value(on_card("slider:Gain"), "6.0 dB");
    app.set(on_card("slider:Time"), "2.5");
    app.wait_value(on_card("slider:Time"), "2.5 ms");
    app.click(on_card("button:Measure"));
    app.wait_until({"Chain", "Message"}, "says what is needed first", [](const Part& part) {
        return part.value.find("Choose where it sends to") != std::string::npos;
    });
    app.keep_picture("hardware-instrument");

    // The pitch and gate device has such an input too.
    choose_instrument(app, pitch_and_gate);
    app.wait_value(on_card("Caption"), "Pitch and gate");
    CHECK_FALSE(app.part(on_card("button:Measure")).enabled);
    pick_for(app, on_card("button:Audio in"), "In 2", "In: In 2");
    app.set(on_card("slider:Gain"), "-6");
    app.wait_value(on_card("slider:Gain"), "-6.0 dB");
    app.keep_picture("pitch-gate-audio-in");
}

TEST_CASE("A Hardware Effect is joined to an output and an input",
          "[ui][HWD-4][HWD-5][HWD-8][UI-151]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Hardware Effect"});
    const auto on_card = [](const std::string& part) {
        return Path{"Chain", "component:Effect 1", part};
    };
    app.wait_value(on_card("Caption"), "Hardware Effect");
    app.wait_value(on_card("button:Audio out"), "No audio out");
    pick_for(app, on_card("button:Audio in"), "In 1", "In: In 1");
    for (const char* const setting : {"Send", "Return"}) {
        app.set(on_card("slider:" + std::string(setting)), "-6");
        app.wait_value(on_card("slider:" + std::string(setting)), "-6.0 dB");
    }
    app.set(on_card("slider:Mix"), "50");
    app.wait_for(on_card("Level out"));
    app.wait_for(on_card("Level in"));
    app.click(on_card("button:Measure"));
    app.wait_until({"Chain", "Message"}, "says what is needed first", [](const Part& part) {
        return part.value.find("Choose where it sends to") != std::string::npos;
    });
    app.keep_picture("hardware-effect");
}

TEST_CASE("The pitch and gate device has voices, outputs and settings",
          "[ui][CV-10][CV-11][CV-12][CV-13][CV-14][CV-15][UI-21]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    add_midi_track(app);
    widen(app);
    choose_instrument(app, pitch_and_gate);
    app.wait_value({"Chain", "component:Instrument", "Caption"},
                   "Pitch and gate");

    const Path voices{"Chain", "component:Instrument", "Voices"};
    const Path allocation{"Chain", "component:Instrument", "Voice allocation"};
    CHECK_FALSE(app.part(allocation).enabled);
    app.wait_value(voices, "1 voice");
    pick_for(app, voices, "2", "2 voices");
    app.wait_for({"Chain", "component:Voice 2"});
    for (const char* name : {"Reuse", "Lowest", "Rotate"}) {
        pick_for(app, allocation, name, name);
    }

    pick_for(app, {"Chain", "component:Voice 1", "Pitch output"}, "CV 1", "CV 1");
    pick_for(app, {"Chain", "component:Voice 1", "Gate output"}, "CV 2", "CV 2");
    pick_for(app, {"Chain", "component:Voice 1", "Velocity output"}, "CV 3", "CV 3");
    pick_for(app, {"Chain", "component:Voice 1", "Pressure output"}, "CV 4", "CV 4");
    pick_for(app, {"Chain", "component:Voice 1", "Slide output"}, "CV 4", "CV 4");
    pick_for(app, {"Chain", "component:Voice 2", "Pitch output"}, "CV 4", "CV 4");
    pick_for(app, {"Chain", "component:Voice 2", "Pitch output"}, "None: send nothing",
             "None");

    struct Setting {
        const char* card;
        const char* name;
        const char* typed;
        const char* shown;
        const char* start;
    };
    for (const Setting& setting : std::vector<Setting>{
             {"Instrument", "Ref note", "C3", "C3", "C4"},
             {"Instrument", "Transpose", "-12", "-12 st", "0 st"},
             {"Instrument", "Fine tune", "25", "25.0 ct", "0.0 ct"},
             {"Instrument", "Bend range", "12", "12.0 st", "2.0 st"},
             {"Instrument", "Gate level", "8", "8.00 V", "5.00 V"},
             {"Instrument", "Vel max", "4", "4.00 V", "5.00 V"},
             {"Instrument", "Retrigger", "5", "5.0 ms", "2.0 ms"},
         }) {
        INFO(setting.name);
        const Path slider{"Chain", std::string{"component:"} + setting.card,
                          std::string{"slider:"} + setting.name};
        CHECK(app.value(slider) == setting.start);
        app.set(slider, setting.typed);
        app.wait_value(slider, setting.shown);
        app.press("ctrl+z");
        app.wait_value(slider, setting.start);
    }

    pick_from_card(app, "Instrument", "Remove");
    app.wait_gone({"Chain", "component:Instrument"});
}

TEST_CASE("CV level devices and clocks are set up", "[ui][CV-20][CV-30][CV-31][CV-32][REC-42][UI-21]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    app.click({"Grid", "track:Audio 1"});
    widen(app);
    app.click({"Chain", "+ Device"});
    app.pick({"CV level"});
    const Path level{"Chain", "component:CV level 1", "slider:Level"};
    app.wait_value(level, "0.00 V");
    app.set(level, "3.5");
    app.wait_value(level, "3.50 V");
    app.set(level, "50");
    app.wait_value(level, "10.00 V"); // the output's span
    pick_for(app, {"Chain", "component:CV level 1", "Output"}, "CV 3", "CV 3");
    const Path sound{"Chain", "component:CV level 1", "Sound as a voltage"};
    app.click(sound);
    app.wait_until(sound, "is on", [](const Part& part) { return part.on; });

    app.click({"Chain", "+ Device"});
    app.pick({"Clock"});
    const std::string clock = "component:Clock 1";
    const Path rate{"Chain", clock, "choice:Rate"};
    const Path width{"Chain", clock, "slider:Pulse width"};
    const Path unit{"Chain", clock, "choice:Pulse width unit"};
    app.choose(rate, "24 PPQ");
    app.wait_value(rate, "24 PPQ");
    app.set(width, "25");
    app.wait_value(width, "25%");
    app.choose(unit, "ms");
    app.wait_value(width, "5.0 ms");
    app.set(width, "12");
    app.wait_value(width, "12.0 ms");
    pick_for(app, {"Chain", clock, "Output"}, "CV 1", "CV 1");
    pick_for(app, {"Chain", clock, "Reset output"}, "CV 2", "CV 2");
    pick_for(app, {"Chain", clock, "Run output"}, "CV 4", "CV 4");
    const Path reset{"Chain", clock, "slider:Reset width"};
    app.set(reset, "20");
    app.wait_value(reset, "20.0 ms");

    pick_from_card(app, "CV level 1", "Remove");
    app.wait_gone({"Chain", "component:CV level 1"});
    pick_from_card(app, "Clock 1", "Remove");
    app.wait_gone({"Chain", clock});
}

TEST_CASE("What a MIDI Track plays from and sends to is chosen",
          "[ui][TRK-10][TRK-11][TRK-12][REC-13][MPE-9][sound]")
{
    AppWindow app{{.sound = true}};
    add_midi_track(app);
    app.wait_for({"Chain", "component:Notes"});
    const Path in{"Chain", "component:MIDI in", "Port"};
    pick_for(app, in, "MIDI In", "MIDI In");
    pick_for(app, in, "All ports", "All ports");
    const Path in_channel{"Chain", "component:MIDI in", "Channel"};
    pick_for(app, in_channel, "16", "Ch 16");
    pick_for(app, in_channel, "All channels", "All ch");
    const Path monitor{"Chain", "component:MIDI in", "Monitor"};
    for (const char* name : {"On", "Off", "Auto"}) {
        pick_for(app, monitor, name, name);
    }
    app.click(monitor);
    app.pick({"Placed as heard"});
    app.pick_from_menu({"Edit", "Undo Place Recordings"});

    const Path out{"Chain", "component:MIDI out", "Port"};
    const Path out_channel{"Chain", "component:MIDI out", "Channel"};
    CHECK_FALSE(app.part(out_channel).enabled);
    pick_for(app, out, "MIDI Out", "MIDI Out");
    pick_for(app, {"Chain", "component:MIDI out", "Channel"}, "MPE", "MPE");
    const Path zone{"Chain", "component:MIDI out", "MPE zone"};
    app.wait_value(zone, "Low 15, \xC2\xB1" "48");
    app.click(zone);
    app.pick({"Upper zone: channels 16 and down"});
    app.wait_value(zone, "Up 15, \xC2\xB1" "48");
    app.click(zone);
    app.pick({"Channels for notes", "7"});
    app.wait_value(zone, "Up 7, \xC2\xB1" "48");
    app.click(zone);
    app.pick({"Bend range", "\xC2\xB1" "24 semitones"});
    app.wait_value(zone, "Up 7, \xC2\xB1" "24");
    pick_for(app, {"Chain", "component:MIDI out", "Channel"}, "2", "Ch 2");
    app.wait_gone(zone);
    pick_for(app, out_channel, "10", "Ch 10");
    pick_for(app, out, "None: send nowhere", "No port");
}

TEST_CASE("A MIDI Track takes another's notes, and plays its Instrument",
          "[ui][TRK-26][TRK-27][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    add_midi_track(app);
    choose_instrument(app, test_instrument + " (CLAP)");
    app.wait_value({"Chain", "component:Instrument", "Caption"}, test_instrument);
    add_midi_track(app, "MIDI 2");

    const Path out{"Chain", "component:MIDI out", "Port"};
    CHECK(app.value(out) == "No port");
    pick_for(app, out, "MIDI 1", "MIDI 1");
    pick_for(app, {"Chain", "component:MIDI out", "Channel"}, "2", "Ch 2");
    const Path in{"Chain", "component:MIDI in", "Port"};
    const Path in_channel{"Chain", "component:MIDI in", "Channel"};
    pick_for(app, in, "MIDI 1", "MIDI 1");
    app.wait_until(in_channel, "is not for another track's notes",
                   [](const Part& part) { return !part.enabled; });

    // Back on the first, the second is listed with the loop, and not to be chosen.
    app.click({"Grid", "track:MIDI 1"});
    app.wait_value({"Chain", "component:Instrument", "Caption"}, test_instrument);
    const Path item{"menu item:MIDI 2 (closes a loop: MIDI 2 > MIDI 1 > MIDI 2)"};
    app.click(in);
    app.wait_for(item);
    CHECK_FALSE(app.part(item).enabled);
    app.press("escape");
    app.wait_gone(item);
    CHECK(app.value(in) == "All ports");
}

TEST_CASE("Plugins open windows of their own, shown and hidden together", "[ui][PLG-30][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true, .plugin_editor = "yes"}};
    add_midi_track(app);
    choose_instrument(app, test_instrument + " (CLAP)");
    app.wait_value({"Chain", "component:Instrument", "Caption"}, test_instrument);
    const auto open = [&](const std::string& plugin) {
        for (const std::string& title : app.window_titles()) {
            if (title == "MIDI 1 – " + plugin) {
                return true;
            }
        }
        return false;
    };
    app.wait_until({"Chain", "component:Instrument", "Editor"}, "can be clicked",
                   [](const Part& part) { return part.enabled; });
    app.click({"Chain", "component:Instrument", "Editor"});
    app.wait_until("the Instrument's window opens", [&] { return open(test_instrument); });

    app.click({"Chain", "+ Device"});
    app.pick({test_effect + " (VST3)"});
    app.wait_until({"Chain", "component:Effect 1", "Editor"}, "can be clicked",
                   [](const Part& part) { return part.enabled; });
    app.click({"Chain", "component:Effect 1", "Editor"});
    app.wait_until("the effect's window opens", [&] { return open(test_effect); });
    CHECK(open(test_instrument));

    app.pick_from_menu({"View", "Hide Plugin Windows"});
    app.wait_until("both are hidden",
                   [&] { return !open(test_instrument) && !open(test_effect); });
    app.press("ctrl+shift+e");
    app.wait_until("both are back", [&] { return open(test_instrument) && open(test_effect); });
    app.close_window("MIDI 1 – " + test_instrument);
    app.wait_until("one is closed", [&] { return !open(test_instrument); });
    CHECK(open(test_effect));
}

TEST_CASE("A plugin without a window says so", "[ui][PLG-30][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({test_effect + " (CLAP)"});
    app.wait_until({"Chain", "component:Effect 1", "Editor"}, "can be clicked",
                   [](const Part& part) { return part.enabled; });
    app.click({"Chain", "component:Effect 1", "Editor"});
    app.wait_value({"Chain", "Message"},
                   "Could not open the plugin's window: the plugin has no editor of its own");
}

TEST_CASE("Without an audio device a plugin says why it is not loaded", "[ui][PLG-13]")
{
    AppWindow app{{.test_plugins = true}};
    add_midi_track(app);
    choose_instrument(app, test_instrument + " (CLAP)");
    app.wait_value({"Chain", "component:Instrument", "State"}, "Missing");
    app.wait_value({"Chain", "component:Instrument", "Why"},
                   "Not loaded: there is no audio device");
    CHECK_FALSE(app.part({"Chain", "component:Instrument", "Parameters..."}).enabled);
    CHECK_FALSE(app.part({"Chain", "component:Instrument", "Editor"}).enabled);
}

TEST_CASE("A menu with nothing to choose from says so", "[ui][PLG-4][TRK-3]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    const Path nothing = {"menu:", "menu item:No plugins of this kind found"};
    app.wait_until("the plugins have been looked for", [&] {
        app.click({"Chain", "+ Device"});
        app.wait_for({"menu:"});
        const bool told = app.shows(nothing);
        if (!told) {
            app.press("escape");
            app.wait_gone({"menu:"});
        }
        return told;
    });
    CHECK_FALSE(app.part(nothing).enabled);
    app.press("escape");
    app.wait_gone({"menu:"});

    add_midi_track(app);
    widen(app);
    choose_instrument(app, pitch_and_gate);
    app.click({"Chain", "component:Voice 1", "Pitch output"});
    app.wait_for({"menu:", "menu item:Nothing to choose from"});
    CHECK_FALSE(app.part({"menu:", "menu item:Nothing to choose from"}).enabled);
}

TEST_CASE("The filter is set from its card",
          "[ui][FX-1][FX-2][FX-4][FLT-1][FLT-2][FLT-4][FLT-5][UI-21]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Filter"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Filter");
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Parameters..."}));
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1", "Editor"}));

    const std::string settings = "component:Effect 1 settings";
    const Path type{"Chain", settings, "choice:Type"};
    const Path slope{"Chain", settings, "choice:Slope"};
    const Path frequency{"Chain", settings, "slider:Frequency"};
    const Path resonance{"Chain", settings, "slider:Resonance"};
    const Path drive{"Chain", settings, "slider:Drive"};
    const Path envelope{"Chain", settings, "slider:Envelope"};
    const Path attack{"Chain", settings, "slider:Attack"};
    const Path lfo{"Chain", settings, "slider:LFO"};
    const Path sync{"Chain", settings, "toggle:LFO Sync"};
    const Path rate{"Chain", settings, "slider:LFO Rate"};
    const Path phase{"Chain", settings, "slider:Stereo Phase"};
    const Path mix{"Chain", settings, "slider:Mix"};

    app.wait_value(type, "Low Pass");
    app.choose(type, "Band Pass");
    app.wait_value(type, "Band Pass");
    app.wait_value(slope, "24 dB/oct");
    app.choose(slope, "12 dB/oct");
    app.wait_value(slope, "12 dB/oct");

    app.set(frequency, "800");
    app.wait_value(frequency, "800 Hz");
    app.set(resonance, "60");
    app.wait_value(resonance, "60%");
    app.set(drive, "6");
    app.wait_value(drive, "6.0 dB");
    app.set(envelope, "-2");
    app.wait_value(envelope, "-2.00 oct");
    app.set(attack, "20");
    app.wait_value(attack, "20 ms");
    const Path release{"Chain", settings, "slider:Release"};
    app.set(release, "300");
    app.wait_value(release, "300 ms");
    const Path wave{"Chain", settings, "choice:LFO Wave"};
    app.choose(wave, "Square");
    app.wait_value(wave, "Square");
    const Path cycle{"Chain", settings, "choice:LFO Cycle"}; // a note value, with Sync
    app.choose(cycle, "1/8");
    app.wait_value(cycle, "1/8");
    app.set(lfo, "1.5");
    app.wait_value(lfo, "1.50 oct");

    wait_on(app, sync);
    app.click(sync);
    wait_off(app, sync);
    app.set(rate, "3");
    app.wait_value(rate, "3.00 Hz");
    app.set(phase, "90");
    app.wait_value(phase, "90\u00b0");
    app.set(mix, "50");
    app.wait_value(mix, "50%");
    app.press("ctrl+z");
    app.wait_value(mix, "100%");

    app.click(power_of("Effect 1"));
    app.wait_value({"Chain", "component:Effect 1", "State"}, "Off");
    pick_from_card(app, "Effect 1", "Remove");
    app.wait_gone({"Chain", settings});
}

TEST_CASE("Cards are folded, and eight of them fit beside each other", "[ui][UI-81][UI-82]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    const std::vector<std::string> names{"Utility", "EQ", "Parametric EQ", "Compressor",
                                         "Filter", "Delay", "Reverb", "Utility"};
    for (std::size_t n = 0; n < names.size(); ++n) {
        app.click({"Chain", "+ Device"});
        app.pick({names[n]});
        const std::string card = "Effect " + std::to_string(n + 1);
        app.wait_value({"Chain", "component:" + card, "Caption"}, names[n]);
        app.click({"Chain", card + " head", "Fold " + names[n]});
        app.wait_for({"Chain", card + " head", "Open " + names[n]});
        CHECK_FALSE(app.shows({"Chain", "component:" + card + " settings"}));
    }
    // All of them are in sight, in full.
    for (std::size_t n = 0; n < names.size(); ++n) {
        const Part card = app.part({"Chain", "component:Effect " + std::to_string(n + 1)});
        CHECK(card.width == 40);
    }
    // One that is folded is still switched off and on.
    app.click(power_of("Effect 5"));
    app.wait_value({"Chain", "component:Effect 5", "State"}, "Off");

    // Open again, it has its settings where they were.
    app.click({"Chain", "Effect 6 head", "Open Delay"});
    app.wait_value({"Chain", "component:Effect 6 settings", "slider:Mix"}, "30%");
}

TEST_CASE("A card has its picture when the area is tall enough", "[ui][UI-81][FX-8]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Reverb"});
    app.wait_for({"Chain", "component:Effect 1 settings", "slider:Decay"});
    const Path shown{"Chain", "component:Effect 1", "component:Picture", "text:Shown"};
    CHECK_FALSE(app.shows(shown));
    app.click({"Fill the window"});
    app.wait_value(shown, "60 dB down after 2.0 s, the highs after 1.0 s");
    app.set({"Chain", "component:Effect 1 settings", "slider:Decay"}, "4");
    app.wait_value(shown, "60 dB down after 4.0 s, the highs after 2.0 s");
}

TEST_CASE("The strip of the whole chain goes to a Device", "[ui][UI-82]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    for (const char* const name : {"Filter", "Delay", "Compressor", "Reverb", "EQ"}) {
        app.click({"Chain", "+ Device"});
        app.pick({name});
        app.wait_for({"Chain", std::string("block:") + name});
    }
    CHECK(app.shows({"Chain", "Whole chain"}));
    CHECK(app.shows({"Chain", "component:Cards"}));
    // The last was added last, and is in sight; the first is not.
    app.wait_value({"Chain", "block:EQ"}, "in sight");
    CHECK(app.value({"Chain", "block:Filter"}).empty());
    app.click({"Chain", "block:Filter"});
    app.wait_value({"Chain", "block:Filter"}, "in sight");
    app.wait_for({"Chain", "component:Effect 1 settings", "slider:Resonance"});
    CHECK(app.value({"Chain", "block:EQ"}).empty());
}

TEST_CASE("A card is dragged by its head, and copied from its menu", "[ui][UI-82]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    for (const char* const name : {"Utility", "Delay", "Filter"}) {
        app.click({"Chain", "+ Device"});
        app.pick({name});
        app.wait_for({"Chain", std::string("block:") + name});
    }
    app.drag_to({"Chain", "component:Effect 3", "Caption"}, {"Chain", "component:Effect 1", "Caption"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Filter");
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, "Utility");
    app.press("ctrl+z");
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Utility");

    app.set({"Chain", "component:Effect 1 settings", "slider:Gain"}, "-3");
    pick_from_card(app, "Effect 1", "Duplicate");
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, "Utility");
    app.wait_value({"Chain", "component:Effect 2 settings", "slider:Gain"}, "-3.0 dB");
    app.wait_value({"Chain", "component:Effect 3", "Caption"}, "Delay");
}

TEST_CASE("A card is renamed, and goes to another track by its menu and by the mouse",
          "[ui][DEV-9][TRK-40][UI-82]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "+ Track"});
    app.pick({"Add Audio Track"});
    app.wait_for({"Grid", "track:Audio 2"});
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    const Path caption{"Chain", "component:Effect 1", "Caption"};
    app.wait_value(caption, "Utility");
    pick_from_card(app, "Effect 1", "Rename...");
    app.wait_for({"dialog:Rename Device", "Device name"});
    app.enter({"dialog:Rename Device", "Device name"}, "Warmth");
    app.wait_value(caption, "Warmth");
    app.keep_picture("device-renamed");

    app.click({"Chain", "component:Effect 1", "Device menu"});
    app.pick({"Move to", "Main"});
    app.wait_gone({"Chain", "component:Effect 1"});
    app.press("ctrl+z");
    app.wait_value(caption, "Warmth");

    app.drag_to(caption, {"Grid", "track:Audio 2"});
    app.wait_gone({"Chain", "component:Effect 1"});
    app.click({"Grid", "track:Audio 2"});
    app.wait_value(caption, "Warmth");
}

TEST_CASE("Effect Stacks are added, opened, layered and left",
          "[ui][STK-1][STK-5][UI-32][UI-84]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    const Path path{"Chain", "component:Path", "Caption"};
    const auto in_layer = [](int n, const std::string& part) {
        return Path{"Chain", "component:Layer " + std::to_string(n), part};
    };
    app.wait_value(path, "Audio 1 > Effect Stack > Layer 1");
    app.wait_value(in_layer(1, "Layer name"), "Layer 1");
    app.wait_for(in_layer(1, "marker:Selected"));
    app.wait_value({"Chain", "Chain title"}, "Chain of Layer 1");

    // What is added now goes in the Layer.
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    app.wait_for({"Chain", "component:Effect 1 settings"});

    app.click({"Chain", "component:Path", "+ Layer"});
    app.wait_for(in_layer(2, "marker:Selected"));
    app.wait_gone({"Chain", "component:Effect 1"});
    app.double_click(in_layer(2, "Layer name"));
    app.press("ctrl+a");
    app.type("Wet");
    app.press("return");
    app.wait_value(path, "Audio 1 > Effect Stack > Wet");
    app.click(in_layer(1, "Layer name"));
    app.wait_for({"Chain", "component:Effect 1 settings"});

    // The menu of a Layer: the copy comes after it, and is shown.
    app.click(in_layer(1, "Layer menu"));
    app.pick({"Duplicate"});
    app.wait_value(in_layer(2, "Layer name"), "Layer 2");
    app.wait_for(in_layer(2, "marker:Selected"));
    app.wait_value(in_layer(3, "Layer name"), "Wet");
    CHECK(app.shows({"Chain", "component:Effect 1"}));
    app.click(in_layer(2, "Layer menu"));
    app.pick({"Move later"});
    app.wait_value(in_layer(3, "Layer name"), "Layer 2");
    app.click(in_layer(3, "Layer menu"));
    app.pick({"Move earlier"});
    app.wait_value(in_layer(2, "Layer name"), "Layer 2");
    app.click(in_layer(1, "Layer menu"));
    app.pick({"Colour", "Red"});
    app.wait_until(in_layer(1, "marker:Colour"), "red",
                   [](const Part& part) { return part.colour == "DC3C3C"; });
    app.click(in_layer(1, "Layer menu"));
    app.pick({"Colour", "Default"});
    app.wait_gone(in_layer(1, "marker:Colour"));
    app.click(in_layer(2, "Layer menu"));
    app.pick({"Remove"});
    app.wait_gone({"Chain", "component:Layer 3"});
    app.wait_value(in_layer(2, "Layer name"), "Wet");

    // Out to the track's chain, where the Stack is a card of its own, and in again.
    app.click({"Chain", "component:Path", "Out"});
    const Path stack{"Chain", "component:Effect 1", "Caption"};
    app.wait_value(stack, "Effect Stack");
    app.wait_value({"Chain", "component:Effect 1", "text:Layers"}, "2 Layers");
    app.wait_gone({"Chain", "component:Path"});
    app.click({"Chain", "component:Effect 1", "Open"});
    app.wait_value(path, "Audio 1 > Effect Stack > Layer 1");
    app.click({"Chain", "component:Path", "Out"});
    app.wait_value(stack, "Effect Stack");
    // Along the chain, and its device taken out of it.
    app.click({"Chain", "+ Device"});
    app.pick({"Reverb"});
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, "Reverb");
    app.click({"Chain", "component:Effect 1", "Device menu"});
    app.pick({"Move right"});
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, "Effect Stack");
    app.click({"Chain", "component:Effect 2", "Device menu"});
    app.pick({"Move left"});
    app.wait_value(stack, "Effect Stack");
    app.click({"Chain", "component:Effect 2", "Device menu"});
    app.pick({"Remove"});
    app.wait_gone({"Chain", "component:Effect 2"});
    app.click({"Chain", "component:Effect 1", "Open"});
    app.click(in_layer(2, "Layer menu"));
    app.pick({"Remove"});
    app.wait_gone({"Chain", "component:Layer 2"});
    app.click({"Chain", "component:Path", "Out"});
    app.click({"Chain", "component:Effect 1", "Device menu"});
    app.pick({"Unstack"});
    app.wait_value(stack, "Utility");
    app.pick_from_menu({"Edit", "Undo Unstack"});
    app.wait_value(stack, "Effect Stack");
    app.click(power_of("Effect 1"));
    app.wait_value({"Chain", "component:Effect 1", "text:State"}, "Off");
    app.click({"Chain", "component:Effect 1", "Device menu"});
    app.pick({"Remove"});
    app.wait_gone({"Chain", "component:Effect 1"});
    app.press("ctrl+z");
    app.wait_value({"Chain", "component:Effect 1", "text:State"}, "Off");
}

TEST_CASE("A Layer's strip is set, and its meter shows what it plays",
          "[ui][STK-10][STK-11][UI-32][UI-84][sound]")
{
    AppWindow app{{.sound = true}};
    app.choose({"Transport", "choice:Launch quantization"}, "None");
    widen(app);
    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 1");
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    const Path card{"Chain", "component:Layer 1"};
    const auto part = [&](const std::string& name) {
        Path path = card;
        path.push_back(name);
        return path;
    };
    app.wait_for(part("slider:Layer volume"));

    app.set(part("slider:Layer volume"), "-6");
    app.wait_value(part("slider:Layer volume"), "-6.0 dB");
    app.set(part("slider:Layer pan"), "-30");
    app.wait_value(part("slider:Layer pan"), "-30%");
    app.press("ctrl+z");
    app.wait_value(part("slider:Layer pan"), "0%");

    const Path peak{"Chain", "component:Layer 1", "Layer level", "meter:Peak"};
    CHECK(app.value(peak) == "silent");
    launch(app, {"Grid", "slot:Audio 1, 1"});
    app.click({"Grid", "track:Audio 1"}); // the clip was shown
    app.wait_until(peak, "shows the tone", [](const Part& shown) { return shown.value != "silent"; });

    app.click(part("Mute"));
    app.wait_until(part("Mute"), "on", [](const Part& shown) { return shown.on; });
    app.click(part("Solo"));
    app.wait_until(part("Solo"), "on", [](const Part& shown) { return shown.on; });
    app.click(part("Mute"));
    app.wait_until(part("Mute"), "off", [](const Part& shown) { return !shown.on; });
}

TEST_CASE("Devices are selected, stacked and unstacked, and an Instrument Stack is chosen",
          "[ui][STK-1][STK-2][UI-32][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    add_midi_track(app);
    widen(app);
    const Path instrument{"Chain", "component:Instrument"};
    const auto in = [](Path card, const std::string& part) {
        card.push_back(part);
        return card;
    };
    choose_instrument(app, test_instrument + " (CLAP)");
    app.wait_value(in(instrument, "Caption"), test_instrument);
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    app.wait_for({"Chain", "component:Effect 1"});
    CHECK_FALSE(app.shows({"Chain", "Stack these"})); // nothing is selected

    // A click on a card's text selects its device, and with Shift all from there to it.
    app.click(in(instrument, "Caption"));
    app.wait_for(in(instrument, "marker:Selected"));
    app.click({"Chain", "component:Effect 1", "Caption"}, "shift");
    app.wait_for({"Chain", "component:Effect 1", "marker:Selected"});
    app.click({"Chain", "Stack these"});
    app.wait_value(in(instrument, "Caption"), "Instrument Stack");
    app.wait_value(in(instrument, "text:Layers"), "1 Layer");
    app.wait_gone({"Chain", "component:Effect 1"});

    app.click(in(instrument, "Open"));
    app.wait_value({"Chain", "component:Path", "Caption"},
                   "MIDI 1 > Instrument Stack > Layer 1");
    app.wait_value(in(instrument, "Caption"), test_instrument);
    app.wait_for({"Chain", "component:Effect 1"});
    CHECK_FALSE(app.shows({"Chain", "component:MIDI in"}));
    app.click({"Chain", "component:Path", "Out"});
    app.click(in(instrument, "Device menu"));
    app.pick({"Unstack"});
    app.wait_for({"Chain", "component:Effect 1"});
    app.wait_value(in(instrument, "Caption"), test_instrument);

    // One chosen from the menu starts with an empty Layer, which takes an Instrument.
    app.click(in(instrument, "Choose"));
    app.pick({"Instrument Stack"});
    app.wait_value({"Chain", "component:Path", "Caption"},
                   "MIDI 1 > Instrument Stack > Layer 1");
    app.wait_gone(instrument);
    app.click({"Chain", "component:Path", "Out"});
    app.wait_value(in(instrument, "Caption"), "Instrument Stack");
    app.wait_value(in(instrument, "text:Layers"), "1 Layer");
    app.click(power_of("Instrument"));
    app.wait_value(in(instrument, "text:State"), "Off");
    app.click(in(instrument, "Device menu"));
    app.pick({"Remove"});
    app.wait_gone(instrument);
}

TEST_CASE("A Layer's zones are dragged over a keyboard, and typed",
          "[ui][STK-20][STK-21][UI-33][UI-84][UI-21]")
{
    AppWindow app;
    add_midi_track(app);
    widen(app);
    app.click({"Chain", "+ Device"});
    app.pick({"Instrument Stack"});
    const auto in_zones = [](const std::string& part) {
        return Path{"Chain", "component:Zones", part};
    };
    app.wait_value(in_zones("slider:Lowest"), "C-1");
    app.wait_value(in_zones("slider:Highest"), "G9");

    app.set(in_zones("slider:Lowest"), "C3");
    app.wait_value(in_zones("marker:Lowest handle"), "C3");
    app.set(in_zones("slider:Highest"), "84");
    app.wait_value(in_zones("slider:Highest"), "C6");
    app.set(in_zones("slider:Fade in"), "12");
    app.wait_value(in_zones("marker:Fade in handle"), "12");

    // Each handle is dragged, and follows the mouse; one drag is one step.
    const auto dragged = [&](const std::string& part, int dx, const std::string& before) {
        const Path handle = in_zones("marker:" + part + " handle");
        const int from = app.part(handle).x;
        app.drag(handle, dx, 0);
        app.wait_until(in_zones("slider:" + part), "is dragged",
                       [&](const Part& shown) { return shown.value != before; });
        app.wait_until(handle, "is under the mouse", [&](const Part& shown) {
            return std::abs(shown.x - from - dx) <= 4; // a key is 4 to 5 wide
        });
        app.press("ctrl+z");
        app.wait_value(in_zones("slider:" + part), before);
    };
    dragged("Lowest", -40, "C3");
    dragged("Highest", 40, "C6");
    dragged("Fade in", 30, "12");
    dragged("Fade out", -30, "0");
    app.wait_value(in_zones("slider:Fade in"), "12");

    // The velocities have a zone of their own.
    app.click(in_zones("Velocity"));
    app.wait_value(in_zones("slider:Lowest"), "1");
    app.wait_value(in_zones("slider:Fade in"), "0");
    app.set(in_zones("slider:Highest"), "64");
    app.wait_value(in_zones("marker:Highest handle"), "64");
    app.click(in_zones("Selector"));
    app.wait_value(in_zones("slider:Highest"), "127");
    app.click(in_zones("Keys"));
    app.wait_value(in_zones("slider:Highest"), "C6");

    // The Layers of an Effect Stack have the selector's zone only.
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    app.wait_value({"Chain", "component:Path", "Caption"},
                   "MIDI 1 > Instrument Stack > Layer 1 > Effect Stack > Layer 1");
    app.wait_value(in_zones("slider:Highest"), "127");
    app.set(in_zones("slider:Highest"), "20");
    app.wait_value(in_zones("marker:Highest handle"), "20");
    // Back in the Instrument Stack, its keys are shown again.
    app.click({"Chain", "component:Path", "Out"});
    app.wait_value(in_zones("slider:Highest"), "C6");
}

TEST_CASE("A Stack in a Stack is opened, and left by the path", "[ui][STK-3][UI-32][UI-84]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    const Path path{"Chain", "component:Path", "Caption"};
    app.wait_value(path, "Audio 1 > Effect Stack > Layer 1");
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    app.wait_value(path, "Audio 1 > Effect Stack > Layer 1 > Effect Stack > Layer 1");

    // What is the whole Stack's is on the path too.
    app.click({"Chain", "component:Path", "Presets"});
    app.pick({"Save as Default"});
    app.wait_until("the inner Stack is the default", [&] {
        return std::filesystem::exists(app.settings() / "Defaults")
               && !std::filesystem::is_empty(app.settings() / "Defaults");
    });

    // To the outer Stack's Layer, whose chain has the inner Stack's card.
    app.click({"Chain", "component:Path", "Out"});
    app.wait_value(path, "Audio 1 > Effect Stack > Layer 1");
    app.click({"Chain", "component:Effect 1", "Open"});
    app.wait_value(path, "Audio 1 > Effect Stack > Layer 1 > Effect Stack > Layer 1");
    // And all the way, by the step of the track.
    app.click({"Chain", "component:Path", "button:Audio 1"});
    app.wait_gone({"Chain", "component:Path"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect Stack");
}

TEST_CASE("A click on another Layer's zone shows that Layer", "[ui][UI-33][UI-84]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    app.click({"Chain", "component:Path", "+ Layer"});
    app.wait_for({"Chain", "component:Layer 2", "marker:Selected"});
    app.wait_value({"Chain", "component:Zones", "block:Layer 1"}, "0 to 127");
    app.click({"Chain", "component:Zones", "block:Layer 1"});
    app.wait_for({"Chain", "component:Layer 1", "marker:Selected"});
}

TEST_CASE("Devices, Layers, Modulators and tracks are copied and pasted", "[ui][PRJ-42][UI-20]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    app.wait_for({"Chain", "component:Effect 1"});

    // A device, by the keys; Duplicate goes to it too, not to the track.
    app.click({"Chain", "component:Effect 1", "Caption"});
    app.press("ctrl+c");
    app.press("ctrl+v");
    app.wait_for({"Chain", "component:Effect 2"});
    app.press("ctrl+d");
    app.wait_for({"Chain", "component:Effect 3"});
    // And so does Delete, by the key and by the menu.
    app.press("delete");
    app.wait_gone({"Chain", "component:Effect 3"});
    app.click({"Chain", "component:Effect 2", "Caption"});
    app.pick_from_menu({"Edit", "Delete"});
    app.wait_gone({"Chain", "component:Effect 2"});
    CHECK(app.shows({"Grid", "track:Audio 1"}));

    // A track, by the menu.
    app.click({"Grid", "track:Audio 1"});
    app.pick_from_menu({"Edit", "Copy"});
    app.pick_from_menu({"Edit", "Paste Track"});
    app.wait_for({"Grid", "track:Audio 1 copy"});
    CHECK(app.shows({"Chain", "component:Effect 1"}));

    // A Modulator, on the track pasted.
    show_modules(app);
    app.click({"CV of the Project"});
    add_source(app, "LFO", "Project LFO 1");
    app.click({"component:CV", "Mappings title"});
    app.press("ctrl+c");
    app.press("ctrl+v");
    app.wait_value({"Module owner"}, "Audio 1 copy");
    app.pick_from_menu({"Edit", "Undo Paste LFO"});
    show_chain(app);

    // A Layer, by its menu.
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    app.click({"Chain", "component:Layer 1", "Layer menu"});
    app.pick({"Copy"});
    app.pick_from_menu({"Edit", "Paste Layer"});
    app.wait_for({"Chain", "component:Layer 2"});
}

TEST_CASE("A device is switched between its states A and B, which are made the same",
          "[ui][DEV-1][UI-20]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    const Path a{"Chain", "component:Effect 1", "State A"};
    const Path b{"Chain", "component:Effect 1", "State B"};
    const Path gain{"Chain", "component:Effect 1 settings", "slider:Gain"};
    const auto is_on = [](const Part& part) { return part.on; };
    app.wait_until(a, "is chosen", is_on);
    app.click(b);
    app.wait_until(b, "is chosen", is_on);
    CHECK_FALSE(app.part(a).on);
    app.set(gain, "-12");
    app.wait_value(gain, "-12.0 dB");
    app.click(a);
    app.wait_value(gain, "0.0 dB");
    app.press("ctrl+z");
    app.wait_until(b, "is chosen", is_on);
    app.wait_value(gain, "-12.0 dB");
    pick_from_card(app, "Effect 1", "Copy to the other state");
    app.click(a);
    app.wait_until(a, "is chosen", is_on);
    app.wait_value(gain, "-12.0 dB");
}

TEST_CASE("Presets are saved, loaded, added and made the default from a card",
          "[ui][DEV-3][DEV-5][DEV-6][UI-20]")
{
    AppWindow app({.prepare = [](const AppWindow& window) {
        const std::filesystem::path broken = window.settings() / "Presets" / "utility" / "Broken";
        std::filesystem::create_directories(broken);
        std::ofstream(broken / "preset.json") << "{";
    }});
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    const Path presets{"Chain", "component:Effect 1", "Presets"};
    const Path gain{"Chain", "component:Effect 1 settings", "slider:Gain"};
    const auto save_as = [&app](const Path& button, const std::string& name) {
        app.click(button);
        app.pick({"Save..."});
        app.wait_for({"dialog:Save Preset", "Preset name"});
        app.enter({"dialog:Save Preset", "Preset name"}, name);
        app.wait_gone({"dialog:Save Preset"});
    };
    const auto files = app.settings() / "Presets" / "utility" / "Quiet" / "preset.json";
    app.set(gain, "-12");
    save_as(presets, "Quiet");
    app.wait_until("the preset is saved", [&] { return std::filesystem::exists(files); });
    app.set(gain, "3");
    app.wait_value(gain, "3.0 dB");
    app.click(presets);
    app.pick({"Quiet"});
    app.wait_value(gain, "-12.0 dB");
    app.pick_from_menu({"Edit", "Undo Load Preset"});
    app.wait_value(gain, "3.0 dB");

    // The one that cannot be read is listed, and cannot be picked.
    app.click(presets);
    app.wait_until("Broken is listed", [&] {
        return app.look().text().find("Broken: ") != std::string::npos;
    });
    app.press("escape");

    // A name that is taken: asked first.
    save_as(presets, "Quiet");
    app.wait_for({"dialog:Replace the preset?"});
    app.click({"dialog:Replace the preset?", "Cancel"});
    app.wait_gone({"dialog:Replace the preset?"});
    app.click(presets);
    app.pick({"Save..."});
    app.click({"dialog:Save Preset", "Cancel"});
    app.wait_gone({"dialog:Save Preset"});
    save_as(presets, "Quiet");
    app.wait_for({"dialog:Replace the preset?"});
    app.click({"dialog:Replace the preset?", "Replace"});
    app.wait_gone({"dialog:Replace the preset?"});

    // A device of its own from it, then one from the default, then a plain one.
    app.click({"Chain", "+ Device"});
    app.pick({"From Preset", "Utility", "Quiet"});
    app.wait_value({"Chain", "component:Effect 2 settings", "slider:Gain"}, "3.0 dB");
    app.click({"Chain", "component:Effect 2", "Presets"}); // the first is scrolled out of sight
    app.pick({"Save as Default"});
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    app.wait_value({"Chain", "component:Effect 3 settings", "slider:Gain"}, "3.0 dB");
    app.click({"Chain", "component:Effect 3", "Presets"});
    app.pick({"Forget the Default"});
    app.wait_until("the default is gone", [&] {
        return !std::filesystem::exists(app.settings() / "Defaults" / "utility");
    });
}

TEST_CASE("A preset of one's own is renamed and taken away from a card's menu", "[ui][DEV-10]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    const Path presets{"Chain", "component:Effect 1", "Presets"};
    const auto all = app.settings() / "Presets" / "utility";
    app.click(presets);
    app.pick({"Save..."});
    app.wait_for({"dialog:Save Preset", "Preset name"});
    app.enter({"dialog:Save Preset", "Preset name"}, "Quiet");
    app.wait_until("it is saved", [&] { return std::filesystem::exists(all / "Quiet"); });
    app.wait_gone({"dialog:Save Preset"});

    app.click(presets);
    app.pick({"Your Presets", "Quiet", "Rename..."});
    app.click({"dialog:Rename Preset", "button:Cancel"});
    app.wait_gone({"dialog:Rename Preset"});
    app.click(presets);
    app.pick({"Your Presets", "Quiet", "Rename..."});
    app.wait_for({"dialog:Rename Preset", "Preset name"});
    app.enter({"dialog:Rename Preset", "Preset name"}, "Soft");
    app.wait_until("it is renamed", [&] {
        return std::filesystem::exists(all / "Soft") && !std::filesystem::exists(all / "Quiet");
    });
    app.wait_gone({"dialog:Rename Preset"});
    app.click(presets);
    app.pick({"Your Presets", "Soft", "Move to Trash"});
    // Or it is said that the system has no trash for the test's folder.
    app.wait_until("it is gone, or why not is said", [&] {
        return !std::filesystem::exists(all / "Soft")
               || app.look().text().find("could not be moved to the trash") != std::string::npos;
    });
}

TEST_CASE("A Modulator's settings are saved as a preset and loaded onto another",
          "[ui][DEV-3][UI-20]")
{
    AppWindow app;
    widen(app);
    add_source(app, "LFO", "Project LFO 1");
    const Path presets{"component:CV", "Presets"};
    app.wait_for(presets);
    app.click(presets);
    app.pick({"Save..."});
    app.wait_for({"dialog:Save Preset", "Preset name"});
    app.enter({"dialog:Save Preset", "Preset name"}, "Plain");
    app.wait_gone({"dialog:Save Preset"});
    add_source(app, "LFO", "Project LFO 2");
    app.wait_value({"component:CV", "LFO name"}, "Project LFO 2");
    const Path sine{"component:CV", "button:Sine"};
    const Path square{"component:CV", "button:Square"};
    app.click(square);
    wait_on(app, square);
    app.click(presets);
    app.pick({"Plain"});
    wait_on(app, sine);
    app.wait_value({"component:CV", "LFO name"}, "Project LFO 2");
    app.pick_from_menu({"Edit", "Undo Load Preset"});
    wait_on(app, square);
    app.wait_value({"component:CV", "LFO name"}, "Project LFO 2");
}

TEST_CASE("The presets that come with an effect are in its menus", "[ui][DEV-7][UI-20]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"From Preset", "Utility", "Evenflow", "Mono"});
    const Path sides{"Chain", "component:Effect 1 settings", "choice:Sides"};
    app.wait_value(sides, "Mono");
    app.click({"Chain", "component:Effect 1", "Presets"});
    app.pick({"Evenflow", "Sides Swapped"});
    app.wait_value(sides, "Swapped");
    app.pick_from_menu({"Edit", "Undo Load Preset"});
    app.wait_value(sides, "Mono");
}

TEST_CASE("MIDI effects are added, moved and written into a clip", "[ui][MFX-1][MFX-4][MFX-6]")
{
    AppWindow app;
    add_midi_track(app);
    const auto add = [&app](const std::vector<std::string>& items) {
        app.click({"Chain", "+ Device"});
        app.pick(items);
    };
    add({"MIDI effects", "Note length"});
    app.wait_value({"Chain", "component:MIDI effect 1", "Caption"}, "Note length");
    add({"MIDI effects", "From Preset", "Note length", "Evenflow", "Staccato"});
    app.wait_for({"Chain", "component:MIDI effect 2"});
    add({"Hardware Instrument"});
    app.wait_for({"Chain", "component:Instrument"});
    add({"Utility"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Utility");
    CHECK(app.part({"Chain", "component:MIDI effect 2"}).x
          < app.part({"Chain", "component:Instrument"}).x);
    app.keep_picture("midi-effects");
    app.click({"Chain", "component:MIDI effect 2", "Device menu"});
    app.wait_for({"menu item:Move right"});
    CHECK_FALSE(app.part({"menu item:Move right"}).enabled); // the Instrument is there
    app.pick({"Move left"});
    app.pick_from_menu({"Edit", "Undo Move Effect"});
    pick_from_card(app, "MIDI effect 2", "Remove");
    app.wait_gone({"Chain", "component:MIDI effect 2"});

    // Another track takes its notes before them.
    add_midi_track(app, "MIDI 2");
    pick_for(app, {"Chain", "component:MIDI in", "Port"}, "MIDI 1", "MIDI 1");
    app.click({"Chain", "component:MIDI in", "Monitor"});
    app.pick({"Before its MIDI effects"});
    app.wait_for({"menu bar:"});
    app.pick_from_menu({"Edit", "Undo Change MIDI Input Track"});

    app.double_click({"Grid", "slot:MIDI 1, 1"});
    const Path notes{"component:Clip", "component:Notes", "notes:Notes"};
    app.wait_for(notes);
    app.double_click(notes);
    app.wait_for({"component:Clip", "component:Notes", "note:"});
    app.press("shift+f10");
    app.pick({"Transform", "Notes to Clip"});
    app.pick_from_menu({"Edit", "Undo Notes to Clip"});
}

TEST_CASE("The pattern of an arpeggiator is written without the mouse, and with it",
          "[ui][UI-162][ARP-3]")
{
    AppWindow app;
    add_midi_track(app);
    app.click({"Chain", "+ Device"});
    app.pick({"MIDI effects", "Arpeggiator"});
    const std::string pattern = "component:MIDI effect 1 pattern";
    const auto step = [&pattern](int n) {
        return Path{"Chain", pattern, "step:Step " + std::to_string(n)};
    };
    app.wait_value(step(1), "100%");
    app.click({"Chain", "component:MIDI effect 1 settings", "Pattern"});
    app.wait_for({"Chain", "component:MIDI effect 1 settings", "slider:Steps"});

    app.click(step(1)); // and now the keys
    app.wait_value(step(1), "off");
    app.press("shift+f10");
    app.pick({"Plays"});
    app.wait_value(step(1), "100%");
    app.press("right");
    app.press("return");
    app.wait_value(step(2), "off");
    app.press("right");
    app.press("alt+down");
    app.wait_until(step(3), "is softer", [](const Part& part) { return part.value == "89%"; });
    app.press("shift+f10");
    app.pick({"Octave", "2 up"});
    app.wait_value(step(3), "89%, octave +2");
    app.press("right");
    app.press("shift+f10");
    app.pick({"Tie to the one before"});
    app.wait_value(step(4), "tied");
    app.press("right");
    app.press("shift+f10");
    app.pick({"Velocity", "50%"});
    app.wait_value(step(5), "50%");
    app.keep_picture("arpeggiator");
    app.pick_from_menu({"Edit", "Undo Change Step 5 Velocity"});
    app.wait_value(step(5), "100%");
}

TEST_CASE("Chord, Scale and Random show their notes on keys", "[ui][UI-162]")
{
    AppWindow app;
    add_midi_track(app);
    const char* const effects[]{"Chord", "Scale", "Random"};
    for (int n = 0; n < 3; ++n) {
        app.click({"Chain", "+ Device"});
        app.pick({"MIDI effects", effects[n]});
        const std::string card = "component:MIDI effect " + std::to_string(n + 1);
        app.wait_value({"Chain", card, "Caption"}, effects[n]);
        app.wait_value({"Chain", card + " notes", "text:Shown"}, "In: none. Out: none");
    }
    app.click({"Chain", "component:MIDI effect 1 settings", "In Scale"});
    app.wait_for({"Chain", "component:MIDI effect 1 settings", "Root"});
    app.keep_picture("midi-effects-on-keys");
}
