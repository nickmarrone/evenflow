// SPDX-License-Identifier: AGPL-3.0-or-later

// Modulation: the LFOs, what they and a voice's outputs are mapped to, and the
// mappings' settings (MOD, LFO, UI-5, UI-22).

#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace evenflow::test::ui;

namespace {

Path in_view(const std::string& part)
{
    return {"component:CV", part};
}

// Adds an LFO to the selected track and waits until it is the Source whose
// mappings show.
void add_track_lfo(AppWindow& app, const std::string& name = "LFO 1")
{
    add_source(app, "LFO", name);
    app.wait_value(in_view("Mappings title"), "Moves nothing yet");
}

// Picks a Source to map.
void pick_source(AppWindow& app, const std::string& source)
{
    app.click(listed(source));
    app.wait_value({"Module name"}, source);
    app.click(in_view("button:Map " + source));
    app.wait_value(in_view("button:Map " + source), "Cancel");
}

// Maps a Source to what a click on the target says.
void map(AppWindow& app, const std::string& source, const Path& target,
         const std::string& destination, int number = 1)
{
    pick_source(app, source);
    if (target.front() == "Chain") {
        show_chain(app);
    }
    app.click(target);
    show_source(app);
    app.wait_value(in_view("Destination " + std::to_string(number)), destination);
    app.wait_value(in_view("button:Map " + source), "Map");
}

} // namespace

TEST_CASE("LFOs are added to a track and to the Project, and removed", "[ui][LFO-1][UI-5]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_track_lfo(app);
    app.click({"+ CV module"});
    app.pick({"Project", "LFO"});
    app.wait_value({"Module name"}, "Project LFO 2");
    // A click on a Source shows its mappings.
    app.click(listed("LFO 1"));
    app.wait_value(in_view("Mappings title"), "Moves nothing yet");

    // Another track shows the Project's LFO, and not this track's.
    add_midi_track(app);
    show_source(app);
    app.wait_gone(listed("LFO 1"));
    CHECK(app.shows(listed("Project LFO 2")));
    app.click({"Grid", "track:Audio 1"});
    show_source(app);
    app.wait_for(listed("LFO 1"));

    app.click(listed("LFO 1"));
    app.click(in_view("Remove LFO 1"));
    app.wait_gone(listed("LFO 1"));
    app.click(listed("Project LFO 2"));
    app.click(in_view("Remove Project LFO 2"));
    app.wait_gone(listed("Project LFO 2"));
    app.press("ctrl+z");
    app.wait_for(listed("Project LFO 2"));
}

TEST_CASE("An LFO's settings are set from its row and its panel",
          "[ui][LFO-2][LFO-3][LFO-4][LFO-5][LFO-6][LFO-7][LFO-8][UI-21][UI-91]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_track_lfo(app);

    app.wait_for(in_view("Waveform"));
    for (const char* waveform : {"Triangle", "Ramp up", "Ramp down", "Square", "Random", "Sine"}) {
        app.click(in_view(std::string{"button:"} + waveform));
        wait_on(app, in_view(std::string{"button:"} + waveform));
    }

    struct Setting {
        const char* name;
        const char* typed;
        const char* shown;
        const char* start;
    };
    for (const Setting& setting : std::vector<Setting>{{"Shape", "-40", "-40%", "0%"},
                                                       {"Steps", "5", "5", "Off"},
                                                       {"Jitter", "30", "30%", "0%"},
                                                       {"Smooth", "20", "20%", "0%"},
                                                       {"Level", "50", "50%", "100%"},
                                                       {"Bias", "-10", "-10%", "0%"},
                                                       {"Phase", "90", "90°", "0°"}}) {
        INFO(setting.name);
        const Path slider = in_view(std::string{"slider:"} + setting.name);
        CHECK(app.value(slider) == setting.start);
        app.set(slider, setting.typed);
        app.wait_value(slider, setting.shown);
        app.double_click_at(slider, {20, 11});
        app.wait_value(slider, setting.start);
    }
    // Shape and Steps do nothing to a random waveform.
    app.click(in_view("button:Random"));
    app.wait_until(in_view("slider:Shape"), "is off", [](const Part& part) { return !part.enabled; });
    CHECK_FALSE(app.part(in_view("slider:Steps")).enabled);

    app.click(in_view("Hold"));
    wait_on(app, in_view("Hold"));
    app.click(in_view("Hold"));
    wait_off(app, in_view("Hold"));

    // In step with the transport, or at a rate of its own.
    const Path cycle = in_view("choice:Rate");
    for (const char* length : {"1/4 triplet", "8 bars", "1/16"}) {
        app.choose(cycle, length);
        app.wait_value(cycle, length);
    }
    CHECK_FALSE(app.part(in_view("Retrigger")).enabled);
    CHECK_FALSE(app.part(in_view("x10")).enabled);
    app.click(in_view("Sync"));
    wait_off(app, in_view("Sync"));
    const Path rate = in_view("slider:Rate");
    app.set(rate, "3.5");
    app.wait_value(rate, "3.50 Hz");
    app.click(in_view("x10"));
    wait_on(app, in_view("x10"));
    app.wait_value(rate, "35.00 Hz");
    app.click(in_view("x10"));
    app.wait_value(rate, "3.50 Hz");
    app.click(in_view("Retrigger"));
    CHECK_FALSE(app.shows(in_view("Message")));
    app.click(in_view("Sync"));
    wait_on(app, in_view("Sync"));
    app.wait_value(cycle, "1/16");
}

