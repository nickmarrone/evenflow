// SPDX-License-Identifier: AGPL-3.0-or-later

// The tuner's window (UI-151), with an oscillator beside the app that is out of tune.

#include "app_window.hpp"
#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <string>

namespace evenflow::test::ui {

namespace {

Path in_tuner(const std::string& part)
{
    return {"window:Tune voices", part};
}

const Path tune{"Chain", "component:Instrument", "Tune voices"};

void start_with_voice(AppWindow& app)
{
    add_midi_track(app);
    widen(app);
    choose_instrument(app, pitch_and_gate);
    app.click({"Chain", "component:Voice 1", "Pitch output"});
    app.pick({"CV 1"});
    app.wait_value({"Chain", "component:Voice 1", "Pitch output"}, "CV 1");
}

} // namespace

TEST_CASE("A voice is tuned with the space bar alone", "[ui][TUN-1][TUN-2][TUN-7][UI-151][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_cv_outputs}};
    app.start_beside(EVENFLOW_TEST_OSCILLATOR, {"Evenflow:CV 1", "Evenflow:In 1"});
    start_with_voice(app);
    app.click(tune);
    app.wait_value(in_tuner("label:Now"), "Voice 1 is at 0 V");
    CHECK(app.value(in_tuner("label:About the tuning")).find("It should be C") == 0);
    // 12 cents too high, after a moment.
    app.wait_value(in_tuner("label:Tuning"), "+12");
    app.wait_value(in_tuner("label:What it is"), "cents too high");
    CHECK(app.value(in_tuner("label:Heard")).find("C") == 0);
    app.enter(in_tuner("editor:Lowest note"), "C1");
    app.enter(in_tuner("editor:Highest note"), "C4");
    app.wait_value(in_tuner("label:Tuning"), "+12");
    app.wait_until(in_tuner("button:Go on"), "can be pressed",
                   [](const Part& part) { return part.enabled; });
    app.keep_picture("tuner-by-hand");

    app.press("space");
    app.wait_value(in_tuner("label:Voice measured"), "Voice 1 of 1");
    app.wait_until(in_tuner("label:Note measured"), "is well on its way", [](const Part& part) {
        return part.value.find("Note 8 of 13") == 0;
    });
    app.keep_picture("tuner-measures");
    app.wait_for(in_tuner("button:Keep"));
    app.wait_value(in_tuner("label:What it is"), "cents is the largest error left");
    CHECK(std::stod(app.value(in_tuner("label:Tuning"))) <= 2.0);
    CHECK(app.value(in_tuner("editor:Table name")) == "Oscillator");
    app.keep_picture("tuner-done");

    app.press("space");
    app.wait_gone({"window:Tune voices"});
    app.wait_value({"Chain", "component:Voice 1", "Pitch table"}, "Oscillator");
    // One step, which leaves the table with the output.
    app.click({"Grid", "track:MIDI 1"});
    app.press("ctrl+z");
    app.wait_value({"Chain", "component:Voice 1", "Pitch table"}, "None");
    app.press("ctrl+shift+z");
    app.wait_value({"Chain", "component:Voice 1", "Pitch table"}, "Oscillator");
}

TEST_CASE("A pitch table is checked, and the tuner says when it hears nothing",
          "[ui][TUN-5][TUN-11][UI-151][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_cv_outputs}};
    start_with_voice(app);
    app.click(tune);
    app.wait_value(in_tuner("label:What it is"), "Nothing is heard");
    CHECK_FALSE(app.part(in_tuner("button:Go on")).enabled);
    CHECK_FALSE(app.shows(in_tuner("button:Check")));
    app.press("escape"); // the keys are for it from the start
    app.wait_gone({"window:Tune voices"});
    app.click(tune);
    app.wait_value(in_tuner("label:What it is"), "Nothing is heard");
    app.press("space"); // does nothing yet
    app.start_beside(EVENFLOW_TEST_OSCILLATOR, {"Evenflow:CV 1", "Evenflow:In 1"});
    app.wait_value(in_tuner("label:What it is"), "cents too high");
    // Another input has nothing on it.
    app.choose(in_tuner("choice:Heard on"), "In 2");
    app.wait_value(in_tuner("label:What it is"), "Nothing is heard");
    app.choose(in_tuner("choice:Heard on"), "In 1");
    app.wait_value(in_tuner("label:What it is"), "cents too high");
    app.choose(in_tuner("choice:Notes measured"), "Every 3 semitones");
    app.choose(in_tuner("choice:Notes measured"), "Every semitone");
    app.enter(in_tuner("editor:Lowest note"), "C2");
    app.enter(in_tuner("editor:Highest note"), "E2");
    // Without a voice there is nothing to tune.
    app.click(in_tuner("button:Voice 1"));
    app.wait_value(in_tuner("label:Now"), "It cannot begin");
    app.wait_until(in_tuner("label:What to do"), "says why", says_something);
    app.keep_picture("tuner-trouble");
    app.click(in_tuner("button:Voice 1"));
    app.wait_value(in_tuner("label:Now"), "Voice 1 is at 0 V");
    app.wait_until(in_tuner("button:Go on"), "can be pressed",
                   [](const Part& part) { return part.enabled; });
    app.click(in_tuner("button:Go on"));
    app.click(in_tuner("button:Stop")); // and it is back by hand
    app.wait_until(in_tuner("button:Go on"), "can be pressed",
                   [](const Part& part) { return part.enabled; });
    app.press("return");
    app.wait_for(in_tuner("button:Keep"));
    app.enter(in_tuner("editor:Table name"), "Oscillator left");
    app.click(in_tuner("button:Keep"));
    app.wait_gone({"window:Tune voices"});
    app.wait_value({"Chain", "component:Voice 1", "Pitch table"}, "Oscillator left");

    app.click(tune);
    app.click(in_tuner("button:Check"));
    app.wait_value(in_tuner("label:About the tuning"), "Voice 1 is in tune.");
    app.wait_for(in_tuner("button:Close"));
    app.press("space");
    app.wait_gone({"window:Tune voices"});
    app.click(tune);
    app.wait_for(in_tuner("button:Cancel"));
    app.press("escape");
    app.wait_gone({"window:Tune voices"});
}

} // namespace evenflow::test::ui
