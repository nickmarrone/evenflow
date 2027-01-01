// SPDX-License-Identifier: AGPL-3.0-or-later

// The Settings window: audio, calibration, MIDI ports, plugins and the general
// preferences.

#include "app_window.hpp"
#include "material.hpp"
#include "steps.hpp"

#include <evenflow/app/app_preferences.hpp>
#include <evenflow/app/audio_settings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <string>

namespace {

using namespace evenflow::test::ui;
namespace app_ui = evenflow::app;

Path in_settings(const std::string& part)
{
    return {"window:Settings", part};
}

void open_settings(AppWindow& app, const std::string& page)
{
    app.pick_from_menu({"File", "Settings..."});
    app.click(in_settings("button:" + page));
    wait_on(app, in_settings("button:" + page));
}

const Path status = {"Status bar", "Audio"};
const Path note = in_settings("label:Note");

void wait_status(const AppWindow& app, const std::string& text)
{
    app.wait_until(status, "says " + text, [&text](const Part& part) {
        return part.value.find(text) != std::string::npos;
    });
}

void quit_and_start_again(AppWindow& app)
{
    app.close_window("Settings");
    app.wait_gone({"window:Settings"});
    app.pick_from_menu({"File", "Quit"});
    app.restart_after_quit();
}

bool exists(const AppWindow& app, const Path& path)
{
    const Look look = app.look();
    return !look.find(path).empty();
}

} // namespace

TEST_CASE("The inputs and outputs are counted, named and paired", "[ui][IO-4][IO-6][CUE-1][CUE-3][sound]")
{
    AppWindow app{{.sound = true}};
    open_settings(app, "Audio");

    app.choose(in_settings("choice:Outputs count"), "4 channels");
    app.enter(in_settings("editor:Out 3 name"), "Phones L");
    app.enter(in_settings("editor:Out 4 name"), "Main L"); // taken
    app.wait_value(note, "Channel names must not be empty and must differ from every other name");
    app.wait_value(in_settings("editor:Out 4 name"), "Out 4");
    app.enter(in_settings("editor:Out 4 name"), "Phones R");
    app.click(in_settings("Out 3+4 stereo"));
    app.wait_value(in_settings("editor:Out 3+4 name"), "Stereo 1");
    app.enter(in_settings("editor:Out 3+4 name"), "Phones");
    app.choose(in_settings("choice:Inputs count"), "1 channel");
    app.wait_gone(in_settings("In 2 name"));
    app.enter(in_settings("editor:In 1 name"), "Guitar");
    app.click(in_settings("button:Apply"));
    wait_status(app, "JACK");

    // Both lists follow the names, and what was applied is there next time.
    app.choose(in_settings("choice:Main output"), "Phones");
    app.choose(in_settings("choice:Metronome"), "Main R");
    app.click(in_settings("button:Apply"));
    app.wait_until("the settings are saved", [&] {
        const auto saved = app_ui::load_audio_settings(app.settings() / "audio.conf");
        return saved && saved->main_output.left == 2;
    });
    app.choose(in_settings("choice:Main output"), "Main");
    app.choose(in_settings("choice:Cue output"), "Phones");
    app.choose(in_settings("choice:Metronome"), "To the cue output");
    app.click(in_settings("button:Apply"));
    app.wait_until("the cue output is saved", [&] {
        const auto saved = app_ui::load_audio_settings(app.settings() / "audio.conf");
        return saved && saved->cue_output && saved->cue_output->left == 2
               && saved->metronome_to_cue;
    });
    app.keep_picture("settings-cue-output");
    // Main takes the pair over.
    app.choose(in_settings("choice:Main output"), "Phones");
    app.wait_value(in_settings("choice:Cue output"), "None");
    app.wait_value(in_settings("choice:Metronome"), "Into Main");
    app.choose(in_settings("choice:Metronome"), "Main R");
    app.click(in_settings("button:Apply"));
    app.wait_until("Main has it", [&] {
        const auto saved = app_ui::load_audio_settings(app.settings() / "audio.conf");
        return saved && saved->main_output.left == 2;
    });
    quit_and_start_again(app);
    open_settings(app, "Audio");
    CHECK(app.value(in_settings("choice:Inputs count")) == "1 channel");
    CHECK(app.value(in_settings("editor:In 1 name")) == "Guitar");
    CHECK(app.value(in_settings("choice:Outputs count")) == "4 channels");
    CHECK(app.value(in_settings("editor:Out 3+4 name")) == "Phones");
    CHECK(app.value(in_settings("choice:Main output")) == "Phones");
    CHECK(app.value(in_settings("choice:Metronome")) == "Main R");

    app.click(in_settings("Out 3+4 stereo")); // Main goes back to the first two
    app.wait_gone(in_settings("Out 3+4 name"));
    app.wait_value(in_settings("choice:Main output"), "Main");

    app.click(in_settings("button:Reset to defaults"));
    app.wait_value(in_settings("choice:Outputs count"), "2 channels");
    app.wait_value(in_settings("choice:Inputs count"), "2 channels");
    CHECK(app.value(in_settings("choice:Metronome")) == "Into Main");
}