TEST_CASE("An LFO is mapped to a Send, which shows what it does", "[ui][SEND-3][MOD-6][MOD-10][MOD-24][MOD-25]")
{
    AppWindow app;
    heighten(app);
    app.click({"Grid", "+ Track"});
    app.pick({"Add Return"});
    app.click({"Grid", "track:Audio 1"});
    add_track_lfo(app);
    const Path value{"Mixer", "Audio 1 send to Return 1 now"};
    CHECK_FALSE(app.shows(value));
    map(app, "LFO 1", {"Mixer", "Map Audio 1 send to Return 1"}, "Audio 1: Send to Return 1");
    app.wait_for(value);
    app.click(in_view("Audio 1: Send to Return 1 as a Range"));
    wait_on(app, in_view("Audio 1: Send to Return 1 as a Range"));
    // Taken over by hand, and given back.
    app.set({"Mixer", "slider:Audio 1 send to Return 1"}, "-20");
    app.click({"Mixer", "Release L1"});
    app.wait_gone({"Mixer", "Release L1"});

    // Both go when the Sends are hidden.
    app.click({"Mixer", "Hide sends"});
    app.wait_gone(value);
}

TEST_CASE("An LFO is mapped to the mixer, and the mappings are set",
          "[ui][MOD-1][MOD-2][MOD-3][MOD-4][MOD-5][MOD-6][MOD-10][MIX-6][UI-91][UI-93]")
{
    AppWindow app;
    heighten(app);
    app.click({"Grid", "track:Audio 1"});
    add_track_lfo(app);

    // Picked and let go again.
    CHECK_FALSE(app.shows({"Mixer", "Map Audio 1 volume"}));
    pick_source(app, "LFO 1");
    app.wait_for({"Mixer", "Map Audio 1 volume"});
    app.click(in_view("button:Map LFO 1"));
    app.wait_gone({"Mixer", "Map Audio 1 volume"});

    map(app, "LFO 1", {"Mixer", "Map Audio 1 volume"}, "Audio 1: Volume");
    app.wait_for({"Mixer", "Audio 1 volume now"});
    map(app, "LFO 1", {"Mixer", "Map Audio 1 pan"}, "Audio 1: Pan", 2);
    app.wait_for({"Mixer", "Audio 1 pan now"});
    map(app, "LFO 1", {"Mixer", "Map Audio 1 mute"}, "Audio 1: Mute", 3);

    const Path strength = in_view("slider:Audio 1: Volume strength");
    app.wait_value(strength, "25.0%");
    app.set(strength, "-60");
    app.wait_value(strength, "-60.0%");
    app.double_click_at(strength, {30, 11});
    app.wait_value(strength, "25.0%");
    const Path curve = in_view("slider:Audio 1: Volume curve");
    app.set(curve, "40");
    app.wait_value(curve, "40%");
    const Path polarity = in_view("button:Audio 1: Volume polarity");
    app.click(polarity);
    app.wait_value(polarity, "Unipolar");
    app.click(polarity);
    app.wait_value(polarity, "Bipolar");

    app.click(in_view("Audio 1: Volume as a Range"));
    wait_on(app, in_view("Audio 1: Volume as a Range"));
    const Path minimum = in_view("slider:Audio 1: Volume minimum");
    const Path maximum = in_view("slider:Audio 1: Volume maximum");
    app.set(minimum, "-30");
    app.wait_value(minimum, "-30.0 dB");
    app.set(maximum, "-3");
    app.wait_value(maximum, "-3.0 dB");
    app.click(in_view("Audio 1: Volume as an Offset"));
    wait_on(app, in_view("Audio 1: Volume as an Offset"));

    app.click(in_view("Remove Audio 1: Pan"));
    app.wait_value(in_view("Destination 2"), "Audio 1: Mute");
    app.wait_gone({"Mixer", "Audio 1 pan now"});
    app.press("ctrl+z");
    app.wait_value(in_view("Destination 3"), "Audio 1: Mute");
}

TEST_CASE("What a Range sets is taken over by hand and released",
          "[ui][MOD-5][MOD-24][MOD-25][UI-93]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    const std::string settings = "component:Effect 1 settings";
    app.wait_for({"Chain", settings});
    add_track_lfo(app);
    const auto drive = [&app](const std::string& destination) {
        const Path range = in_view(destination + " as a Range");
        app.click(range);
        wait_on(app, range);
        app.set(in_view("slider:" + destination + " minimum"), "110");
    };
    map(app, "LFO 1", {"Chain", settings, "Map Feedback"}, "Audio 1: Feedback (Delay)");
    drive("Audio 1: Feedback (Delay)");
    map(app, "LFO 1", {"Mixer", "Map Audio 1 mute"}, "Audio 1: Mute", 2);
    app.click(in_view("Audio 1: Mute as a Range"));
    wait_on(app, in_view("Audio 1: Mute as a Range"));
    show_chain(app);

    CHECK_FALSE(app.shows({"Release all"}));
    const Path feedback{"Chain", settings, "slider:Feedback"};
    const Path release{"Chain", settings, "Release Feedback"};
    app.set(feedback, "60");
    app.wait_for(release);
    app.wait_value(feedback, "60%");
    app.wait_for({"Release all"});
    // It stays there, and is no step to undo.
    app.press("ctrl+z");
    app.wait_for(release);
    app.wait_value(feedback, "60%");
    app.press("ctrl+shift+z");
    app.click(release);
    app.wait_gone(release);
    app.wait_gone({"Release all"});

    // The mouse takes it over from where it is, and a button without a slider too.
    app.drag(feedback, 30, 0);
    app.wait_for(release);
    app.click({"Mixer", "button:Audio 1 mute"});
    app.wait_for({"Mixer", "Release L1"});
    app.click({"Mixer", "Release L1"});
    app.wait_gone({"Mixer", "Release L1"});
    app.wait_for(release);
    app.click({"Mixer", "button:Audio 1 mute"});
    app.wait_for({"Mixer", "Release L1"});
    app.click({"Release all"});
    app.wait_gone(release);
    app.wait_gone({"Mixer", "Release L1"});
}

