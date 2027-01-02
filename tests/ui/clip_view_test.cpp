// SPDX-License-Identifier: AGPL-3.0-or-later

// The properties of the selected clip, and an audio clip's waveform with its
// Anchors (AUD, UI-4). The note editor has tests of its own.

#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <vector>

using namespace evenflow::test::ui;

namespace {

Path in_clip(const std::string& part)
{
    return {"component:Clip", part};
}

// Two bars of a tone at 120 BPM in the first Slot, its clip selected.
void import_tone(AppWindow& app)
{
    write_tone(app.home() / "tone.wav", 4.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 1");
    app.wait_value(in_clip("editor:Name"), "tone");
    app.wait_value({"component:Clip", "Waveform", "wave:Peaks"},
                   "668 of 668"); // the whole file is drawn
}

void enter_and_wait(AppWindow& app, const std::string& field, const std::string& typed,
                    const std::string& shown)
{
    INFO(field);
    app.enter(in_clip("editor:" + field), typed);
    app.wait_value(in_clip("editor:" + field), shown);
}

void choose_for(AppWindow& app, const std::string& list, const std::string& item)
{
    INFO(list);
    app.choose(in_clip(list), item);
    app.wait_value(in_clip(list), item);
}

void pick_for(AppWindow& app, const std::string& button, const std::string& item,
              const std::string& shown)
{
    INFO(button);
    app.click(in_clip("button:" + button));
    app.pick({item});
    app.wait_value(in_clip("button:" + button), shown);
}

bool is_enabled(const Part& part)
{
    return part.enabled;
}

bool is_disabled(const Part& part)
{
    return !part.enabled;
}

const Path waveform{"component:Clip", "Waveform"};

Path anchor(int number)
{
    return {"component:Clip", "Waveform", "anchor:Anchor " + std::to_string(number)};
}

} // namespace

TEST_CASE("A clip's name, colour and launch settings are set", "[ui][AUD-40][AUD-45][AUD-47][GRID-81][UI-4]")
{
    AppWindow app;
    app.click({"Show the clip"});
    CHECK(app.value(in_clip("Hint")) == "Select a clip to see its properties.");
    import_tone(app);

    enter_and_wait(app, "Name", "Drone", "Drone");
    app.wait_value({"Grid", "slot:Audio 1, 1"}, "Drone");
    app.press("ctrl+z");
    app.wait_value(in_clip("editor:Name"), "tone");

    pick_for(app, "Colour", "Teal", "Teal");
    pick_for(app, "Colour", "Track's colour", "Track's");
    CHECK(app.value(in_clip("choice:Launch mode")) == "Trigger");
    choose_for(app, "choice:Launch mode", "Repeat");
    app.wait_value({"Grid", "slot:Audio 1, 1"}, "tone, Repeat");
    app.press("ctrl+z");
    app.wait_value(in_clip("choice:Launch mode"), "Trigger");
    app.wait_value({"Grid", "slot:Audio 1, 1"}, "tone");
    app.click(in_clip("Legato"));
    wait_on(app, in_clip("Legato"));
    app.press("ctrl+z");
    wait_off(app, in_clip("Legato"));
    enter_and_wait(app, "Velocity to volume", "60", "60 %");
    enter_and_wait(app, "Velocity to volume", "200", "100 %");
    choose_for(app, "choice:Launch quantization", "1/4");
    choose_for(app, "choice:Launch quantization", "Global");
    choose_for(app, "choice:Time signature", "3/4");
    choose_for(app, "choice:Time signature", "Project's");

    app.click(in_clip("Active"));
    wait_off(app, in_clip("Active"));
    app.press("ctrl+z");
    wait_on(app, in_clip("Active"));
    app.click(in_clip("Declick"));
    wait_off(app, in_clip("Declick"));
}

TEST_CASE("A clip's region and loop are typed", "[ui][AUD-11][AUD-12][AUD-41][AUD-42]")
{
    AppWindow app;
    import_tone(app);
    CHECK(app.value(in_clip("editor:Start")) == "1.1");
    CHECK(app.value(in_clip("editor:End")) == "3.1");
    enter_and_wait(app, "Start", "1.3", "1.3");
    app.wait_value({"component:Clip", "Waveform", "marker:Start"}, "25.0 %");

    enter_and_wait(app, "Loop length", "1 bar", "1 bar");
    enter_and_wait(app, "Loop start", "2.1", "2.1");
    app.wait_value({"component:Clip", "Waveform", "marker:Loop"}, "50.0 % to 100.0 %");
    app.click(in_clip("toggle:Loop"));
    wait_off(app, in_clip("toggle:Loop"));
    app.wait_gone({"component:Clip", "Waveform", "marker:Loop"});
    enter_and_wait(app, "End", "2.1", "2.1");
    app.wait_value({"component:Clip", "Waveform", "marker:End"}, "50.0 %");

    // Its own time signature, or the Project's again.
    const Path signature = in_clip("choice:Time signature");
    app.wait_value(signature, "Project's");
    app.choose(signature, "3/4");
    app.wait_value(signature, "3/4");
    app.choose(signature, "Project's");
    app.wait_value(signature, "Project's");

    // Nonsense is refused in words, and the field says what still holds.
    app.enter(in_clip("editor:Start"), "soon");
    app.wait_until(in_clip("Message"), "says why", says_something);
    app.wait_value(in_clip("editor:Start"), "1.3");
    app.enter(in_clip("editor:Start"), "1.2");
    app.wait_gone(in_clip("Message"));

    // Escape leaves the field as it was.
    app.click(in_clip("editor:End"));
    app.type("9");
    CHECK(app.shows(in_clip("editor:End"))); // and has its name while it is typed in (UI-65)
    app.press("escape");
    app.wait_value(in_clip("editor:End"), "2.1");

    // Without Stretch the positions are times in the file, and there is no loop.
    app.click(in_clip("Stretch"));
    wait_off(app, in_clip("Stretch"));
    app.wait_value(in_clip("editor:Start"), "0.000 s");
    enter_and_wait(app, "Start", "0.5", "0.500 s");
    enter_and_wait(app, "End", "3", "3.000 s");
    CHECK_FALSE(app.part(in_clip("toggle:Loop")).enabled);
    CHECK_FALSE(app.part(in_clip("editor:Loop start")).enabled);
}

TEST_CASE("A clip's gain, pitch and Stretch mode are set",
          "[ui][AUD-10][AUD-30][AUD-31][AUD-43][AUD-44][UI-21]")
{
    AppWindow app;
    import_tone(app);
    struct Setting {
        const char* name;
        const char* typed;
        const char* shown;
        const char* start;
    };
    for (const Setting& setting : std::vector<Setting>{{"Gain", "-9", "-9.0 dB", "0.0 dB"},
                                                       {"Transpose", "7", "7 st", "0 st"},
                                                       {"Detune", "-25", "-25 ct", "0 ct"}}) {
        INFO(setting.name);
        const Path slider = in_clip(std::string{"slider:"} + setting.name);
        CHECK(app.value(slider) == setting.start);
        app.set(slider, setting.typed);
        app.wait_value(slider, setting.shown);
        app.double_click_at(slider, {20, 6});
        app.wait_value(slider, setting.start);
    }
    app.click(in_clip("Keep formants"));
    wait_on(app, in_clip("Keep formants"));

    // Tape has the tempo move the pitch, so there is no other way to.
    choose_for(app, "choice:Stretch mode", "Tape");
    for (const char* part : {"slider:Transpose", "slider:Detune", "Keep formants"}) {
        app.wait_until(in_clip(part), "is off", is_disabled);
    }
    choose_for(app, "choice:Stretch mode", "Smooth");
    app.wait_until(in_clip("slider:Transpose"), "is on", is_enabled);
    app.click(in_clip("Stretch"));
    app.wait_until(in_clip("choice:Stretch mode"), "is off", is_disabled);
    app.wait_until(in_clip("slider:Transpose"), "is off", is_disabled);
}

TEST_CASE("The source tempo is typed, halved, doubled and fitted to bars",
          "[ui][AUD-23][AUD-25][AUD-26]")
{
    AppWindow app;
    import_tone(app);
    enter_and_wait(app, "Source tempo", "100", "100.00");
    app.press("ctrl+z");
    app.wait_value(in_clip("editor:Source tempo"), "120.00");
    app.click(in_clip("Halve the tempo"));
    app.wait_value(in_clip("editor:Source tempo"), "60.00");
    app.click(in_clip("Double the tempo"));
    app.wait_value(in_clip("editor:Source tempo"), "120.00");
    app.click(in_clip("Fit to bars"));
    app.pick({"4 bars"});
    app.wait_value(in_clip("editor:Source tempo"), "240.00");
    app.right_click_at(waveform, {300, 150});
    app.pick({"Fit to", "1 bar"});
    app.wait_value(in_clip("editor:Source tempo"), "60.00");
}

TEST_CASE("Anchors are added, slid, moved and deleted on the waveform",
          "[ui][AUD-21][AUD-22][AUD-24]")
{
    AppWindow app;
    import_tone(app);
    // The places below are points of a waveform 596 wide.
    app.resize_window("Untitled - Evenflow", {1368, 900});
    app.wait_value({"component:Clip", "Waveform", "wave:Peaks"}, "596 of 596");
    app.double_click_at(waveform, {150, 150});
    app.wait_for(anchor(3));
    app.wait_value(anchor(2), "25.2 %");

    // Slid, it is at another place in the file; the music stays.
    app.drag_at(waveform, {150, 100}, {180, 100});
    app.wait_until(anchor(2), "has slid", [](const Part& part) { return part.value == "30.2 %"; });
    app.press("ctrl+z");
    app.wait_value(anchor(2), "25.2 %");

    // Moved, the music is at another place; the Anchor keeps its own.
    enter_and_wait(app, "Start", "1.3", "1.3");
    const Path start{"component:Clip", "Waveform", "marker:Start"};
    app.wait_value(start, "25.0 %");
    app.drag_at(waveform, {150, 100}, {300, 100}, "shift");
    app.wait_value(start, "12.6 %");
    CHECK(app.value(anchor(2)) == "25.2 %");
    app.press("ctrl+z");
    app.wait_value(start, "25.0 %");

    // The last one moved re-times the whole clip.
    CHECK(app.value(in_clip("editor:Source tempo")) == "120.00");
    app.drag_at(waveform, {595, 100}, {297, 100}, "shift");
    app.wait_value(in_clip("editor:Source tempo"), "60.00");
    app.press("ctrl+z");
    app.wait_value(in_clip("editor:Source tempo"), "120.00");
    enter_and_wait(app, "Start", "1.1", "1.1");

    app.right_click_at(waveform, {150, 100});
    app.pick({"Delete Anchor"});
    app.wait_gone(anchor(3));
    app.right_click_at(waveform, {300, 100});
    app.pick({"Add Anchor here"});
    app.wait_for(anchor(3));
    app.right_click_at(waveform, {75, 100});
    app.pick({"Set downbeat here"});
    // What was before it goes: the file plays from there, and the Anchor is the first.
    app.wait_value(anchor(1), "12.6 %");
    app.wait_value(start, "12.6 %");
    CHECK(app.value(in_clip("editor:Start")) == "1.1");
}

TEST_CASE("The Anchor chosen is worked on with the buttons over the waveform",
          "[ui][UI-85][AUD-22][AUD-24]")
{
    AppWindow app;
    import_tone(app);
    app.wait_value({"Clip shown"}, "tone");
    app.wait_value({"Kind of clip"}, "Audio clip");
    const Path add = in_clip("button:Add Anchor here");
    const Path remove = in_clip("button:Delete Anchor");
    const Path place = in_clip("Place chosen");
    app.wait_value(place, "Anchor 1 of 2, at 1.1.1");
    CHECK_FALSE(app.part(add).enabled);
    CHECK(app.look().find({"component:Clip", "Waveform", "time:1.2"}).size() == 1);

    // Between two of them, where there is none.
    app.click_at(waveform, {334, 120});
    app.wait_value(place, "No Anchor at 2.1.1");
    CHECK_FALSE(app.part(remove).enabled);
    app.click(add);
    app.wait_value(place, "Anchor 2 of 3, at 2.1.1");
    app.click_at(waveform, {667, 120});
    app.wait_value(place, "Anchor 3 of 3, at 3.1.1");
    app.click_at(waveform, {335, 120});
    app.wait_value(place, "Anchor 2 of 3, at 2.1.1");
    app.click(remove);
    app.wait_value(place, "No Anchor at 2.1.1");
    app.press("ctrl+z");
    app.wait_value(place, "Anchor 2 of 3, at 2.1.1");

    app.click(in_clip("button:Set downbeat here"));
    app.wait_value(anchor(1), "50.0 %");
    app.wait_value(place, "Anchor 1 of 2, at 1.1.1");

    // The waveform uses the height.
    const int before = app.part(waveform).height;
    app.click({"Fill the window"});
    app.wait_until(waveform, "is tall",
                   [before](const Part& part) { return part.height > before + 300; });
    app.click(in_clip("Stretch"));
    app.wait_value(place, "No Anchors: Stretch is off");
    CHECK_FALSE(app.part(in_clip("button:Set downbeat here")).enabled);
}

TEST_CASE("A clip's Clip Automation is chosen, drawn and given a length under the waveform",
          "[ui][UI-129][CLA-1][CLA-2][CLA-3]")
{
    AppWindow app;
    import_tone(app);
    CHECK(app.value(in_clip("choice:Curve")) == "None");
    app.click(in_clip("+ Clip Automation"));
    app.pick({"Volume"});
    app.wait_value(in_clip("choice:Curve"), "Volume");
    const std::string curve = "Points: Volume";
    const Part area = app.part(in_clip(curve));
    app.double_click_at(in_clip(curve), {area.width / 2, area.height / 2});
    const Path point{"component:Clip", curve, "point:2.1"};
    app.wait_for(point); // under the second bar of the waveform
    app.double_click_at(in_clip(curve), {area.width / 4, area.height - 6});
    app.wait_for({"component:Clip", curve, "point:1.3"});

    choose_for(app, "choice:Length of the curve", "1 bar");
    app.press("ctrl+z");
    app.wait_value(in_clip("choice:Length of the curve"), "The clip's");
    app.click(in_clip("Draw in the clip's curve"));
    app.drag_at(in_clip(curve), {area.width / 2 + 40, 20}, {area.width / 2 + 160, 30});
    app.wait_for({"component:Clip", curve, "point:2.2"});
    app.click(in_clip("Draw in the clip's curve"));

    app.choose(in_clip("choice:Curve"), "None");
    app.wait_gone(in_clip(curve));
    app.choose(in_clip("choice:Curve"), "Volume");
    app.wait_for(point);
}

TEST_CASE("A clip's curve for Clip Modulation is drawn under it, and in the Source tab",
          "[ui][UI-129][CLM-1]")
{
    AppWindow app;
    import_tone(app);
    app.click(in_clip("+ Clip Modulation"));
    app.wait_value(in_clip("choice:Curve"), "C1  Clip Modulation 1");
    const std::string curve = "Points: Clip Modulation 1";
    const Part area = app.part(in_clip(curve));
    app.double_click_at(in_clip(curve), {area.width / 2, 8});
    app.wait_for({"component:Clip", curve, "point:2.1"});

    app.click(listed("Clip Modulation 1"));
    const Path there{"component:CV", curve, "point:2.1"};
    app.wait_for(there);
    app.press("ctrl+z");
    app.wait_gone(there);
}

TEST_CASE("The Scene tab sets a Scene, launches it and says what that does",
          "[ui][UI-86][GRID-10][sound]")
{
    AppWindow app{{.sound = true}};
    app.choose({"Transport", "Launch quantization"}, "None");
    write_tone(app.home() / "tone.wav", 64.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 1");
    add_midi_track(app);
    app.double_click({"Grid", "slot:MIDI 1, 2"});
    app.wait_value({"Grid", "slot:MIDI 1, 2"}, "MIDI clip");
    const auto in_scene = [](const std::string& part) { return Path{"component:Scene", part}; };
    const auto does = [](const std::string& track) {
        return Path{"component:Launching it does this", "text:" + track};
    };
    app.click({"Grid", "scene:1"});
    show_scene(app);
    app.wait_value(in_scene("Scene shown"), "Scene 1");
    app.enter(in_scene("editor:Scene name"), "Intro");
    app.wait_for({"Grid", "scene:1  Intro"});
    app.wait_value(in_scene("Scene shown"), "Intro");
    app.click(in_scene("button:Scene colour"));
    app.pick({"Teal"});
    app.wait_value(in_scene("button:Scene colour"), "Teal");
    app.press("ctrl+z");
    app.wait_value(in_scene("button:Scene colour"), "Default");

    app.wait_value(does("Audio 1"), "starts tone");
    app.wait_value(does("MIDI 1"), "stays silent");
    CHECK_FALSE(app.part(in_scene("button:Capture playing clips")).enabled);
    app.click(in_scene("button:Launch the Scene"));
    app.wait_value(does("Audio 1"), "starts tone, now tone");
    // Another Scene, which has a stop mark there.
    app.click({"Grid", "scene:2"});
    app.wait_value(does("Audio 1"), "stops, now tone");
    app.wait_value(does("MIDI 1"), "starts MIDI clip");

    // What plays, as a Scene of its own below this one.
    app.click(in_scene("button:Capture playing clips"));
    app.wait_value(in_scene("Scene shown"), "Scene 3");
    app.wait_value({"Grid", "slot:Audio 1, 3"}, "tone");
}

TEST_CASE("A clip is played from a place in it, and nudged", "[ui][GRID-50][GRID-51][GRID-52][sound]")
{
    AppWindow app{{.sound = true}};
    write_tone(app.home() / "tone.wav", 64.0);
    import_file(app, app.home() / "tone.wav", "Audio 1, 1");
    app.choose({"Transport", "Launch quantization"}, "None");
    const Path played{"Grid", "progress:Audio 1, 1"};
    const auto between = [&](const Path& path, double from, double to) {
        app.wait_until("it is between " + std::to_string(from) + " and " + std::to_string(to)
                           + " percent through",
                       [&] {
                           const auto found = app.look().find(path);
                           const double percent =
                               found.empty() ? -1.0 : std::stod(found.front().value);
                           return percent >= from && percent <= to;
                       });
    };
    // Launched there, as nothing plays, and moved while it does.
    const Path wave{"component:Clip", "Waveform", "wave:Peaks"};
    const int width = app.part(wave).width;
    app.click_at(wave, {width / 2, 60}, "ctrl");
    between(played, 50.0, 60.0);
    app.click_at(wave, {width / 4, 60}, "ctrl");
    between(played, 25.0, 35.0);
    app.wait_for({"component:Clip", "Waveform", "marker:Playing"});

    // By eight bars, 16 s of the 64.
    app.choose({"Transport", "Launch quantization"}, "8 bars");
    app.click({"Grid", "track:Audio 1"});
    app.press("ctrl+shift+right");
    between(played, 50.0, 70.0);
    app.pick_from_menu({"Edit", "Clips and Time", "Nudge Clip Back"});
    between(played, 25.0, 49.0);

    // A MIDI clip, on its ruler: a bar is 12 s at 20 BPM.
    app.set({"Transport", "slider:Tempo"}, "20");
    app.choose({"Transport", "Launch quantization"}, "None");
    add_midi_track(app);
    app.double_click({"Grid", "slot:MIDI 1, 1"});
    const Path ruler{"component:Clip", "component:Notes", "time:Ruler"};
    app.wait_for(ruler);
    app.click_at(ruler, {app.part(ruler).width / 2, 6}, "ctrl");
    between({"Grid", "progress:MIDI 1, 1"}, 50.0, 80.0);
}

TEST_CASE("A clip's Next Action is set and carried out",
          "[ui][UI-35][UI-36][NEXT-1][NEXT-7][NEXT-9][sound]")
{
    AppWindow app{{.sound = true}};
    app.choose({"Transport", "Launch quantization"}, "None");
    add_midi_track(app);
    app.double_click({"Grid", "slot:MIDI 1, 2"});
    app.wait_until({"Grid", "slot:MIDI 1, 2"}, "is selected",
                   [](const Part& part) { return part.selected; });
    app.double_click({"Grid", "slot:MIDI 1, 1"});
    app.wait_until({"Grid", "slot:MIDI 1, 1"}, "is selected",
                   [](const Part& part) { return part.selected; });

    CHECK_FALSE(app.part(in_clip("Next Action A")).enabled);
    app.click(in_clip("toggle:Next Action"));
    app.wait_value({"Grid", "slot:MIDI 1, 1"}, "MIDI clip, Next Action");
    app.wait_value(in_clip("Next Action A"), "Next");
    app.wait_value(in_clip("Next Action B"), "Play on");
    app.wait_value(in_clip("Times played"), "1 time");
    app.choose(in_clip("Next Action B"), "Jump to 3");
    app.wait_value(in_clip("Next Action B"), "Jump to 3");
    app.set(in_clip("slider:Chance of A"), "40");
    app.wait_value(in_clip("slider:Chance of A"), "40%");
    app.set(in_clip("slider:Chance of A"), "100");
    app.enter(in_clip("Times played"), "3");
    app.wait_value(in_clip("Times played"), "3 times");
    app.choose(in_clip("Next Action time"), "After");
    app.wait_value(in_clip("Time after launch"), "1 bar");
    app.enter(in_clip("Time after launch"), "3 beats");
    app.wait_value(in_clip("Time after launch"), "3 beats");
    app.press("ctrl+z");
    app.wait_value(in_clip("Time after launch"), "1 bar");
    app.choose(in_clip("Next Action time"), "Played");
    app.wait_value(in_clip("Times played"), "3 times");
    app.enter(in_clip("Times played"), "1");
    app.wait_value(in_clip("Times played"), "1 time");

    // Turned off for the Project, and on again.
    app.click({"Transport", "button:Next Actions"});
    wait_off(app, {"Transport", "button:Next Actions"});
    app.click({"Transport", "button:Next Actions"});
    wait_on(app, {"Transport", "button:Next Actions"});

    // The clip is a bar long: the other is pending all along, and follows it.
    launch(app, {"Grid", "slot:MIDI 1, 1"});
    app.wait_until({"Grid", "slot:MIDI 1, 1"}, "says how soon", [](const Part& part) {
        return part.value.starts_with("MIDI clip, Next Action in 0.");
    });
    app.wait_until({"Grid", "slot:MIDI 1, 2"}, "plays", [](const Part& part) { return part.on; });
    CHECK_FALSE(app.part({"Grid", "slot:MIDI 1, 1"}).on);
}

TEST_CASE("A Scene's Next Action is set and carried out", "[ui][UI-36][NEXT-10][NEXT-11][sound]")
{
    AppWindow app{{.sound = true}};
    app.choose({"Transport", "Launch quantization"}, "None");
    add_midi_track(app);
    for (const char* slot : {"slot:MIDI 1, 1", "slot:MIDI 1, 2"}) {
        app.double_click({"Grid", slot});
        app.wait_until({"Grid", slot}, "is selected",
                       [](const Part& part) { return part.selected; });
    }
    const auto in_scene = [](const std::string& part) { return Path{"component:Scene", part}; };
    app.click({"Grid", "scene:1"});
    show_scene(app);
    app.wait_value(in_scene("Scene shown"), "Scene 1");
    app.click(in_scene("toggle:Next Action"));
    app.wait_value({"Grid", "scene:1"}, "Next Action");
    app.wait_value(in_scene("Next Action time"), "After");
    app.wait_value(in_scene("Time after launch"), "4 bars");
    app.choose(in_scene("Next Action time"), "Played");
    app.wait_value(in_scene("Times played"), "1 time");
    app.press("ctrl+z");
    app.wait_value(in_scene("Time after launch"), "4 bars");
    app.enter(in_scene("Time after launch"), "1 bar");
    app.wait_value(in_scene("Time after launch"), "1 bar");

    app.click({"Grid", "scene:1"}); // as Return in a field is the field's
    app.press("return");
    app.wait_until({"Grid", "slot:MIDI 1, 1"}, "plays", [](const Part& part) { return part.on; });
    app.wait_until({"Grid", "slot:MIDI 1, 2"}, "plays", [](const Part& part) { return part.on; });
}

TEST_CASE("A part of the waveform is selected, and the clip cropped to it", "[ui][TED-8]")
{
    AppWindow app;
    import_tone(app);
    const Path part{"component:Clip", "Waveform", "time selection:Selected part"};
    // Eight beats in 668 points.
    app.drag_at(waveform, {170, 100}, {500, 100});
    app.wait_value(part, "25.0 % to 75.0 %");
    app.press("shift+right");
    app.wait_value(part, "25.0 % to 87.5 %");
    app.press("ctrl+shift+x");
    app.wait_gone(part);
    app.wait_value({"component:Clip", "Waveform", "marker:Start"}, "25.0 %");
    app.wait_value({"component:Clip", "Waveform", "marker:End"}, "87.5 %");
    app.pick_from_menu({"Edit", "Undo Crop"});
    app.wait_value({"component:Clip", "Waveform", "marker:End"}, "100.0 %");
}

TEST_CASE("The waveform is zoomed, scrolled and shown whole again", "[ui][UI-171]")
{
    AppWindow app;
    import_tone(app);
    const Path sight{"component:Clip", "Waveform", "scroll:Part in sight"};
    const Path second_bar{"component:Clip", "Waveform", "time:2"};
    const int before = app.part(second_bar).x;

    // What is under the pointer stays there.
    const Part wave = app.part(waveform);
    app.scroll_at(waveform, {before - wave.x, 100}, 3, "ctrl");
    app.wait_for(sight);
    app.wait_for({"component:Clip", "Waveform", "time:2"});
    CHECK(std::abs(app.part(second_bar).x - before) <= 1);
    app.keep_picture("waveform-zoomed");
    app.scroll_at(waveform, {200, 100}, 50); // to the start
    app.wait_until(sight, "is at the start",
                   [](const Part& part) { return part.value.starts_with("0.0 %"); });
    app.scroll_at(waveform, {200, 100}, -50);
    app.wait_until(sight, "is at the end",
                   [](const Part& part) { return part.value.ends_with("100.0 %"); });

    app.right_click(waveform);
    app.pick({"Show the whole waveform"});
    app.wait_gone(sight);
    app.click_at(waveform, {300, 100});
    app.press("ctrl+equal");
    app.wait_for(sight);
    app.press("ctrl+minus");
    app.wait_gone(sight);
}

TEST_CASE("The start, the end and the loop are dragged over the waveform",
          "[ui][UI-172][AUD-40][AUD-41]")
{
    AppWindow app;
    import_tone(app); // eight beats in 668 points
    const auto in_wave = [](const std::string& part) {
        return Path{"component:Clip", "Waveform", part};
    };
    constexpr int beat = 668 / 8;
    app.drag(in_wave("handle:Start handle"), 2 * beat, 0);
    app.wait_value(in_wave("marker:Start"), "25.0 %");
    app.wait_value(in_clip("editor:Start"), "1.3");
    app.drag(in_wave("handle:End handle"), -beat, 0);
    app.wait_value(in_wave("marker:End"), "87.5 %");
    app.drag(in_wave("handle:Loop end handle"), -3 * beat, 0);
    app.wait_value(in_wave("marker:Loop"), "25.0 % to 50.0 %");
    app.drag(in_wave("handle:Loop handle"), 2 * beat, 0);
    app.wait_value(in_wave("marker:Loop"), "50.0 % to 75.0 %");
    app.drag(in_wave("handle:Loop start handle"), -beat, 0);
    app.wait_value(in_wave("marker:Loop"), "37.5 % to 75.0 %");
    app.keep_picture("waveform-handles");
    app.press("ctrl+z");
    app.wait_value(in_wave("marker:Loop"), "50.0 % to 75.0 %");
}

TEST_CASE("Transients are shown over the waveform, and added, dragged and deleted there",
          "[ui][AUD-51][AUD-53][UI-149]")
{
    AppWindow app;
    // Two seconds of a tone that is struck each half a second.
    write_struck(app.home() / "struck.wav");
    import_file(app, app.home() / "struck.wav", "Audio 1, 1");
    app.wait_value(in_clip("editor:Name"), "struck");
    const auto transient = [](int number) {
        return Path{"component:Clip", "Waveform", "transient:Transient " + std::to_string(number)};
    };
    app.wait_for(transient(4));
    app.keep_picture("clip-transients");
    app.wait_value(transient(3), "50.0 %");
    const Path from = in_clip("Tempo from");
    app.wait_value(from, "Tempo: as a loop");
    const Path sensitivity = in_clip("slider:Sensitivity");
    CHECK(app.value(sensitivity) == "50%");
    app.set(sensitivity, "0");
    app.wait_gone(transient(3));
    app.press("ctrl+z");
    app.wait_for(transient(4));

    const Part wave = app.part(waveform);
    const auto x = [&](double position) {
        return static_cast<int>(std::lround(position * wave.width));
    };
    const int top = app.part(transient(3)).y - wave.y + 4;
    app.drag_at(waveform, {x(0.5), top}, {x(0.6), top});
    app.wait_until(transient(3), "has moved", [](const Part& part) {
        return part.value.starts_with("60.") || part.value.starts_with("59.");
    });
    app.press("ctrl+z");
    app.wait_value(transient(3), "50.0 %");

    app.right_click_at(waveform, {x(0.6), 100});
    app.pick({"Add transient here"});
    app.wait_for(transient(5));
    app.right_click_at(waveform, {x(0.6), 100});
    app.pick({"Delete transient"});
    app.wait_gone(transient(5));
}

TEST_CASE("The tempo of a clip is found again, and its beats followed", "[ui][AUD-57][AUD-58]")
{
    AppWindow app;
    write_struck(app.home() / "struck.wav", 4); // fewer hits tell no beats
    import_file(app, app.home() / "struck.wav", "Audio 1, 1");
    const Path from = in_clip("Tempo from");
    app.wait_value(from, "Tempo: as a loop");
    app.click(in_clip("button:Halve the tempo"));
    app.wait_value(from, "Tempo: as set");
    app.click(in_clip("Fit to bars"));
    app.pick({"Find the tempo again"});
    app.wait_value(from, "Tempo: as a loop");
    app.wait_value(in_clip("editor:Source tempo"), "120.00");
    app.wait_gone(anchor(4));
    app.click(in_clip("Fit to bars"));
    app.pick({"Follow the beats", "An Anchor on every beat"});
    app.wait_for(anchor(4));
    app.press("ctrl+z");
    app.wait_gone(anchor(4));
    app.click(in_clip("Fit to bars"));
    app.pick({"Follow the beats", "An Anchor on every bar"});
    app.pick_from_menu({"Edit", "Undo Follow the Beats"});
}

TEST_CASE("Anchors are set on the transients, and the hits quantized, from the bar over the "
          "waveform", "[ui][AUD-59][AUD-60][UI-149][UI-156]")
{
    AppWindow app;
    write_struck(app.home() / "struck.wav");
    import_file(app, app.home() / "struck.wav", "Audio 1, 1");
    app.wait_for(anchor(2));
    // A place near a transient is at it, unless Alt is held.
    const Part wave = app.part(waveform);
    const int beside = wave.width / 2 + 5;
    const Path place = in_clip("Place chosen");
    app.click_at(waveform, {beside, 120});
    app.wait_value(place, "No Anchor at 1.3.1");
    app.click(in_clip("Anchors on all"));
    app.wait_for(anchor(5));
    app.press("ctrl+z");
    app.wait_gone(anchor(5));

    // One in between moves to the nearest sixteenth.
    app.right_click_at(waveform, {static_cast<int>(std::lround(0.58 * wave.width)), 100});
    app.pick({"Add transient here"});
    app.choose(in_clip("choice:Quantize to"), "1/8");
    app.enter(in_clip("editor:Quantize strength"), "100");
    app.wait_value(in_clip("editor:Quantize strength"), "100 %");
    app.click(in_clip("button:Quantize"));
    app.wait_for(anchor(6));
    app.keep_picture("clip-quantized");
    app.click_at(waveform, {static_cast<int>(std::lround(0.58 * wave.width)), 120});
    app.wait_until(place, "is on the step", [](const Part& part) {
        return part.value == "Anchor 4 of 6, at 1.3.3";
    });

    // And with its key.
    app.press("ctrl+z");
    app.wait_gone(anchor(6));
    app.press("ctrl+u");
    app.wait_for(anchor(6));
}

TEST_CASE("A clip is cut into slices, which the waveform shows, and how they play is set",
          "[ui][AUD-61][AUD-62][AUD-63][UI-149]")
{
    AppWindow app;
    write_struck(app.home() / "struck.wav");
    import_file(app, app.home() / "struck.wav", "Audio 1, 1");
    app.wait_for(anchor(2));
    const auto slice = [](int n) {
        Path path = waveform;
        path.push_back("slice:Slice " + std::to_string(n));
        return path;
    };
    CHECK_FALSE(app.shows(in_clip("editor:Slice length")));
    app.choose(in_clip("choice:Stretch mode"), "Slices");
    app.wait_for(slice(4));
    CHECK_FALSE(app.shows(slice(5)));
    app.keep_picture("clip-slices");
    app.choose(in_clip("choice:Cut at"), "1/8");
    app.wait_for(slice(8));
    app.enter(in_clip("editor:Slice length"), "60");
    app.wait_value(in_clip("editor:Slice length"), "60 %");
    const Path fill = in_clip("toggle:Fill");
    app.click(fill);
    wait_off(app, fill);
    // Another mode has none of it, and it is there again after.
    app.choose(in_clip("choice:Stretch mode"), "Tape");
    app.wait_gone(slice(1));
    CHECK_FALSE(app.shows(fill));
    app.choose(in_clip("choice:Stretch mode"), "Slices");
    app.wait_for(slice(8));
    app.wait_value(in_clip("editor:Slice length"), "60 %");
}

TEST_CASE("A groove moves the slices of a clip, and is taken from any audio clip",
          "[ui][GRV-2][GRV-6]")
{
    AppWindow app;
    write_struck(app.home() / "struck.wav");
    import_file(app, app.home() / "struck.wav", "Audio 1, 1");
    app.wait_for(anchor(2));
    const Path groove = in_clip("choice:Groove");
    CHECK_FALSE(app.shows(groove));
    app.click(in_clip("button:Groove from this..."));
    app.pick({"1/8"});
    app.wait_until("it says how it is called", [&] {
        return app.look().text({}).find("Saved as the groove \"struck 1-8\"") != std::string::npos;
    });

    app.choose(in_clip("choice:Stretch mode"), "Slices");
    app.wait_value(groove, "None");
    app.choose(groove, "struck 1-8");
    app.wait_value(groove, "struck 1-8");
    app.set(in_clip("slider:Groove timing"), "50");
    app.wait_value(in_clip("slider:Groove timing"), "50%");
    app.set(in_clip("slider:Quantize first"), "25");
    app.wait_value(in_clip("slider:Quantize first"), "25%");
    app.set(in_clip("slider:Groove random"), "10");
    app.wait_value(in_clip("slider:Groove random"), "10%");
    // There is less room beside it, and still all can be seen and worked.
    CHECK(app.part(in_clip("editor:Quantize strength")).width >= 46);
    app.click(in_clip("button:Groove from this..."));
    app.wait_for({"menu item:1/8"});
    app.press("escape");
    app.keep_picture("clip-slices-groove");
    app.click(in_clip("button:Write groove"));
    app.wait_value(groove, "None");
    app.press("ctrl+z");
    app.wait_value(groove, "struck 1-8");
}