TEST_CASE("The latency is corrected, and the round trip measured", "[ui][LAT-6][LAT-7][sound]")
{
    AppWindow app{{.sound = true}};
    open_settings(app, "Audio");
    const Path round_trip = in_settings("label:Round trip time");
    const auto says = [&](const Path& where, const std::string& text) {
        app.wait_until(where, "says " + text, [&text](const Part& part) {
            return part.value.find(text) != std::string::npos;
        });
    };
    says(round_trip, "samples");
    app.enter(in_settings("editor:Correction"), "2.5");
    says(round_trip, "the correction adds 2.5 ms");
    app.enter(in_settings("editor:Correction"), "500");
    says(round_trip, "the correction adds 100.0 ms");

    // Nothing joins the test's outputs to its inputs, and it says so.
    const auto in_measuring = [](const std::string& part) {
        return Path{"window:Measure round trip", part};
    };
    app.click(in_settings("button:Measure round trip..."));
    says(in_measuring("label:About the measurement"), "take care that no loudspeaker is on it");
    app.choose(in_measuring("choice:Out of"), "Main L");
    app.choose(in_measuring("choice:Into"), "In 1");
    app.click(in_measuring("button:Send the sound"));
    says(in_measuring("label:Round trip"), "Listening, 1 of 3");
    says(in_measuring("label:Round trip"), "Nothing came back in 2 s");
    says(in_measuring("label:About the measurement"), "Nothing was changed.");
    app.click(in_measuring("button:Try again"));
    says(in_measuring("label:Round trip"), "Listening, 1 of 3");
    app.click(in_measuring("button:Cancel"));
    app.wait_gone({"window:Measure round trip"});
    says(round_trip, "the correction adds 100.0 ms");

    // Reset to defaults and Apply leave it: it is a measurement.
    app.click(in_settings("button:Reset to defaults"));
    app.click(in_settings("button:Apply"));
    app.wait_value(note, "Applied");
    quit_and_start_again(app);
    open_settings(app, "Audio");
    says(round_trip, "the correction adds 100.0 ms");
}