TEST_CASE("A value is typed into a control while a Range moves it", "[ui][MOD-24][sound]")
{
    AppWindow app{{.sound = true}};
    app.click({"Grid", "track:Audio 1"});
    add_track_lfo(app);
    map(app, "LFO 1", {"Mixer", "Map Audio 1 volume"}, "Audio 1: Volume");
    const Path range = in_view("Audio 1: Volume as a Range");
    app.click(range);
    wait_on(app, range);
    const Path volume{"Mixer", "slider:Audio 1 volume"};
    const std::string before = app.value(volume);
    app.click({"Transport", "button:Play"});
    app.wait_until(volume, "moves",
                   [&before](const Part& part) { return part.value != before; });
    app.set(volume, "-12");
    app.wait_for({"Mixer", "Release L1"});
    app.wait_value(volume, "-12.0 dB");
}

TEST_CASE("A mapping's strength is mapped to another LFO", "[ui][MOD-7]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_track_lfo(app);
    map(app, "LFO 1", {"Mixer", "Map Audio 1 volume"}, "Audio 1: Volume");
    add_track_lfo(app, "LFO 2");
    pick_source(app, "LFO 2");
    app.click(listed("LFO 1"));
    const Path target = in_view("Map Audio 1: Volume strength");
    app.wait_for(target);
    app.click(target);
    app.wait_gone({"Cancel mapping"});
    app.click(listed("LFO 1"));
    app.wait_for(in_view("Audio 1: Volume strength now"));
    app.click(listed("LFO 2"));
    app.wait_value(in_view("Destination 1"), "Strength on Audio 1: Volume (Audio 1: LFO 1)");
}

TEST_CASE("A mapping's strength is moved by a Source picked from a menu", "[ui][MOD-7][UI-92]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_track_lfo(app);
    map(app, "LFO 1", {"Mixer", "Map Audio 1 volume"}, "Audio 1: Volume");
    add_source(app, "Envelope", "ENV 1");
    app.click(listed("LFO 1"));
    app.click(in_view("Move Audio 1: Volume strength"));
    app.pick({"E1  ENV 1"});
    // The one whose mappings show stays, with the tag of what moves its strength.
    app.wait_for(in_view("Moved by E1"));
    app.wait_value({"Module name"}, "LFO 1");
    app.wait_for(in_view("Audio 1: Volume strength now"));
}

TEST_CASE("A CV level and a voice's pitch are mapped in the chain",
          "[ui][MOD-1][MOD-8][CV-14][CV-20][VOX-3][VOX-5][TOOL-34][TOOL-45]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    add_midi_track(app);
    widen(app);
    choose_instrument(app, pitch_and_gate);
    app.wait_for({"Chain", "component:Voice 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"CV level"});
    app.wait_for({"Chain", "component:CV level 1"});

    // The voice's own outputs are Sources.
    for (const char* source : {"Voice 1 pitch", "Voice 1 gate", "Voice 1 velocity"}) {
        show_source(app);
        app.click(listed(source));
        app.wait_value({"Module name"}, source);
    }
    map(app, "Voice 1 velocity", {"Chain", "component:CV level 1", "Map Level"},
        "MIDI 1: CV level (CV 1)");
    show_chain(app);
    app.wait_for({"Chain", "component:CV level 1", "Level now"});

    // The card has it as well, with its strength and Invert (TOOL-34).
    const Path strength{"Chain", "component:CV level 1", "slider:MIDI 1: Voice 1 velocity strength"};
    app.set(strength, "50");
    app.wait_value(strength, "50.0%");
    app.click({"Chain", "component:CV level 1", "Invert MIDI 1: Voice 1 velocity"});
    app.wait_value(strength, "-50.0%");
    app.click({"Chain", "component:CV level 1", "Remove MIDI 1: Voice 1 velocity"});
    app.wait_gone(strength);
    app.press("ctrl+z");
    app.wait_value(strength, "-50.0%");

    add_track_lfo(app);
    map(app, "LFO 1", {"Chain", "component:Voice 1", "Map pitch"}, "MIDI 1: Voice 1 pitch");
    // A volt can be an octave there (TOOL-45), whatever the strength was.
    app.click(in_view("MIDI 1: Voice 1 pitch by 1 V/oct"));
    app.wait_value(in_view("MIDI 1: Voice 1 pitch moves"), "an octave a volt");
    app.wait_gone(in_view("slider:MIDI 1: Voice 1 pitch strength"));
    app.press("ctrl+z");
    app.wait_for(in_view("slider:MIDI 1: Voice 1 pitch strength"));
    show_chain(app);
    app.wait_for({"Chain", "component:Voice 1", "Added to the pitch"});
    // Each note its own, once the LFO has one for each.
    show_source(app);
    app.click(in_view("Per voice"));
    app.wait_value(in_view("MIDI 1: Voice 1 pitch voices"), "Per voice");
}

TEST_CASE("The limit of CV is set in the File menu", "[ui][TOOL-42]")
{
    AppWindow app;
    app.pick_from_menu({"File", "CV of This Project Stops At", "\u00b124 V"});
    app.pick_from_menu({"Edit", "Undo Change Limit of CV"});
    app.pick_from_menu({"Edit", "Redo Change Limit of CV"});
}

TEST_CASE("A setting of Evenflow's own effect is mapped in the chain", "[ui][MOD-1][FX-2][FX-8]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Utility"});
    const std::string settings = "component:Effect 1 settings";
    app.wait_for({"Chain", settings});
    add_track_lfo(app);
    map(app, "LFO 1", {"Chain", settings, "Map Gain"}, "Audio 1: Gain (Utility)");
    show_chain(app);
    app.wait_for({"Chain", settings, "Gain now"});
    map(app, "LFO 1", {"Chain", settings, "Map Sides"}, "Audio 1: Sides (Utility)", 2);
    show_chain(app);
    app.wait_for({"Chain", settings, "Sides now"});
    app.wait_gone({"Chain", settings, "Map Gain"});
}

