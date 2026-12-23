// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Perform and Build, the two layouts of the window (UI-51, UI-52, UI-100 to UI-102).

#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

TEST_CASE("Perform enlarges the Grid, and is there again after a restart",
          "[ui][UI-51][UI-52][UI-100]")
{
    AppWindow app;
    const Path slot{"Grid", "slot:Audio 1, 1"};
    const Path perform{"Transport", "button:Perform"};
    const Path build{"Transport", "button:Build"};
    CHECK(app.part(build).on); // the first time
    const int small = app.part(slot).height;
    app.click({"Mixer", "Show all rows"});
    CHECK(app.shows({"Mixer", "Audio 1 pan"}));

    app.click(perform);
    wait_on(app, perform);
    CHECK_FALSE(app.part(build).on);
    CHECK(app.part(slot).height >= small + 16);
    // The strips have level, Mute and Solo, under their columns.
    CHECK_FALSE(app.shows({"Mixer", "Audio 1 pan"}));
    CHECK(app.shows({"Mixer", "slider:Audio 1 volume"}));
    CHECK(app.shows({"Mixer", "button:Audio 1 solo"}));
    const Part head = app.part({"Grid", "track:Audio 1"});
    const Part mute = app.part({"Mixer", "button:Audio 1 mute"});
    CHECK(mute.x >= head.x);
    CHECK(mute.x < head.x + head.width);
    CHECK(app.shows({"Grid", "button:Stop all clips"}));
    CHECK(app.shows({"Grid", "button:Cancel waiting"}));

    app.press("ctrl+q");
    app.restart_after_quit();
    wait_on(app, perform);
    app.pick_from_menu({"View", "Build"});
    wait_on(app, build);
    CHECK(app.part(slot).height == small);
    CHECK(app.shows({"Mixer", "Audio 1 pan"})); // as it was left
    app.pick_from_menu({"View", "Perform"});
    wait_on(app, perform);
}

TEST_CASE("Changing the layout leaves what plays, waits and is selected, and Lock",
          "[ui][UI-52][UI-101][UI-111][acceptance][scenario-27]")
{
    AppWindow app{{.sound = true}};
    add_midi_track(app);
    for (const char* const scene : {"1", "2"}) {
        app.right_click({"Grid", std::string("slot:MIDI 1, ") + scene});
        app.pick({"New MIDI clip"});
        app.wait_until({"Grid", std::string("slot:MIDI 1, ") + scene}, "has a clip",
                       [](const Part& part) { return !part.value.empty(); });
    }
    // The second clip has to wait until the end of the test, however slow the computer is.
    app.set({"Transport", "slider:Tempo"}, "20");
    app.choose({"Transport", "choice:Launch quantization"}, "8 bars");
    launch(app, {"Grid", "slot:MIDI 1, 1"});
    wait_on(app, {"Grid", "slot:MIDI 1, 1"});
    launch(app, {"Grid", "slot:MIDI 1, 2"});
    const auto waits = [](const Part& part) { return part.pending; };
    app.wait_until({"Grid", "slot:MIDI 1, 2"}, "waits", waits);
    // A control held by hand.
    add_source(app, "LFO", "LFO 1");
    app.click({"component:Source", "button:Map LFO 1"});
    app.click({"Mixer", "Map MIDI 1 volume"});
    const std::string mapped = "MIDI 1: Volume as a Range";
    show_source(app);
    const Path range{"component:Source", mapped};
    app.wait_for(range);
    app.click(range);
    wait_on(app, range);
    app.set({"Mixer", "slider:MIDI 1 volume"}, "-12");
    app.wait_for({"Mixer", "Release L1"});

    app.click({"Transport", "button:Lock"});
    wait_on(app, {"Transport", "button:Lock"});
    const bool selected = app.part({"Grid", "slot:MIDI 1, 2"}).selected;

    for (const char* const layout : {"button:Perform", "button:Build", "button:Perform"}) {
        CAPTURE(layout);
        app.click({"Transport", layout});
        wait_on(app, {"Transport", layout});
        CHECK(app.part({"Grid", "slot:MIDI 1, 1"}).on);
        CHECK(app.part({"Grid", "slot:MIDI 1, 2"}).pending);
        CHECK(app.part({"Grid", "slot:MIDI 1, 2"}).selected == selected);
        CHECK(app.part({"Transport", "button:Lock"}).on);
        CHECK(app.part({"Transport", "button:Play"}).on);
        CHECK(app.shows({"Mixer", "Release L1"}));
        CHECK(app.value({"Mixer", "slider:MIDI 1 volume"}) == "-12.0 dB");
    }
    CHECK(app.shows({"Grid", "next change:MIDI 1: MIDI clip"}));
}

TEST_CASE("Perform shows where each CV output is within its span", "[ui][UI-102]")
{
    AppWindow app{{.sound = true, .prepare = offer_cv_outputs}};
    app.click({"Grid", "track:Audio 1"});
    widen(app);
    // Two devices on one output add up.
    for (const char* const device : {"CV level 1", "CV level 2"}) {
        const std::string card = std::string("component:") + device;
        app.click({"Chain", "+ Device"});
        app.pick({"CV level"});
        app.wait_for({"Chain", card, "Output"});
        app.click({"Chain", card, "Output"});
        app.pick({"CV 3"});
        app.wait_value({"Chain", card, "Output"}, "CV 3");
    }
    app.click({"Transport", "button:Perform"});
    wait_on(app, {"Transport", "button:Perform"});
    const Path volts{"Left panel", "CV 3 CV 3"};
    const Path place{"Left panel", "CV 3 place"};
    app.wait_value(volts, "0.00 V");
    app.wait_value(place, "0% of the span");
    app.set({"Chain", "component:CV level 1", "slider:Level"}, "-5");
    app.wait_value(volts, "-5.00 V");
    app.wait_value(place, "-50% of the span");
    app.set({"Chain", "component:CV level 1", "slider:Level"}, "8");
    app.set({"Chain", "component:CV level 2", "slider:Level"}, "8");
    app.wait_value(volts, "10.00 V, clipping");
    app.wait_value(place, "100% of the span");
}