TEST_CASE("The device, rate, buffer, threads and MIDI ports are set",
          "[ui][IO-1][IO-3][IO-5][RT-3][sound]")
{
    AppWindow app{{.sound = true}};
    app.press("space");
    wait_on(app, {"Transport", "Play"});
    open_settings(app, "Audio");

    app.choose(in_settings("choice:Device"), "System default");
    app.choose(in_settings("choice:Sample rate"), "96.0 kHz");
    app.choose(in_settings("choice:Buffer size"), "512 frames");
    CHECK(app.value(in_settings("choice:Render threads")).starts_with("Default ("));
    app.choose(in_settings("choice:Render threads"), "1");
    app.enter(in_settings("editor:MIDI outputs"), "Synth, Drums");
    app.enter(in_settings("editor:MIDI inputs"), "Keys");
    app.click(in_settings("button:Apply"));

    // Applying stops the Transport; under JACK the server keeps its rate.
    wait_off(app, {"Transport", "Play"});
    wait_status(app, "at 48000 Hz, 256 frames");

    app.click(in_settings("button:MIDI"));
    app.wait_for(in_settings("label:Synth"));
    app.wait_for(in_settings("label:Drums"));
    app.wait_for(in_settings("label:Keys"));

    quit_and_start_again(app);
    open_settings(app, "Audio");
    CHECK(app.value(in_settings("choice:Sample rate")) == "96.0 kHz");
    CHECK(app.value(in_settings("choice:Buffer size")) == "512 frames");
    CHECK(app.value(in_settings("choice:Render threads")) == "1");
    CHECK(app.value(in_settings("editor:MIDI outputs")) == "Synth, Drums");
    CHECK(app.value(in_settings("editor:MIDI inputs")) == "Keys");
}

TEST_CASE("A CV output is marked, spanned and calibrated", "[ui][CV-1][CV-2][CV-3][sound]")
{
    AppWindow app{{.sound = true}};
    open_settings(app, "Audio");
    CHECK_FALSE(exists(app, in_settings("Out 1 CV"))); // Main's

    app.choose(in_settings("choice:Outputs count"), "3 channels");
    app.click(in_settings("Out 3 CV"));
    app.wait_value(in_settings("Out 3 span"), "10");
    app.click(in_settings("Calibrate Out 3"));
    app.wait_value(note, "Apply the settings first, then calibrate");
    app.enter(in_settings("Out 3 span"), "0");
    app.wait_value(note, "A span is a number of volts above 0");
    app.wait_value(in_settings("Out 3 span"), "10");
    app.enter(in_settings("Out 3 span"), "5");
    app.click(in_settings("button:Apply"));
    wait_status(app, "JACK");

    // Two levels are held, and the meter's readings typed.
    app.click(in_settings("Calibrate Out 3"));
    const Path reading = in_settings("editor:Meter reading");
    app.wait_until(reading, "has the keyboard", [](const Part& part) { return part.focused; });
    app.click(in_settings("button:Next"));
    app.wait_value(note, "Type the voltage the meter reads");
    app.enter(reading, "0.1");
    app.wait_for(in_settings("button:Finish"));
    app.enter(reading, "0.1");
    app.wait_value(note, "The meter must read more at the high level than at the low one");
    app.enter(reading, "4.5");
    app.wait_value(note, "\"Out 3\" is calibrated");
    app.wait_value(in_settings("Out 3 calibration"), "Calibrated");

    // A cancelled one changes nothing, and a reset keeps the measurement.
    app.click(in_settings("Calibrate Out 3"));
    app.wait_for(reading);
    app.click(in_settings("button:Cancel"));
    app.wait_gone(reading);
    CHECK(app.value(in_settings("Out 3 calibration")) == "Calibrated");
    quit_and_start_again(app);
    open_settings(app, "Audio");
    CHECK(app.value(in_settings("Out 3 span")) == "5");
    CHECK(app.value(in_settings("Out 3 calibration")) == "Calibrated");
}