TEST_CASE("A plugin's parameters are set and mapped in a window of their own",
          "[ui][PLG-20][PLG-21][MOD-9][VOX-3][VOX-5][UI-37][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true, .plugin_editor = "edits"}};
    add_midi_track(app);
    choose_instrument(app, test_instrument + " (CLAP)");
    app.click({"Chain", "component:Instrument", "Parameters..."});
    const std::string title = "MIDI 1: " + test_instrument;
    const Path window{"window:Parameters"};
    app.wait_for(window);
    const auto in_window = [&](const std::string& row, const std::string& part) {
        return Path{"window:Parameters", "component:" + row, part};
    };
    app.wait_for(in_window("Gain", "slider:Value"));
    app.move_window(title, {50, 50}); // beside the main window

    const Path gain = in_window("Gain", "slider:Value");
    app.set(gain, "0.25");
    app.wait_value(gain, "0.25");
    app.click({"window:Parameters", "Refresh"});
    app.wait_value(gain, "0.25");

    app.enter({"window:Parameters", "Search"}, "gai");
    app.wait_gone(in_window("Tone", "Name"));
    CHECK(app.shows(gain));
    app.enter({"window:Parameters", "Search"}, "nothing like it");
    app.wait_gone(in_window("Gain", "Name"));
    app.wait_value({"window:Parameters", "Message"}, "No parameter matches the search.");
    app.enter({"window:Parameters", "Search"}, "");
    app.wait_for(in_window("Tone", "Name"));

    add_track_lfo(app);
    map(app, "LFO 1", in_window("Gain", "Map"), "MIDI 1: Gain (" + test_instrument + ")");
    app.wait_for(in_window("Gain", "Value now"));

    // The plugin takes modulation of each note there, and a volume does not.
    const std::string mapped = "MIDI 1: Gain (" + test_instrument + ") voices";
    app.wait_gone(in_view(mapped));
    app.click(in_view("Per voice"));
    app.wait_value(in_view(mapped), "Per voice");
    app.close_window(title);
    app.wait_gone(window);
}

TEST_CASE("What a plugin's panel shows is chosen, put in order, and added by touch",
          "[ui][PLG-70][PLG-71][UI-20][UI-83][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true, .plugin_editor = "edits"}};
    add_midi_track(app);
    choose_instrument(app, test_instrument + " (CLAP)");
    app.click({"Chain", "component:Instrument", "Parameters..."});
    const std::string title = "MIDI 1: " + test_instrument;
    const auto in_window = [&](const std::string& row, const std::string& part) {
        return Path{"window:Parameters", "component:" + row, part};
    };
    app.wait_for(in_window("Gain", "In the panel"));
    app.move_window(title, {50, 50}); // beside the main window
    const Path all{"window:Parameters", "Show all"};
    CHECK_FALSE(app.part(all).enabled);
    app.click(in_window("Tone", "In the panel"));
    app.wait_until(all, "can be clicked", [](const Part& part) { return part.enabled; });
    CHECK(app.shows(in_window("Gain", "Name")));
    app.click(all);
    app.wait_gone(in_window("Gain", "Name"));
    CHECK(app.shows(in_window("Tone", "Name")));
    // The card has it too, and only it (UI-83).
    const Path on_card{"Chain", "component:Instrument settings", "slider:Tone"};
    app.wait_for(on_card);
    CHECK_FALSE(app.shows({"Chain", "component:Instrument settings", "slider:Gain"}));
    app.set(on_card, "0.75");
    app.wait_until(on_card, "has the value", [](const Part& part) { return part.value.starts_with("0.75"); });

    // The test plugin's window moves its Gain when it opens, as a hand would.
    app.click({"window:Parameters", "Add touched"});
    app.click({"Chain", "component:Instrument", "Editor"});
    app.wait_for(in_window("Gain", "Move up"));
    const auto above = [&](const std::string& one, const std::string& other) {
        return app.part(in_window(one, "Name")).y < app.part(in_window(other, "Name")).y;
    };
    CHECK(above("Tone", "Gain"));
    app.click(in_window("Gain", "Move up"));
    app.wait_until("Gain is first", [&] { return above("Gain", "Tone"); });
    app.click(in_window("Gain", "Move down"));
    app.wait_until("Gain is second", [&] { return above("Tone", "Gain"); });
    app.click(in_window("Gain", "In the panel"));
    app.wait_gone(in_window("Gain", "Name"));
    app.click(all);
    app.wait_for(in_window("Gain", "Name"));
}

TEST_CASE("The parameter touched in a plugin's window is mapped", "[ui][PLG-21][MOD-9][sound]")
{
    AppWindow app{{.sound = true, .test_plugins = true, .plugin_editor = "edits"}};
    add_midi_track(app);
    choose_instrument(app, test_instrument + " (CLAP)");
    add_track_lfo(app);
    CHECK_FALSE(app.part(in_view("Touched parameter")).enabled);
    show_chain(app);
    app.click({"Chain", "component:Instrument", "Editor"});
    const std::string gain = "MIDI 1: Gain (" + test_instrument + ")";
    const Path touched = in_view("Touched parameter");
    show_source(app);
    app.wait_until(touched, "can be clicked", [](const Part& part) { return part.enabled; });
    // Map need not be pressed first.
    app.click(touched);
    app.wait_value(in_view("Destination 1"), gain);
}

