// SPDX-License-Identifier: AGPL-3.0-or-later

// Scenarios 24 and 25 of the new look (docs/spec/look/06-acceptance.md), worked on a
// 13-inch laptop's screen. A person goes through them too: these hold what that found right.

#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

namespace {

const std::string window = "Untitled - Evenflow";
const Path perform{"Transport", "button:Perform"};
const Path build{"Transport", "button:Build"};

// The window as large as such a screen.
void on_a_laptop(AppWindow& app)
{
    app.move_window(window, {0, 0});
    app.resize_window(window, {1440, 800});
    app.wait_until("the window has the laptop's size",
                   [&] { return app.part({"window:" + window}).height == 800; });
}

void go_to(AppWindow& app, const Path& layout)
{
    app.click({"Transport", layout.back()});
    wait_on(app, layout);
}

bool is_playing(const Part& part)
{
    return part.on;
}

bool is_silent(const Part& part)
{
    return part.value == "silent";
}

// Finds something with Ctrl+F and goes to it.
void find(AppWindow& app, const std::string& text, const std::string& found)
{
    const Path field{"Find", "editor:Name"};
    app.press("ctrl+f");
    app.wait_until(field, "has the keyboard", [](const Part& part) { return part.focused; });
    app.type(text);
    app.click({"Find", found});
    app.wait_gone(field);
}

} // namespace

TEST_CASE("Scenario 24: a set is played in Perform", "[ui][acceptance][scenario-24][serial]")
{
    AppWindow app{{.sound = true}};
    app.choose({"Transport", "choice:Launch quantization"}, "None");
    on_a_laptop(app);
    write_tone(app.home() / "low.wav", 2.0);
    write_tone(app.home() / "high.wav", 2.0);
    import_file(app, app.home() / "low.wav", "Audio 1, 1");
    import_file(app, app.home() / "high.wav", "Audio 1, 2");
    app.click({"Grid", "+ Track"});
    app.pick({"Add Audio Track"});
    app.wait_for({"Grid", "track:Audio 2"});
    import_file(app, app.home() / "low.wav", "Audio 2, 1");
    // The first clip goes on to the second by itself.
    app.click({"Grid", "slot:Audio 1, 1"});
    app.click({"component:Clip", "toggle:Next Action"});
    app.wait_value({"component:Clip", "Next Action A"}, "Next");

    // A reverb and a delay to play, with a control of each in Perform.
    app.click({"Grid", "track:Audio 2"});
    app.wait_value({"Chain", "Track"}, "Audio 2");
    for (const char* const effect : {"Reverb", "Delay"}) {
        app.click({"Chain", "+ Device"});
        app.pick({effect});
    }
    const std::string delay = "component:Effect 2 settings";
    app.wait_for({"Chain", delay, "slider:Feedback"});
    app.right_click({"Chain", delay, "slider:Feedback"});
    app.pick({"Show in Perform"});
    // An LFO sets the volume of the first track.
    app.click({"Grid", "track:Audio 1"});
    add_source(app, "LFO", "LFO 1");
    app.click({"component:Source", "button:Map LFO 1"});
    app.click({"Mixer", "Map Audio 1 volume"});
    const Path range{"component:Source", "Audio 1: Volume as a Range"};
    app.click(range);
    wait_on(app, range);

    go_to(app, perform);
    app.click({"Transport", "button:Lock"});
    wait_on(app, {"Transport", "button:Lock"});

    // Scenes, and what comes by itself.
    launch(app, {"Grid", "scene:1"});
    app.wait_until({"Grid", "slot:Audio 1, 1"}, "plays", is_playing);
    app.wait_until({"Grid", "slot:Audio 2, 1"}, "plays", is_playing);
    app.wait_until({"Grid", "slot:Audio 1, 2"}, "follows", is_playing);

    app.click({"Mixer", "Audio 1 mute"});
    wait_on(app, {"Mixer", "Audio 1 mute"});
    app.click({"Mixer", "Audio 1 mute"});
    wait_off(app, {"Mixer", "Audio 1 mute"});
    app.click({"Mixer", "Audio 1 solo"});
    wait_on(app, {"Mixer", "Audio 1 solo"});
    app.click({"Mixer", "Audio 1 solo"});
    wait_off(app, {"Mixer", "Audio 1 solo"});

    // Taken over, and given back.
    app.set({"Mixer", "slider:Audio 1 volume"}, "-12");
    app.wait_for({"Mixer", "Release L1"});
    app.click({"Mixer", "Release L1"});
    app.wait_gone({"Mixer", "Release L1"});

    // The chosen control, turned up until the delay never ends, and the reverb frozen.
    app.click({"Grid", "track:Audio 2"});
    app.set({"Perform", "slider:Feedback"}, "110");
    app.click({"Lower area", "button:Show the Devices"});
    app.click({"Perform", "button:Reverb Freeze"});
    wait_on(app, {"Perform", "button:Reverb Freeze"});
    app.click({"Grid", "Stop Audio 2"});
    app.wait_until({"Grid", "slot:Audio 2, 1"}, "has stopped",
                   [](const Part& part) { return !part.on; });
    app.wait_for({"Still sounding"});
    const auto rows = [&app] {
        return app.look().find({"Still sounding", "still sounding:Audio 2"}).size();
    };
    app.wait_until("both are listed", [&] { return rows() == 2; });

    // Nothing has been changed by accident: a stray Delete does nothing.
    app.click({"Grid", "slot:Audio 1, 1"});
    app.press("delete");
    app.wait_until({"Status bar", "Message"}, "says that Lock is on", [](const Part& part) {
        return part.value.find("Lock is on") != std::string::npos;
    });
    CHECK(app.value({"Grid", "slot:Audio 1, 1"}).starts_with("low"));

    app.click({"Grid", "track:Audio 2"});
    const auto clear = [&app](const std::string& device) {
        std::string button;
        app.wait_until(device + " can be cleared", [&] {
            for (const Part& part : app.look().find({"Still sounding", "button:"})) {
                if (part.name.find(device) != std::string::npos) {
                    button = part.name;
                }
            }
            return !button.empty();
        });
        app.click({"Still sounding", "button:" + button});
    };
    clear("Reverb");
    wait_off(app, {"Perform", "button:Reverb Freeze"});
    // The other moves up as its row goes, perhaps away from under the mouse.
    app.wait_until("one is left", [&] { return rows() == 1; });
    clear("Delay");
    app.wait_until({"Mixer", "Audio 2 level", "meter:Peak"}, "is silent", is_silent);
}