TEST_CASE("An input is marked as a Hardware CV in, spanned, calibrated and tested",
          "[ui][CV-36][CV-38][sound]")
{
    AppWindow app{{.sound = true}};
    open_settings(app, "Audio");
    app.click(in_settings("In 2 CV"));
    app.wait_value(in_settings("In 2 span"), "10");
    app.click(in_settings("Test In 2"));
    app.wait_value(note, "Apply the settings first");
    app.enter(in_settings("In 2 span"), "5");
    CHECK(app.value(in_settings("choice:In 2 passes")) == "Steady voltages");
    app.choose(in_settings("choice:In 2 passes"), "Changes only");
    app.click(in_settings("button:Apply"));
    wait_status(app, "JACK");

    // Nothing is plugged in here, so no voltage reads higher than another.
    app.click(in_settings("Calibrate In 2"));
    const Path volts = in_settings("editor:Voltage plugged in");
    app.wait_until(volts, "has the keyboard", [](const Part& part) { return part.focused; });
    app.click(in_settings("button:Next"));
    app.wait_value(note, "Type the voltage that is plugged in");
    app.enter(volts, "0");
    app.wait_for(in_settings("button:Finish"));
    app.enter(volts, "5");
    app.wait_value(note, "The input must read more at the higher voltage than at the low one");
    app.click(in_settings("button:Cancel"));
    app.wait_gone(volts);
    CHECK(app.value(in_settings("In 2 calibration")) == "Not calibrated");
    app.click(in_settings("Test In 2"));
    app.wait_value(note, "Plug a steady voltage into \"In 2\", such as 5 V");

    quit_and_start_again(app);
    open_settings(app, "Audio");
    CHECK(app.value(in_settings("In 2 span")) == "5");
    CHECK(app.value(in_settings("choice:In 2 passes")) == "Changes only");
}

TEST_CASE("A clock of the modular is chosen among the Hardware CV ins",
          "[ui][SYNC-17][SYNC-18][sound]")
{
    AppWindow app{{.sound = true}};
    open_settings(app, "Audio");
    CHECK_FALSE(exists(app, in_settings("choice:CV clock")));
    app.click(in_settings("In 1 CV"));
    app.wait_for(in_settings("choice:CV clock"));
    app.click(in_settings("In 2 CV"));
    app.choose(in_settings("choice:CV clock"), "In 1");
    app.choose(in_settings("choice:CV clock pulses"), "24 pulses a beat");
    app.enter(in_settings("CV clock offset"), "1000000");
    app.wait_value(note, "The offset is from -100 to 100 ms");
    app.enter(in_settings("CV clock offset"), "-2.5");
    app.click(in_settings("CV clock starts"));
    app.choose(in_settings("choice:CV clock reset"), "In 2");
    app.choose(in_settings("choice:CV clock run"), "In 2");
    app.wait_gone(in_settings("CV clock starts"));
    app.click(in_settings("button:Apply"));
    wait_status(app, "JACK");

    quit_and_start_again(app);
    open_settings(app, "Audio");
    CHECK(app.value(in_settings("choice:CV clock")) == "In 1");
    CHECK(app.value(in_settings("choice:CV clock pulses")) == "24 pulses a beat");
    CHECK(app.value(in_settings("CV clock offset")) == "-2.5");
    CHECK(app.value(in_settings("choice:CV clock reset")) == "In 2");
    CHECK(app.value(in_settings("choice:CV clock run")) == "In 2");
}

TEST_CASE("Calibrating an output says that its pitch tables will be wrong", "[ui][CV-35][sound]")
{
    AppWindow app{{.sound = true, .prepare = [](const AppWindow& window) {
        evenflow::app::AudioSettings settings;
        settings.outputs.set_count(3, "Out");
        REQUIRE(settings.outputs.mark_cv(2));
        REQUIRE(settings.set_pitch_table(
            "Out 3", {.name = "Oscillator", .points = {{0.0, 0.0}, {1.0, 0.01}}}));
        REQUIRE(evenflow::app::save_audio_settings(window.settings() / "audio.conf", settings));
    }}};
    const std::string wrong = "The pitch tables of this output will be wrong afterwards: "
                              "tune its oscillators again";
    open_settings(app, "Audio");
    wait_status(app, "JACK");
    app.click(in_settings("Calibrate Out 3"));
    app.wait_value(note, wrong);
    app.enter(in_settings("editor:Meter reading"), "0.1");
    app.wait_for(in_settings("button:Finish"));
    CHECK(app.value(note) == wrong);
    app.enter(in_settings("editor:Meter reading"), "4.5");
    app.wait_value(note, "\"Out 3\" is calibrated");
}