TEST_CASE("A Modulator is named, coloured, switched off, duplicated and moved",
          "[ui][MOD-17][MOD-18][UI-34]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_track_lfo(app);
    // Its output shows over time.
    app.wait_for(in_view("Output"));

    // A click on its name lets it be typed.
    app.click(in_view("LFO name"));
    app.wait_for(in_view("editor:LFO name"));
    app.type("Wobble");
    app.press("return");
    app.wait_for(listed("Wobble"));
    app.wait_value(in_view("Mappings title"), "Moves nothing yet");

    app.click(in_view("Colour"));
    app.pick({"Red"});
    app.click(in_view("Colour"));
    app.pick({"Default"});

    wait_on(app, in_view("On"));
    app.click(in_view("On"));
    wait_off(app, in_view("On"));
    app.click(in_view("On"));
    wait_on(app, in_view("On"));

    map(app, "Wobble", {"Mixer", "Map Audio 1 volume"}, "Audio 1: Volume");
    app.click(in_view("Duplicate"));
    app.pick({"With Its Mappings"});
    app.wait_for(listed("Wobble copy"));
    app.wait_value({"Module name"}, "Wobble copy");
    app.wait_value(in_view("Destination 1"), "Audio 1: Volume");
    app.click(in_view("Duplicate"));
    app.pick({"Without Mappings"});
    app.wait_for(listed("Wobble copy copy"));
    app.wait_value(in_view("Mappings title"), "Moves nothing yet");

    // Moved to the Project, it shows on every track, and keeps its mappings.
    app.click(listed("Wobble"));
    app.click(in_view("Move to"));
    app.pick({"Project"});
    add_midi_track(app);
    show_source(app);
    app.wait_gone(listed("Wobble copy"));
    CHECK(app.shows(listed("Wobble")));
    app.click(listed("Wobble"));
    app.wait_value({"Module name"}, "Wobble");
    app.wait_value(in_view("Destination 1"), "Audio 1: Volume");
}

TEST_CASE("Envelopes are added, set and triggered from their panel",
          "[ui][ENV-1][ENV-2][ENV-4][ENV-5][ENV-6][MOD-21][UI-5]")
{
    AppWindow app;
    add_midi_track(app);
    add_source(app, "Envelope", "ENV 1");
    // A MIDI Track's notes start it, until another trigger is picked.
    app.wait_value(in_view("choice:Trigger"), "Notes");
    app.wait_value(in_view("Envelope name"), "ENV 1");

    app.set(in_view("slider:Attack"), "0.5");
    app.wait_value(in_view("slider:Attack"), "0.500 s");
    app.set(in_view("slider:Sustain"), "40");
    app.wait_value(in_view("slider:Sustain"), "40%");
    app.double_click_at(in_view("slider:Sustain"), {20, 11});
    app.wait_value(in_view("slider:Sustain"), "70%");
    app.wait_value(in_view("slider:Decay Curve"), "50%");
    app.set(in_view("slider:Decay Curve"), "-20");
    app.wait_value(in_view("slider:Decay Curve"), "-20%");
    app.wait_value(in_view("choice:Mode"), "ADSR");
    app.choose(in_view("choice:Mode"), "ASR");
    app.wait_value(in_view("choice:Mode"), "ASR");
    app.click(in_view("Loop"));
    wait_on(app, in_view("Loop"));
    app.click(in_view("From zero"));
    wait_on(app, in_view("From zero"));
    // One for all notes, which is what a trigger and Legato are for.
    wait_on(app, in_view("Per voice"));
    app.click(in_view("Per voice"));
    app.wait_until(in_view("Legato"), "enabled", [](const Part& part) { return part.enabled; });
    app.click(in_view("Legato"));
    wait_on(app, in_view("Legato"));

    app.choose(in_view("choice:Trigger"), "By hand");
    app.wait_value(in_view("choice:Trigger"), "By hand");
    // Held from the panel, and pressed from the keyboard's way of clicking (what it
    // plays is checked without a window).
    app.press_and_hold(in_view("Retrigger"), [&app] { app.wait_for(in_view("Retrigger")); });
    app.click(in_view("Retrigger"));
    CHECK(app.value(in_view("choice:Trigger")) == "By hand");

    app.click({"+ CV module"});
    app.pick({"Project", "Envelope"});
    app.wait_value({"Module name"}, "Project ENV 2");
    app.click(listed("ENV 1"));
    app.click(in_view("Remove ENV 1"));
    app.wait_gone(listed("ENV 1"));
    app.press("ctrl+z");
    app.wait_for(listed("ENV 1"));
}

TEST_CASE("A Modulator is switched to one for each voice, and its mappings say they are mono",
          "[ui][VOX-1][VOX-2][VOX-5][UI-37]")
{
    AppWindow app;
    add_midi_track(app);
    add_source(app, "LFO", "LFO 1");
    map(app, "LFO 1", {"Mixer", "Map MIDI 1 volume"}, "MIDI 1: Volume");
    app.wait_gone(in_view("MIDI 1: Volume voices"));
    app.click(in_view("Per voice"));
    wait_on(app, in_view("Per voice"));
    app.wait_value(in_view("MIDI 1: Volume voices"), "Mono");

    // Every note's own values are Sources too, and a mapping says it is mono before it is
    // made.
    CHECK(app.shows(listed("Note pitch")));
    CHECK(app.shows(listed("Note random")));
    CHECK(app.shows(listed("Note bend")));
    CHECK(app.shows(listed("Note pressure")));
    CHECK(app.shows(listed("Note slide")));
    CHECK(app.shows(listed("Note release")));
    app.click(listed("Note velocity"));
    app.wait_value(in_view("Mappings title"), "Moves nothing yet");
    pick_source(app, "Note velocity");
    app.wait_until(in_view("Mappings title"), "mono", [](const Part& part) {
        return part.value.ends_with("(mono, but for what has a value for each note)");
    });
    app.click(in_view("button:Map Note velocity"));
    app.wait_value(in_view("button:Map Note velocity"), "Map");
}

