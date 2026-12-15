// SPDX-License-Identifier: AGPL-3.0-or-later

// The chain of the selected track: its Instrument, effects and CV devices (UI-4,
// UI-21), and the plugins' own windows.

#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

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

TEST_CASE("An Instrument is chosen, switched off, replaced and removed",
          "[ui][TRK-1][PLG-4][serial]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    add_midi_track(app);
    widen(app);
    const Path text{"Chain", "component:Instrument", "Caption"};
    const Path power{"Chain", "component:Instrument", "Power"};
    app.wait_value(text, "Instrument: none");
    CHECK_FALSE(app.part({"Chain", "+ Effect..."}).enabled);

    choose_instrument(app, test_instrument + " (CLAP)");
    app.wait_value(text, "Instrument: " + test_instrument);
    app.click(power);
    app.wait_value(power, "Off");
    app.wait_value(text, "Instrument: " + test_instrument + " (off)");
    app.click(power);
    app.wait_value(text, "Instrument: " + test_instrument);

    choose_instrument(app, test_instrument + " (VST3)");
    app.wait_value(text, "Instrument: " + test_instrument);
    app.press("ctrl+z");
    app.wait_value(text, "Instrument: " + test_instrument);

    app.click({"Chain", "component:Instrument", "Remove"});
    app.wait_value(text, "Instrument: none");
    CHECK_FALSE(app.part({"Chain", "component:Instrument", "Remove"}).enabled);
    CHECK_FALSE(app.part({"Chain", "component:Instrument", "Editor"}).enabled);
}