TEST_CASE("A MIDI port's switches and offset are set", "[ui][SYNC-1][SYNC-4][MAP-1][MAP-13][MPE-1][UI-21][sound]")
{
    AppWindow app{{.sound = true}};
    open_settings(app, "MIDI");
    CHECK(app.part(in_settings("MIDI In track")).on);
    CHECK_FALSE(app.part(in_settings("MIDI Out track")).on);

    app.click(in_settings("MIDI In track"));
    wait_off(app, in_settings("MIDI In track"));
    app.click(in_settings("MIDI Out track"));
    wait_on(app, in_settings("MIDI Out track"));
    CHECK_FALSE(app.part(in_settings("MIDI In remote")).on);
    app.click(in_settings("MIDI In remote"));
    wait_on(app, in_settings("MIDI In remote"));
    CHECK_FALSE(app.part(in_settings("MIDI In MPE")).on);
    app.click(in_settings("MIDI In MPE"));
    wait_on(app, in_settings("MIDI In MPE"));
    CHECK_FALSE(app.shows(in_settings("MIDI Out MPE")));
    app.click(in_settings("MIDI Out answers"));
    wait_on(app, in_settings("MIDI Out answers"));
    for (const char* state : {"empty", "filled", "waiting", "recording"}) {
        app.wait_for(in_settings(std::string("editor:MIDI Out ") + state));
    }
    app.enter(in_settings("editor:MIDI Out playing"), "64");
    app.keep_picture("answers-typed");
    app.wait_value(in_settings("editor:MIDI Out playing"), "64");
    app.keep_picture("settings-midi-answers");
    app.click(in_settings("MIDI Out sync"));
    wait_on(app, in_settings("MIDI Out sync"));
    app.set(in_settings("slider:MIDI Out offset"), "-12.5");
    app.wait_value(in_settings("slider:MIDI Out offset"), "-12.5");

    quit_and_start_again(app);
    open_settings(app, "MIDI");
    CHECK_FALSE(app.part(in_settings("MIDI In track")).on);
    CHECK(app.part(in_settings("MIDI In remote")).on);
    CHECK(app.part(in_settings("MIDI In MPE")).on);
    CHECK(app.value(in_settings("editor:MIDI Out playing")) == "64");
    CHECK(app.part(in_settings("MIDI Out track")).on);
    CHECK(app.part(in_settings("MIDI Out sync")).on);
    CHECK(app.value(in_settings("slider:MIDI Out offset")) == "-12.5");

    // With an input's clock to follow, the tempo waits for it.
    app.click(in_settings("MIDI In sync"));
    wait_on(app, in_settings("MIDI In sync"));
    app.wait_until({"Transport", "slider:Tempo"}, "is off",
                   [](const Part& part) { return !part.enabled; });
    app.wait_value({"Transport", "Tempo source"}, "Clock");
    app.wait_value({"Status bar", "Clock out"}, "stopped");
}