TEST_CASE("Step sequencers are added, drawn and set from their panel",
          "[ui][SEQ-1][SEQ-2][SEQ-4][SEQ-5][SEQ-6][SEQ-7][MOD-21][UI-5]")
{
    AppWindow app;
    add_midi_track(app);
    add_source(app, "Step sequencer", "SEQ 1");
    // Synced to the transport until it is not.
    wait_on(app, in_view("Sync"));
    app.wait_value(in_view("Sequencer name"), "SEQ 1");
    const Path display = in_view("Steps");
    const auto step = [](int number) {
        return Path{"component:CV", "Steps", "Step " + std::to_string(number)};
    };
    app.wait_value(step(8), "0%");

    // One stroke from half way up over the first step to half way down over the
    // fourth draws the four, and is one undo step.
    const Part shown = app.part(display);
    const auto across = [&](int number) { return app.part(step(number)).centre().x - shown.x; };
    const int up = shown.height / 4 + 1;
    const int down = shown.height - shown.height / 4 - 1;
    app.drag_at(display, {across(1), up}, {across(4), down});
    app.wait_until(step(4), "below the line",
                   [](const Part& part) { return part.value.starts_with("-"); });
    const std::string first = app.value(step(1));
    CHECK(first != "0%");
    CHECK(!first.starts_with("-"));
    CHECK(app.value(step(8)) == "0%");
    // The stroke's last step is the one picked, to be typed.
    app.wait_until(step(4), "is picked", [](const Part& part) { return part.selected; });
    app.click_at(display, {across(2), shown.height / 2});
    app.wait_until(step(2), "is picked", [](const Part& part) { return part.selected; });
    const std::string drawn = app.value(step(2));
    app.wait_value(in_view("slider:Step value"), drawn);
    app.set(in_view("slider:Step value"), "75");
    app.wait_value(step(2), "75%");
    app.press("ctrl+z");
    app.wait_value(step(2), drawn);
    app.press("ctrl+z");
    app.wait_value(step(1), "0%");
    app.wait_value(step(4), "0%");
    app.press("ctrl+shift+z");
    app.wait_until(step(4), "drawn again",
                   [](const Part& part) { return part.value.starts_with("-"); });

    app.click(in_view("Shift steps right"));
    app.wait_until(step(5), "shifted", [](const Part& part) { return part.value != "0%"; });
    app.click(in_view("Shift steps left"));
    app.wait_value(step(5), "0%");
    // A shorter list keeps the steps it leaves out.
    const std::string fourth = app.value(step(4));
    app.set(in_view("Step count"), "3");
    app.wait_gone(step(4));
    app.set(in_view("Step count"), "8");
    app.wait_value(step(4), fourth);

    app.choose(in_view("choice:Direction"), "There and back");
    app.wait_value(in_view("choice:Direction"), "There and back");
    app.choose(in_view("choice:Length"), "1/8");
    app.wait_value(in_view("choice:Length"), "1/8");
    app.set(in_view("slider:Glide"), "25");
    app.wait_value(in_view("slider:Glide"), "25%");
    app.set(in_view("slider:Randomness"), "50");
    app.wait_value(in_view("slider:Randomness"), "50%");

    // Free, it has a rate, and a trigger that starts it.
    app.click(in_view("Sync"));
    app.wait_for(in_view("slider:Rate"));
    app.wait_value(in_view("choice:Trigger"), "Transport");
    app.set(in_view("slider:Rate"), "2");
    app.wait_value(in_view("slider:Rate"), "2.00 Hz");
    app.choose(in_view("choice:Trigger"), "By hand");
    app.wait_value(in_view("choice:Trigger"), "By hand");
    app.press_and_hold(in_view("Retrigger"), [&app] { app.wait_for(in_view("Retrigger")); });

    app.click({"+ CV module"});
    app.pick({"Project", "Step sequencer"});
    app.wait_value({"Module name"}, "Project SEQ 2");
    app.click(listed("SEQ 1"));
    app.click(in_view("Remove SEQ 1"));
    app.wait_gone(listed("SEQ 1"));
    app.press("ctrl+z");
    app.wait_for(listed("SEQ 1"));
}

TEST_CASE("Random Modulators are added, set and reseeded from their panel",
          "[ui][RND-1][RND-2][RND-3][RND-4][RND-8][MOD-21][UI-5]")
{
    AppWindow app;
    add_midi_track(app);
    add_source(app, "Random", "RND 1");
    wait_on(app, in_view("Sync"));
    app.wait_value(in_view("Random name"), "RND 1");
    app.wait_value(in_view("choice:Algorithm"), "Drift");
    app.wait_value(in_view("choice:Length"), "1/2");
    // Neither does anything for Drift.
    CHECK_FALSE(app.part(in_view("slider:Glide")).enabled);
    CHECK_FALSE(app.part(in_view("slider:Step Size")).enabled);
    app.choose(in_view("choice:Algorithm"), "Wander");
    app.wait_until(in_view("slider:Step Size"), "enabled",
                   [](const Part& part) { return part.enabled; });
    app.set(in_view("slider:Step Size"), "40");
    app.wait_value(in_view("slider:Step Size"), "40%");
    app.choose(in_view("choice:Algorithm"), "Hold");
    app.wait_until(in_view("slider:Glide"), "enabled",
                   [](const Part& part) { return part.enabled; });
    app.set(in_view("slider:Glide"), "25");
    app.wait_value(in_view("slider:Glide"), "25%");
    // Those that only one algorithm has are there with it.
    app.wait_gone(in_view("slider:Change"));
    app.choose(in_view("choice:Algorithm"), "Loop");
    app.wait_for(in_view("slider:Change"));
    app.set(in_view("slider:Values"), "5");
    app.wait_value(in_view("slider:Values"), "5");
    app.press("ctrl+z");
    app.press("ctrl+z");
    app.wait_value(in_view("choice:Algorithm"), "Hold");
    app.choose(in_view("choice:Length"), "1/8");
    app.wait_value(in_view("choice:Length"), "1/8");
    app.set(in_view("slider:Level"), "80");
    app.wait_value(in_view("slider:Level"), "80%");

    // Reseeded, it keeps its settings, and it is one undo step.
    app.click(in_view("Reseed"));
    app.wait_value(in_view("slider:Glide"), "25%");
    app.press("ctrl+z");
    app.wait_value(in_view("slider:Level"), "80%");
    app.press("ctrl+z");
    app.wait_value(in_view("slider:Level"), "100%");

    // Free, it has a rate, and a trigger that starts it.
    app.click(in_view("Sync"));
    app.wait_for(in_view("slider:Rate"));
    app.wait_value(in_view("choice:Trigger"), "Transport");
    app.set(in_view("slider:Rate"), "2");
    app.wait_value(in_view("slider:Rate"), "2.00 Hz");
    app.choose(in_view("choice:Trigger"), "By hand");
    app.wait_value(in_view("choice:Trigger"), "By hand");
    app.press_and_hold(in_view("Retrigger"), [&app] { app.wait_for(in_view("Retrigger")); });

    app.click({"+ CV module"});
    app.pick({"Project", "Random"});
    app.wait_value({"Module name"}, "Project RND 2");
    app.click(listed("RND 1"));
    app.click(in_view("Remove RND 1"));
    app.wait_gone(listed("RND 1"));
    app.press("ctrl+z");
    app.wait_for(listed("RND 1"));
}