TEST_CASE("Scenario 25: a track is built in Build, and everything in it found again",
          "[ui][acceptance][scenario-25][serial]")
{
    AppWindow app{{.sound = true, .test_plugins = true}};
    on_a_laptop(app);
    CHECK(app.part(build).on);
    write_tone(app.home() / "kick.wav", 2.0);
    import_file(app, app.home() / "kick.wav", "Audio 1, 1");

    // A second track, with a compressor that listens to the first.
    app.click({"Grid", "+ Track"});
    app.pick({"Add Audio Track"});
    app.wait_for({"Grid", "track:Audio 2"});
    write_tone(app.home() / "bass.wav", 2.0);
    import_file(app, app.home() / "bass.wav", "Audio 2, 1");
    app.click({"Grid", "track:Audio 2"});
    app.wait_value({"Chain", "Track"}, "Audio 2");
    app.click({"Chain", "+ Device"});
    app.pick({"Compressor"});
    const std::string sidechain = "component:Effect 1 sidechain";
    app.click({"Chain", sidechain, "Open Sidechain"});
    app.click({"Chain", sidechain, "Source"});
    app.pick({"Audio 1"});
    app.wait_value({"Chain", sidechain, "Source"}, "Audio 1");

    // A third with notes, for a Stack of an Instrument.
    add_midi_track(app);
    app.click({"Grid", "slot:MIDI 1, 1"});
    app.wait_value({"Grid", "slot:MIDI 1, 1"}, "MIDI clip");
    app.click({"Grid", "track:MIDI 1"});
    show_chain(app);
    app.click({"Chain", "+ Device"});
    app.pick({"Instrument Stack"});
    app.wait_value({"Chain", "component:Path", "Caption"}, "MIDI 1 > Instrument Stack > Layer 1");

    // One Modulator is mapped with Map, the other with a cable.
    app.click({"Grid", "track:Audio 2"});
    add_source(app, "LFO", "LFO 1");
    app.click({"component:Source", "button:Map LFO 1"});
    app.click({"Mixer", "Map Audio 2 volume"});
    app.wait_for({"component:Source", "Destination 1"});
    app.click({"Grid", "track:Audio 1"});
    add_source(app, "Follower", "Follower 1");
    app.click({"Transport", "Patch view"});
    app.wait_for({"jack:F1 Follower 1"});
    app.drag_to({"jack:F1 Follower 1"}, {"Patch view", "jack:Audio 2: Mute"});
    app.wait_value({"Patch view", "jack:Audio 2: Mute"}, "F1");
    app.click({"Transport", "Patch view"});
    app.wait_gone({"jack:F1 Follower 1"});

    // Each is found from somewhere else.
    const auto is_selected = [](const Part& part) { return part.selected; };
    find(app, "midi 1", "MIDI 1, MIDI Track");
    app.wait_until({"Grid", "track:MIDI 1"}, "is selected", is_selected);
    find(app, "kick", "kick, Clip, Audio 1, Scene 1");
    app.wait_until({"Grid", "slot:Audio 1, 1"}, "is selected", is_selected);
    find(app, "compressor", "Compressor, Device, Audio 2");
    app.wait_value({"Chain", "Track"}, "Audio 2");
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Compressor");
    find(app, "instrument stack", "Instrument Stack, Stack, MIDI 1");
    app.wait_value({"Chain", "Track"}, "MIDI 1");
    find(app, "L1", "LFO 1, Source L1, Audio 2");
    app.wait_value({"Source name"}, "LFO 1");
    find(app, "follow", "Follower 1, Source F1, Audio 1");
    app.wait_value({"Source name"}, "Follower 1");

    // And it sounds.
    launch(app, {"Grid", "scene:1"});
    app.wait_until({"Mixer", "Audio 1 level", "meter:Peak"}, "shows the kick",
                   [](const Part& part) { return !is_silent(part); });
}