TEST_CASE("Plugin folders are added, switched off and removed, and scanned",
          "[ui][PLG-1][PLG-3]")
{
    AppWindow app{{.test_plugins = true}};
    open_settings(app, "Plugins");
    const Path scan = in_settings("label:Scan");
    app.wait_until(scan, "found the plugins", [](const Part& part) {
        return part.value.starts_with("Found ");
    });

    // A folder of the user's own.
    const std::filesystem::path folder = app.temporary() / "more plugins";
    std::filesystem::create_directory(folder);
    app.click(in_settings("button:Add folder..."));
    app.answer_chooser("Add a plugin folder", folder);
    const Path added = in_settings("toggle:" + folder.string());
    wait_on(app, added);
    app.click(in_settings("button:Rescan"));
    app.wait_until(scan, "skipped what it knows", [](const Part& part) {
        return part.value.find("(0 scanned") != std::string::npos;
    });
    app.click(in_settings("button:Clean rescan"));
    app.wait_until(scan, "scanned all again", [](const Part& part) {
        return part.value.find(", 0 from the cache)") != std::string::npos;
    });

    app.click(added);
    wait_off(app, added);
    app.wait_until(scan, "asks for a scan", [](const Part& part) {
        return part.value.find("Folders or plugins changed: rescan to apply.") != std::string::npos;
    });
    app.click(in_settings("button:Remove " + folder.string()));
    app.wait_gone(added);
}

TEST_CASE("Plugins share a process, or run alone", "[ui][PLG-10]")
{
    AppWindow app{{.test_plugins = true}};
    open_settings(app, "Plugins");
    app.wait_until(in_settings("label:Scan"), "found the plugins",
                   [](const Part& part) { return part.value.starts_with("Found "); });
    app.scroll(in_settings("label:Folders scanned"), -60);
    const Path mode = in_settings("choice:Run plugins in");
    app.choose(mode, "A process for each vendor");
    app.wait_value(mode, "A process for each vendor");
    app.choose(mode, "A process for each plugin");
    app.wait_value(mode, "A process for each plugin");
    app.choose(mode, "One shared process");
    app.wait_value(mode, "One shared process");

    const Path alone = in_settings("toggle:" + test_effect + " (CLAP) alone");
    app.click(alone);
    wait_on(app, alone);
    app.click(alone);
    wait_off(app, alone);
}

TEST_CASE("A plugin that crashes the scan twice is listed, and enabled again",
          "[ui][PLG-2][UI-10]")
{
    AppWindow app{{.test_plugins = true, .plugin_scan = "crash"}};
    open_settings(app, "Plugins");
    const Path none = in_settings(
        "None. A plugin file that crashes or hangs the scan twice is listed here.");
    const Path scan = in_settings("label:Scan");
    app.wait_until(scan, "found the plugins",
                   [](const Part& part) { return part.value.starts_with("Found "); });
    CHECK(app.shows(none));
    app.click(in_settings("button:Rescan"));
    app.wait_gone(none);
    const Look look = app.look();
    const auto& parts = look.parts();
    const auto enable = std::ranges::find_if(parts, [](const Part& part) {
        return part.name.starts_with("Enable ") && part.name.ends_with("evenflow-test-crash.clap");
    });
    REQUIRE(enable != parts.end());
    app.click(in_settings("button:" + enable->name));
    app.wait_for(none);
    app.wait_until(scan, "asks for a scan", [](const Part& part) {
        return part.value.find("rescan to apply") != std::string::npos;
    });
}

TEST_CASE("A scan that takes long shows how far it is", "[ui][PLG-2][UI-10]")
{
    // One plugin file never answers, and is given up after half a minute.
    AppWindow app{{.test_plugins = true, .plugin_scan = "hang"}};
    add_midi_track(app);
    app.click({"Chain", "+ Device"});
    app.wait_for({"menu:", "menu item:Looking for plugins..."});
    CHECK_FALSE(app.part({"menu:", "menu item:Looking for plugins..."}).enabled);
    app.press("escape");
    app.wait_gone({"menu:"});
    open_settings(app, "Plugins");
    app.wait_for(in_settings("Scanning"));
    CHECK_FALSE(app.part(in_settings("button:Rescan")).enabled);
    CHECK_FALSE(app.part(in_settings("button:Clean rescan")).enabled);
}