TEST_CASE("Followers are added and set from their panel",
          "[ui][FOL-1][FOL-2][FOL-3][FOL-4][FOL-5][FOL-6][UI-5]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_source(app, "Follower", "FOL 1");
    app.wait_value(in_view("choice:Follows"), "Own track");
    app.wait_value(in_view("Follower name"), "FOL 1");

    app.choose(in_view("choice:Follows"), "Main");
    app.wait_value(in_view("choice:Follows"), "Main");
    app.choose(in_view("choice:Tap point"), "Post fx");
    app.wait_value(in_view("choice:Tap point"), "Post fx");
    app.set(in_view("slider:Gain"), "12");
    app.wait_until(in_view("slider:Gain"), "12 dB",
                   [](const Part& part) { return part.value.starts_with("12"); });
    app.set(in_view("slider:Rise"), "0.5");
    app.wait_until(in_view("slider:Rise"), "half a second",
                   [](const Part& part) { return part.value.starts_with("0.5"); });
    app.click(in_view("Cut lows"));
    wait_on(app, in_view("Cut lows"));
    app.click(in_view("Cut highs"));
    wait_on(app, in_view("Cut highs"));
    app.choose(in_view("choice:Detect"), "RMS");
    app.wait_value(in_view("choice:Detect"), "RMS");
    app.choose(in_view("choice:Scale"), "Decibels");
    app.wait_value(in_view("choice:Scale"), "Decibels");

    // Synced, the delay is a note value.
    app.click(in_view("Sync"));
    wait_on(app, in_view("Sync"));
    app.choose(in_view("choice:Delay Note"), "1/8");
    app.wait_value(in_view("choice:Delay Note"), "1/8");
    app.press("ctrl+z");
    app.wait_value(in_view("choice:Delay Note"), "1/16");

    app.click({"+ CV module"});
    app.pick({"Project", "Follower"});
    app.wait_value({"Module name"}, "Project FOL 2");
    app.wait_value(in_view("choice:Follows"), "Main");
    app.click(listed("FOL 1"));
    app.click(in_view("Remove FOL 1"));
    app.wait_gone(listed("FOL 1"));
    app.press("ctrl+z");
    app.wait_for(listed("FOL 1"));
}

TEST_CASE("Clip Modulation is added to a track, set and mapped", "[ui][CLM-1][CLM-2][UI-90]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_source(app, "Clip Modulation", "Clip Modulation 1");
    app.wait_value(in_view("Clip Modulation name"), "Clip Modulation 1");
    app.set(in_view("slider:Level"), "80");
    app.wait_value(in_view("slider:Level"), "80%");
    app.set(in_view("slider:Bias"), "-20");
    app.wait_value(in_view("slider:Bias"), "-20%");
    map(app, "Clip Modulation 1", {"Mixer", "Map Audio 1 volume"}, "Audio 1: Volume");
    app.click(in_view("Remove Clip Modulation 1"));
    app.wait_gone(listed("Clip Modulation 1"));
    app.press("ctrl+z");
    app.wait_for(listed("Clip Modulation 1"));
}

TEST_CASE("A mapping that cannot be in time with its follower says how late it is",
          "[ui][FOL-8][UI-37][sound]")
{
    AppWindow app{{.sound = true}};
    app.click({"Grid", "track:Audio 1"});
    add_source(app, "Follower", "FOL 1");
    map(app, "FOL 1", {"Mixer", "Map Audio 1 volume"}, "Audio 1: Volume");
    // Before the strip it moves, it is in time.
    CHECK_FALSE(app.shows(in_view("Audio 1: Volume lateness")));
    app.choose(in_view("choice:Tap point"), "Post");
    app.wait_value(in_view("Audio 1: Volume lateness"), "A block late");
    app.choose(in_view("choice:Tap point"), "Pre fx");
    app.wait_gone(in_view("Audio 1: Volume lateness"));
}

TEST_CASE("A Layer's volume, pan and mute are mapped in the chain",
          "[ui][MOD-1][STK-10][UI-32]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    const std::string card = "component:Layer 1";
    app.wait_for({"Chain", card, "slider:Layer volume"});
    add_track_lfo(app);
    map(app, "LFO 1", {"Chain", card, "Map Layer volume"}, "Audio 1: Layer 1 Volume");
    show_chain(app);
    app.wait_for({"Chain", card, "Layer volume now"});
    map(app, "LFO 1", {"Chain", card, "Map Layer pan"}, "Audio 1: Layer 1 Pan", 2);
    show_chain(app);
    app.wait_for({"Chain", card, "Layer pan now"});
    map(app, "LFO 1", {"Chain", card, "Map mute"}, "Audio 1: Layer 1 Mute", 3);
    show_chain(app);
    app.wait_for({"Chain", card, "Layer mute now"});
    app.wait_gone({"Chain", card, "Map mute"});
}

