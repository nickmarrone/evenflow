// SPDX-License-Identifier: AGPL-3.0-or-later

// The Transport's bar (TR-1 to TR-10, PERF-1).

#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

using namespace evenflow::test::ui;

namespace {

const Path position{"Transport", "Position"};
const Path play{"Transport", "button:Play"};
const Path stop{"Transport", "button:Stop"};
const Path tempo{"Transport", "slider:Tempo"};
const Path beats{"Transport", "slider:Beats in a bar"};
const Path beat_length{"Transport", "choice:Beat length"};
const Path quantization{"Transport", "choice:Launch quantization"};

const std::string start = "1.1.1";

} // namespace

TEST_CASE("Play and Stop move the position", "[ui][TR-1][TR-2][serial]")
{
    AppWindow app{{.sound = true}};
    CHECK(app.value(position) == start);
    app.click(stop);
    app.click(play);
    wait_on(app, play);
    app.wait_until(position, "moves past a beat",
                   [](const Part& part) { return part.value.substr(0, 4) != "1.1."; });
    app.click(stop);
    wait_off(app, play);
    const std::string halted = app.value(position);
    CHECK(halted != start);
    // Stop again goes back to the start.
    app.click(stop);
    app.wait_value(position, start);
}

TEST_CASE("Stop all sound stops everything and switches Freeze off", "[ui][TR-14][serial]")
{
    AppWindow app{{.sound = true}};
    const Path clip{"Grid", "slot:MIDI 1, 1"};
    const Path freeze{"Chain", "component:Effect 1 settings", "toggle:Freeze"};
    app.click({"Grid", "+ Track"});
    app.pick({"Add MIDI Track"});
    app.choose(quantization, "None");
    app.click(clip);
    app.wait_value(clip, "MIDI clip");
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    app.wait_for(freeze);
    const auto start_all = [&] {
        app.click(freeze);
        wait_on(app, freeze);
        app.click_at(clip, {10, 15});
        app.wait_until(clip, "plays", [](const Part& part) { return part.on; });
        wait_on(app, play);
    };
    const auto all_has_stopped = [&] {
        wait_off(app, play);
        app.wait_until(clip, "has stopped", [](const Part& part) { return !part.on; });
        // Launching the clip selected it, too.
        app.click({"Grid", "track:Audio 1"});
        app.wait_for(freeze);
        wait_off(app, freeze);
    };
    start_all();
    app.click({"Transport", "button:Stop all sound"});
    all_has_stopped();
    // One undo brings Freeze back, and nothing else.
    app.press("ctrl+z");
    wait_on(app, freeze);
    CHECK_FALSE(app.part(play).on);
    app.press("ctrl+shift+z");
    wait_off(app, freeze);

    start_all();
    app.press("ctrl+shift+space");
    all_has_stopped();
}

TEST_CASE("The tempo is typed, stepped and dragged", "[ui][TR-4]")
{
    AppWindow app;
    app.set(tempo, "133.33");
    app.wait_value(tempo, "133.33 BPM");
    app.scroll(tempo, 1);
    app.wait_value(tempo, "134.33 BPM");
    app.scroll(tempo, -2);
    app.wait_value(tempo, "132.33 BPM");
    app.scroll(tempo, 1, "shift");
    app.wait_value(tempo, "132.43 BPM");

    // Held to its range; what is no number changes nothing.
    app.set(tempo, "5");
    app.wait_value(tempo, "20.00 BPM");
    app.set(tempo, "5000");
    app.wait_value(tempo, "999.00 BPM");
    app.set(tempo, "fast");
    app.wait_value(tempo, "999.00 BPM");

    // A drag is one step of the history.
    app.set(tempo, "100");
    app.wait_value(tempo, "100.00 BPM");
    app.drag(tempo, 0, -20);
    app.wait_until(tempo, "went up", [](const Part& part) { return part.value != "100.00 BPM"; });
    app.press("ctrl+z");
    app.wait_value(tempo, "100.00 BPM");
}

TEST_CASE("The time signature is chosen, and counts the bars", "[ui][TR-5]")
{
    AppWindow app;
    app.set(beats, "7");
    app.wait_value(beats, "7");
    app.choose(beat_length, "8");
    app.wait_value(beat_length, "8");
    app.scroll(beats, -1);
    app.wait_value(beats, "6");
    app.press("ctrl+z");
    app.wait_value(beats, "7");
    app.press("ctrl+z");
    app.wait_value(beat_length, "4");
    app.press("ctrl+z");
    app.wait_value(beats, "4");
    for (const char* length : {"1", "2", "4", "8", "16"}) {
        app.choose(beat_length, length);
        app.wait_value(beat_length, length);
    }
}

TEST_CASE("The metronome has a switch and a volume", "[ui][TR-7]")
{
    AppWindow app;
    const Path metronome{"Transport", "button:Metronome"};
    const Path volume{"Transport", "slider:Metronome volume"};
    CHECK_FALSE(app.part(metronome).on);
    app.click(metronome);
    wait_on(app, metronome);
    CHECK(app.value(metronome) == "On"); // not by its colour alone
    app.click(metronome);
    wait_off(app, metronome);
    app.set(volume, "25");
    app.wait_value(volume, "25%");
    app.drag_at(volume, {10, 12}, {60, 12});
    app.wait_value(volume, "50%");
}

TEST_CASE("The global launch quantization is chosen, and undone", "[ui][TR-10][PRJ-30]")
{
    AppWindow app;
    CHECK(app.value(quantization) == "1 bar");
    for (const char* choice : {"None", "8 bars", "1/4", "1/32 triplet"}) {
        app.choose(quantization, choice);
        app.wait_value(quantization, choice);
    }
    app.press("ctrl+z");
    app.wait_value(quantization, "1/4");
    app.press("ctrl+shift+z");
    app.wait_value(quantization, "1/32 triplet");
}

TEST_CASE("Nothing in the transport bar covers anything else, at any width", "[ui][UI-56][UI-145]")
{
    AppWindow app;
    const std::string cables = "button:Cables of the selected module";
    const std::vector<std::string> in_order{
        "button:Record", "button:Record settings", "button:Play", "button:Stop",
        "button:Stop all sound", "Position", "slider:Tempo", "Beats in a bar", "Beat length",
        "Launch quantization", "button:Metronome", "button:Next Actions", cables, "button:Perform",
        "button:Build"};
    const auto apart = [&] {
        int right = 0;
        for (const std::string& name : in_order) {
            if (name == cables && !app.shows({"Transport", name})) {
                continue; // in Patch view only
            }
            const Part part = app.part({"Transport", name});
            INFO(name);
            CHECK(part.x >= right);
            right = part.x + part.width;
        }
    };
    for (const int width : {1280, 1440, 1700}) {
        CAPTURE(width);
        app.resize_window("Untitled - Evenflow", {width, 800});
        app.wait_until({"Transport"}, "is as wide",
                       [width](const Part& part) { return part.width == width; });
        apart();
        app.click({"Transport", "button:Patch view"});
        app.wait_for({"Transport", "slider:Cable opacity"});
        apart();
        app.save_picture(std::filesystem::path(EVENFLOW_UI_FAILURES).parent_path() / "ui-pictures"
                         / ("bar-" + std::to_string(width) + ".png"));
        app.click({"Transport", "button:Patch view"});
        app.wait_gone({"Transport", "slider:Cable opacity"});
    }
}