TEST_CASE("The general preferences are kept, and new Projects start with them",
          "[ui][AUD-2][TR-10][AUD-31][MPE-9]")
{
    AppWindow app{{}};
    open_settings(app, "General");
    app.choose(in_settings("choice:Autosave every"), "15 seconds");
    app.choose(in_settings("choice:Launch quantization of a new Project"), "2 bars");
    app.choose(in_settings("choice:Stretch mode of new clips"), "Tape");
    app.choose(in_settings("choice:Imported files"), "Reference in place");
    app.choose(in_settings("choice:MIDI files with several channels"), "Read as MPE");
    app.choose(in_settings("choice:Sound played from the disk"), "Longer than 5 minutes");
    app.choose(in_settings("choice:Launching the selected Scene"), "Selects the next Scene");
    CHECK(app.value({"Transport", "choice:Launch quantization"}) == "1 bar"); // this one's own

    quit_and_start_again(app);
    app.wait_value({"Transport", "choice:Launch quantization"}, "2 bars");
    open_settings(app, "General");
    CHECK(app.value(in_settings("choice:Autosave every")) == "15 seconds");
    CHECK(app.value(in_settings("choice:Stretch mode of new clips")) == "Tape");
    CHECK(app.value(in_settings("choice:Imported files")) == "Reference in place");
    CHECK(app.value(in_settings("choice:MIDI files with several channels")) == "Read as MPE");
    CHECK(app.value(in_settings("choice:Sound played from the disk")) == "Longer than 5 minutes");
    CHECK(app.value(in_settings("choice:Launching the selected Scene")) == "Selects the next Scene");
    app.close_window("Settings");
    app.wait_gone({"window:Settings"});

    write_tone(app.temporary() / "tone.wav");
    import_file(app, app.temporary() / "tone.wav", "Audio 1, 1");
    app.wait_value({"component:Clip", "Stretch mode"}, "Tape");
}

TEST_CASE("The audio settings show what comes in, and an Outboard is made there",
          "[ui][IO-8][LAT-9][UI-152][sound]")
{
    AppWindow app{{.sound = true}};
    open_settings(app, "Audio");
    app.wait_for(in_settings("In 1 level"));

    app.click(in_settings("button:+ Outboard"));
    app.wait_value(in_settings("editor:Outboard 1 name"), "Outboard 1");
    app.enter(in_settings("editor:Outboard 1 name"), "Modular");
    app.click(in_settings("button:Outboard 1 outputs"));
    app.pick({"Main R"});
    app.wait_value(in_settings("button:Outboard 1 outputs"), "Outputs: Main R");
    app.click(in_settings("button:Outboard 1 inputs"));
    app.pick({"In 1"});
    app.wait_value(in_settings("button:Outboard 1 inputs"), "Inputs: In 1");
    app.click(in_settings("button:Outboard 1 inputs"));
    app.pick({"In 2"});
    app.wait_value(in_settings("button:Outboard 1 inputs"), "Inputs: In 1, In 2");
    app.enter(in_settings("editor:Outboard 1 time"), "200");
    app.wait_value(note, "What an Outboard takes itself is from -20 to 100 ms");
    app.enter(in_settings("editor:Outboard 1 time"), "1.5");
    const Path in_time = in_settings("toggle:Outboard 1 in time");
    wait_on(app, in_time);
    app.click(in_time);
    wait_off(app, in_time);

    // A second one cannot have the same.
    app.click(in_settings("button:+ Outboard"));
    app.enter(in_settings("editor:Outboard 2 name"), "Modular");
    app.wait_value(note, "Each Outboard needs a name of its own");
    app.wait_value(in_settings("editor:Outboard 2 name"), "Outboard 1");
    app.click(in_settings("button:Remove Outboard 2"));
    app.wait_gone(in_settings("editor:Outboard 2 name"));

    app.click(in_settings("button:Apply"));
    app.wait_value(note, "Applied");
    quit_and_start_again(app);
    open_settings(app, "Audio");
    app.wait_value(in_settings("editor:Outboard 1 name"), "Modular");
    app.wait_value(in_settings("button:Outboard 1 inputs"), "Inputs: In 1, In 2");
    app.wait_value(in_settings("editor:Outboard 1 time"), "1.5");
    wait_off(app, in_time);
}