TEST_CASE("The Layer Selector is moved, mapped and spread over the Layers",
          "[ui][STK-22][STK-26][UI-33][MOD-1][MOD-6]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    const std::string path = "component:Path";
    app.click({"Chain", path, "+ Layer"});
    // The zones of all of them are there; the fields are those of the Layer shown.
    const Path first{"Chain", "component:Zones", "block:Layer 1"};
    const Path second{"Chain", "component:Zones", "block:Layer 2"};
    const Path highest{"Chain", "component:Zones", "slider:Highest"};
    app.wait_value(second, "0 to 127");
    app.click({"Chain", path, "Spread zones"});
    app.wait_value(first, "0 to 63");
    app.wait_value(second, "64 to 127");
    app.wait_value(highest, "127");
    app.click({"Chain", "component:Layer 1", "Layer name"});
    app.wait_value(highest, "63");
    app.press("ctrl+z");
    app.wait_value(highest, "127");

    const Path selector{"Chain", path, "slider:Layer Selector"};
    app.wait_value(selector, "0");
    app.set(selector, "64");
    app.wait_value(selector, "64");
    app.press("ctrl+z");
    app.wait_value(selector, "0");

    add_track_lfo(app);
    map(app, "LFO 1", {"Chain", path, "Map Layer Selector"},
        "Audio 1: Effect Stack Layer Selector");
    show_chain(app);
    app.wait_for({"Chain", path, "Layer Selector now"});
    app.wait_gone({"Chain", path, "Map Layer Selector"});
}

TEST_CASE("Macros are mapped, set, named and removed, and shown on the strip",
          "[ui][MAC-1][MAC-2][MAC-3][MAC-4][MAC-6][UI-32]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    show_source(app);
    app.wait_for(listed("Macro 1"));

    // Mapped to a volume at 0 dB, it goes to where that is, and takes its name.
    pick_source(app, "Macro 1");
    show_chain(app);
    app.click({"Chain", "component:Layer 1", "Map Layer volume"});
    show_source(app);
    app.wait_value(in_view("Destination 1"), "Audio 1: Layer 1 Volume");
    const std::string name = "Layer 1 Volume";
    const Path value = in_view("slider:Value");
    app.wait_for(value);
    app.set(value, "25");
    app.wait_value(value, "25.0%");

    // On the strip too, where the row can be hidden.
    const Path strip{"Mixer", "slider:Audio 1 Macro " + name};
    app.wait_value(strip, "25.0%");
    app.set(strip, "50");
    app.wait_value(value, "50.0%");
    app.click({"Mixer", "Hide macros"});
    app.wait_gone(strip);
    show_rows(app, "Macros");
    app.wait_for(strip);

    // Its default, name and colour.
    app.click(listed(name));
    app.click(in_view("Set default"));
    app.set(value, "10");
    app.wait_value(value, "10.0%");
    app.double_click(value);
    app.wait_value(value, "50.0%");
    app.enter(in_view("Macro name"), "Air");
    app.wait_for(listed("Air"));
    app.click(in_view("Macro colour"));
    app.pick({"Red"});

    // In the open Stack its value is beside its tag, which leads back to the CV tab.
    show_chain(app);
    const Path in_stack{"Chain", "component:Macros", "slider:Air value"};
    app.wait_value(in_stack, "50.0%");
    app.set(in_stack, "30");
    app.wait_value(in_stack, "30.0%");
    app.click({"Chain", "component:Macros", "Go to Air"});
    app.wait_value(value, "30.0%");

    // An LFO moves it, and it shows that.
    add_track_lfo(app);
    pick_source(app, "LFO 1");
    app.click(listed("Air"));
    app.click(in_view("Map Value"));
    app.click(listed("LFO 1"));
    app.wait_value(in_view("Destination 1"), "Audio 1: Air");
    app.click(listed("Air"));
    app.wait_for(in_view("Value now"));
    // On the strip as well, by another.
    add_source(app, "LFO", "LFO 2");
    pick_source(app, "LFO 2");
    app.click({"Mixer", "Map Audio 1 Macro Air"});
    app.wait_value(in_view("Destination 1"), "Audio 1: Air");
    app.click(listed("Air"));

    app.click(in_view("Remove Air"));
    app.wait_gone(listed("Air"));
    app.wait_gone({"Mixer", "slider:Audio 1 Macro Air"});
    show_chain(app);
    app.click({"Chain", "component:Path", "+ Macro"});
    show_source(app);
    app.wait_for(listed("Macro 8"));
}

TEST_CASE("An LFO is moved to a Stack, which is copied with it", "[ui][STK-30][STK-31][UI-32]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    app.wait_for({"Chain", "component:Layer 1"});
    add_track_lfo(app);
    pick_source(app, "LFO 1");
    show_chain(app);
    app.click({"Chain", "component:Layer 1", "Map Layer volume"});
    show_source(app);
    app.wait_value(in_view("Destination 1"), "Audio 1: Layer 1 Volume");
    app.click(in_view("Move to"));
    app.pick({"Audio 1: Effect Stack"});
    app.wait_for(listed("Effect Stack: LFO 1"));

    // The copy has an LFO of its own, mapped to its own Layer.
    show_chain(app);
    app.click({"Chain", "component:Path", "Out"});
    app.click({"Chain", "component:Effect 1", "Device menu"});
    app.pick({"Duplicate"});
    show_source(app);
    app.wait_for(listed("Effect Stack copy: LFO 2"));
    app.click(listed("Effect Stack copy: LFO 2"));
    app.wait_value(in_view("Destination 1"), "Audio 1: Layer 1 Volume");
}