TEST_CASE("Effects are added, moved, switched off and removed",
          "[ui][TRK-1][TRK-3][PLG-4][serial]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    const std::string latent = "Evenflow Test Latent Effect";
    app.click({"Chain", "+ Effect..."});
    app.pick({test_effect + " (VST3)"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: " + test_effect);
    app.click({"Chain", "+ Effect..."});
    app.pick({latent + " (CLAP)"});
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, "Effect: " + latent);

    CHECK_FALSE(app.part({"Chain", "component:Effect 1", "Move earlier"}).enabled);
    CHECK_FALSE(app.part({"Chain", "component:Effect 2", "Move later"}).enabled);
    app.click({"Chain", "component:Effect 1", "Move later"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: " + latent);
    CHECK(caption(app, "Effect 2") == "Effect: " + test_effect);
    app.click({"Chain", "component:Effect 2", "Move earlier"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: " + test_effect);

    const Path power{"Chain", "component:Effect 1", "Power"};
    app.click(power);
    app.wait_value(power, "Off");
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: " + test_effect + " (off)");
    app.click(power);
    app.wait_value(power, "On");

    app.click({"Chain", "component:Effect 1", "Remove"});
    app.wait_gone({"Chain", "component:Effect 2"});
    CHECK(caption(app, "Effect 1") == "Effect: " + latent);
}

TEST_CASE("The utility is set from its card", "[ui][FX-1][FX-2][FX-8][UI-21]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Effect..."});
    app.pick({"Utility"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: Utility");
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

    app.click({"Chain", "component:Effect 1", "Power"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: Utility (off)");
    app.click({"Chain", "component:Effect 1", "Remove"});
    app.wait_gone({"Chain", settings});
}

TEST_CASE("The compressor is set from its card",
          "[ui][FX-1][FX-2][FX-4][CMP-1][CMP-2][CMP-3][CMP-4][CMP-5][CMP-7][UI-21][serial]")
{
    AppWindow app{{.sound = true}};
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Effect..."});
    app.pick({"Compressor"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: Compressor");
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
    app.wait_for({"Chain", "component:Compressor graph"});

    app.press("ctrl+z");
    app.wait_value(mix, "100%");
    app.set(mix, "70");
    app.wait_value(mix, "70%");

    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 2");
    launch(app, {"Grid", "slot:Audio 1, 2"});
    app.click({"Show the chain"});
    app.wait_for({"Chain", "component:Compressor graph"});
    const Path reduction{"Chain", "component:Compressor graph", "meter:Reduction"};
    app.wait_until(reduction, "shows reduction", [](const Part& part) {
        return part.value != "0.0 dB";
    });

    app.click({"Chain", "component:Effect 1", "Power"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: Compressor (off)");
    app.click({"Chain", "component:Effect 1", "Remove"});
    app.wait_gone({"Chain", settings});
    app.wait_gone({"Chain", "component:Compressor graph"});
}

TEST_CASE("Effects are put on Main from the mixer",
          "[ui][MIX-7][TRK-2][TRK-3][PLG-4][PLG-20][serial]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    const Path main{"Mixer", "button:Main"};
    app.click({"Grid", "track:Audio 1"});
    CHECK_FALSE(app.part(main).on);
    app.click(main);
    wait_on(app, main);
    app.wait_value({"Chain", "Track"}, "Main");
    // Main takes effects only.
    CHECK(app.part({"Chain", "+ Effect..."}).enabled);
    CHECK_FALSE(app.part({"Chain", "+ CV level"}).enabled);
    CHECK_FALSE(app.part({"Chain", "+ Clock"}).enabled);
    app.press("delete"); // there is nothing of the Grid to delete
    app.press("ctrl+d");

    const std::string latent = "Evenflow Test Latent Effect";
    app.click({"Chain", "+ Effect..."});
    app.pick({test_effect + " (CLAP)"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: " + test_effect);
    app.click({"Chain", "+ Effect..."});
    app.pick({latent + " (CLAP)"});
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, "Effect: " + latent);
    app.click({"Chain", "component:Effect 2", "Move earlier"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Effect: " + latent);
    app.click({"Chain", "component:Effect 1", "Remove"});
    app.wait_gone({"Chain", "component:Effect 2"});
    CHECK(caption(app, "Effect 1") == "Effect: " + test_effect);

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
    app.wait_until(main_level, "is 60 dB quieter", [](const Part& part) {
        return part.value == "silent" || std::stod(part.value) < -60.0;
    });
    CHECK(app.value(track_level) != "silent");
    const Path power{"Chain", "component:Effect 1", "Power"};
    app.click(power);
    app.wait_value(power, "Off");
    app.wait_until(main_level, "shows the tone again", [](const Part& part) {
        return part.value != "silent" && std::stod(part.value) > -60.0;
    });

    app.click({"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "Track"}, "Audio 1");
    wait_off(app, main);
    CHECK_FALSE(app.shows({"Chain", "component:Effect 1"}));
}

TEST_CASE("A device just added is in sight", "[ui][UI-4]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    add_midi_track(app);
    choose_instrument(app, pitch_and_gate);
    app.wait_for({"Chain", "component:Pitch and gate"});
    app.click({"Chain", "+ CV level"});
    app.wait_for({"Chain", "component:CV level 1"});
    app.click({"Chain", "+ Clock"});
    app.wait_for({"Chain", "component:Clock 1"});
    app.wait_for({"Chain", "component:Clock 1 reset and run"});
    app.click({"Chain", "+ CV level"});
    app.wait_for({"Chain", "component:CV level 2"});

    // The rest is a scroll away.
    CHECK_FALSE(app.shows({"Chain", "component:MIDI in"}));
    for (int turn = 0; turn < 40 && !app.shows({"Chain", "component:MIDI in"}); ++turn) {
        app.scroll({"Chain", "component:CV level 2"}, 10);
        if (!app.shows({"Chain", "component:CV level 2"})) {
            break;
        }
    }
    CHECK_FALSE(app.shows({"Chain", "component:CV level 2"}));
}

TEST_CASE("The pitch and gate device has voices, outputs and settings",
          "[ui][CV-10][CV-11][CV-12][CV-13][CV-14][CV-15][UI-21]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    add_midi_track(app);
    widen(app);
    choose_instrument(app, pitch_and_gate);
    app.wait_value({"Chain", "component:Instrument", "Caption"},
                   "Instrument: pitch and gate device (CV)");

    const Path voices{"Chain", "component:Pitch and gate", "Voices"};
    const Path allocation{"Chain", "component:Pitch and gate", "Voice allocation"};
    CHECK_FALSE(app.part(allocation).enabled);
    pick_for(app, voices, "2", "2 voices");
    app.wait_for({"Chain", "component:Voice 2"});
    for (const char* name : {"Reuse", "Lowest", "Rotate"}) {
        pick_for(app, allocation, name, name);
    }

    pick_for(app, {"Chain", "component:Voice 1", "Pitch output"}, "CV 1", "Pitch: CV 1");
    pick_for(app, {"Chain", "component:Voice 1", "Gate output"}, "CV 2", "Gate: CV 2");
    pick_for(app, {"Chain", "component:Voice 1", "Velocity output"}, "CV 3", "Velocity: CV 3");
    pick_for(app, {"Chain", "component:Voice 2", "Pitch output"}, "CV 4", "Pitch: CV 4");
    pick_for(app, {"Chain", "component:Voice 2", "Pitch output"}, "None: send nothing",
             "Pitch: none");

    struct Setting {
        const char* card;
        const char* name;
        const char* typed;
        const char* shown;
        const char* start;
    };
    for (const Setting& setting : std::vector<Setting>{
             {"Pitch settings", "Ref note", "C3", "C3", "C4"},
             {"Pitch settings", "Transpose", "-12", "-12 st", "0 st"},
             {"Pitch settings", "Fine tune", "25", "25.0 ct", "0.0 ct"},
             {"Pitch settings", "Bend range", "12", "12.0 st", "2.0 st"},
             {"Gate settings", "Gate level", "8", "8.00 V", "5.00 V"},
             {"Gate settings", "Vel max", "4", "4.00 V", "5.00 V"},
             {"Gate settings", "Retrigger", "5", "5.0 ms", "2.0 ms"},
         }) {
        INFO(setting.name);
        if (setting.name == std::string{"Gate level"}) {
            app.scroll({"Chain"}, -20, "shift"); // to the end of the chain
        }
        const Path slider{"Chain", std::string{"component:"} + setting.card,
                          std::string{"slider:"} + setting.name};
        CHECK(app.value(slider) == setting.start);
        app.set(slider, setting.typed);
        app.wait_value(slider, setting.shown);
        app.press("ctrl+z");
        app.wait_value(slider, setting.start);
    }

    app.click({"Chain", "component:Instrument", "Remove"});
    app.wait_gone({"Chain", "component:Pitch and gate"});
    app.wait_value({"Chain", "component:Instrument", "Caption"}, "Instrument: none");
}

TEST_CASE("CV level devices and clocks are set up", "[ui][CV-20][CV-30][CV-31][CV-32][UI-21]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    app.click({"Grid", "track:Audio 1"});
    widen(app);
    app.click({"Chain", "+ CV level"});
    const Path level{"Chain", "component:CV level 1", "slider:Level"};
    app.wait_value(level, "0.00 V");
    app.set(level, "3.5");
    app.wait_value(level, "3.50 V");
    app.set(level, "50");
    app.wait_value(level, "10.00 V"); // the output's span
    pick_for(app, {"Chain", "component:CV level 1", "Output"}, "CV 3", "CV 3");

    app.click({"Chain", "+ Clock"});
    const std::string clock = "component:Clock 1";
    const std::string more = "component:Clock 1 reset and run";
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
    pick_for(app, {"Chain", more, "Reset output"}, "CV 2", "Reset: CV 2");
    pick_for(app, {"Chain", more, "Run output"}, "CV 4", "Run: CV 4");
    const Path reset{"Chain", more, "slider:Reset width"};
    app.set(reset, "20");
    app.wait_value(reset, "20.0 ms");

    app.click({"Chain", "component:CV level 1", "Remove"});
    app.wait_gone({"Chain", "component:CV level 1"});
    app.click({"Chain", clock, "Remove"});
    app.wait_gone({"Chain", clock});
    app.wait_gone({"Chain", more});
}

TEST_CASE("What a MIDI Track plays from and sends to is chosen",
          "[ui][TRK-10][TRK-11][TRK-12][serial]")
{
    AppWindow app{{.sound = true}};
    add_midi_track(app);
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

    const Path out{"Chain", "component:MIDI out", "Port"};
    const Path out_channel{"Chain", "component:MIDI out", "Channel"};
    CHECK_FALSE(app.part(out_channel).enabled);
    pick_for(app, out, "MIDI Out", "MIDI Out");
    pick_for(app, out_channel, "10", "Ch 10");
    pick_for(app, out, "None: send nowhere", "No port");
}

TEST_CASE("Plugins open windows of their own, shown and hidden together", "[ui][PLG-30][serial]")
{
    AppWindow app{{.sound = true, .test_plugins = true, .plugin_editor = "yes"}};
    add_midi_track(app);
    choose_instrument(app, test_instrument + " (CLAP)");
    app.wait_value({"Chain", "component:Instrument", "Caption"}, "Instrument: " + test_instrument);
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

    app.click({"Chain", "+ Effect..."});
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

TEST_CASE("A plugin without a window says so", "[ui][PLG-30][serial]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Effect..."});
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
    app.wait_value({"Chain", "component:Instrument", "Caption"},
                   "Instrument: " + test_instrument + " (not loaded: there is no audio device)");
    CHECK_FALSE(app.part({"Chain", "component:Instrument", "Parameters..."}).enabled);
    CHECK_FALSE(app.part({"Chain", "component:Instrument", "Editor"}).enabled);
}

TEST_CASE("A menu with nothing to choose from says so", "[ui][PLG-4][TRK-3]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    const Path nothing = {"menu:", "menu item:No plugins of this kind found"};
    app.wait_until("the plugins have been looked for", [&] {
        app.click({"Chain", "+ Effect..."});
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