TEST_CASE("What is typed in the audio settings is taken before a click changes the rows",
          "[ui][IO-8][UI-152][sound]")
{
    AppWindow app{{.sound = true}};
    open_settings(app, "Audio");
    app.wait_for(in_settings("In 1 level"));
    app.click(in_settings("button:+ Outboard"));
    app.click(in_settings("button:+ Outboard"));
    app.wait_value(in_settings("editor:Outboard 2 name"), "Outboard 2");
    // No Return: the name is taken when the keys leave the field, which the click makes them do.
    app.click(in_settings("editor:Outboard 2 name"));
    app.press("ctrl+a");
    app.type("Tape");
    app.click(in_settings("button:Remove Outboard 1"));
    app.wait_gone(in_settings("editor:Outboard 2 name"));
    app.wait_value(in_settings("editor:Outboard 1 name"), "Tape");
    // The last one, with the keys in it.
    app.click(in_settings("editor:Outboard 1 name"));
    app.click(in_settings("button:Remove Outboard 1"));
    app.wait_gone(in_settings("editor:Outboard 1 name"));

    // CV stays off, though the keys were in the span that goes with it.
    app.click(in_settings("In 1 CV"));
    app.click(in_settings("In 1 span"));
    app.click(in_settings("In 1 CV"));
    app.wait_gone(in_settings("In 1 span"));
    // What is typed is applied.
    app.click(in_settings("In 1 name"));
    app.press("ctrl+a");
    app.type("Voice");
    app.click(in_settings("button:Apply"));
    app.wait_value(note, "Applied");
    quit_and_start_again(app);
    open_settings(app, "Audio");
    app.wait_value(in_settings("In 1 name"), "Voice");
}

TEST_CASE("What a cable brings back is measured, and an Outboard is heard over it",
          "[ui][UI-152][LAT-7][LAT-9][IO-8][sound]")
{
    AppWindow app{{.sound = true}};
    app.start_beside(EVENFLOW_TEST_OSCILLATOR, {"cable", "Evenflow:Main L", "Evenflow:In 1"});
    app.click({"Transport", "button:Metronome"});
    open_settings(app, "Audio");
    const auto says = [&](const Path& where, const std::string& text) {
        app.wait_until(where, "says " + text, [&text](const Part& part) {
            return part.value.find(text) != std::string::npos;
        });
    };
    const auto in_measuring = [](const std::string& part) {
        return Path{"window:Measure round trip", part};
    };
    app.click(in_settings("button:Measure round trip..."));
    app.choose(in_measuring("choice:Out of"), "Main L");
    app.choose(in_measuring("choice:Into"), "In 1");
    app.click(in_measuring("button:Send the sound"));
    app.wait_value(in_measuring("label:Round trip"), "Found");
    says(in_measuring("label:About the measurement"), "Measured, three times");
    app.click(in_measuring("button:Use this"));
    app.wait_gone({"window:Measure round trip"});

    app.click(in_settings("button:+ Outboard"));
    app.click(in_settings("button:Outboard 1 outputs"));
    app.pick({"Main L"});
    app.wait_value(in_settings("button:Outboard 1 outputs"), "Outputs: Main L");
    app.click(in_settings("button:Outboard 1 inputs"));
    app.pick({"In 1"});
    app.wait_value(in_settings("button:Outboard 1 inputs"), "Inputs: In 1");
    app.click(in_settings("button:Apply"));
    app.wait_value(note, "Applied");

    const Path level = {"window:Settings", "In 1 level", "meter:Peak"};
    app.wait_value(level, "silent");
    app.click({"Transport", "button:Play"});
    app.wait_until(level, "hears the click",
                   [](const Part& part) { return part.value != "silent"; });
    app.keep_picture("settings-outboard");
}
