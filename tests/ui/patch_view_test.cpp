// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Patch view (UI-94 to UI-97): the jacks and the cables, worked with the mouse.

#include "material.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

namespace {

const std::string lfo = "jack:L1 LFO 1";
const std::string volume = "jack:Audio 1: Volume";
const std::string mute = "jack:Audio 1: Mute";
const std::string feedback = "jack:Audio 1: Feedback (Delay)";

// An audio track with a delay and an LFO, in Patch view, with its chain shown.
void set_up(AppWindow& app)
{
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    app.wait_for({"Chain", "component:Effect 1 settings"});
    add_source(app, "LFO", "LFO 1");
    show_chain(app);
    CHECK_FALSE(app.shows({lfo}));
    app.click({"Transport", "Patch view"});
    app.wait_for({lfo});
    app.wait_for({feedback});
}

} // namespace

TEST_CASE("A cable is dragged from jack to jack, and its plug moved and pulled out",
          "[ui][UI-94][UI-96]")
{
    AppWindow app;
    set_up(app);
    CHECK(app.value({volume}).empty());

    // What it can go to has a ring; what is let go on nothing maps nothing.
    app.drag_to({lfo}, {volume}, {}, [&] {
        app.wait_until("the jacks to have rings", [&] { return app.part({volume}).selected; });
        CHECK(app.part({feedback}).selected);
        app.press("escape");
        app.wait_until("the rings to go", [&] { return !app.part({volume}).selected; });
    });
    CHECK(app.value({volume}).empty());

    app.drag_to({lfo}, {volume});
    app.wait_value({volume}, "L1");
    app.wait_for({"cable:L1 to Audio 1: Volume"});

    // The other way round, too.
    app.drag_to({feedback}, {lfo});
    app.wait_value({feedback}, "L1");

    // Its plug goes to another jack, with one step to undo.
    app.drag_to({volume}, {mute});
    app.wait_value({mute}, "L1");
    app.wait_value({volume}, "");
    app.press("ctrl+z");
    app.wait_value({volume}, "L1");
    app.wait_value({mute}, "");

    // Off its jack, it is gone.
    app.drag({volume}, 300, -200);
    app.wait_value({volume}, "");
    app.wait_gone({"cable:L1 to Audio 1: Volume"});
    app.press("ctrl+z");
    app.wait_value({volume}, "L1");
}

TEST_CASE("A plug for several mappings asks which one is pulled out", "[ui][UI-96]")
{
    AppWindow app;
    set_up(app);
    add_source(app, "LFO", "LFO 2");
    show_chain(app);
    app.wait_for({"jack:L2 LFO 2"});
    app.drag_to({lfo}, {volume});
    app.wait_value({volume}, "L1");
    app.drag_to({"jack:L2 LFO 2"}, {volume});
    app.wait_value({volume}, "L1 +1");
    app.drag({volume}, 300, -200);
    app.wait_until("the menu asks", [&app] {
        return app.look().text().find("Which one?") != std::string::npos;
    });
    app.pick({"L1  Audio 1: LFO 1"});
    app.wait_value({volume}, "L2");

    // A click on it lists what moves the control, as its tag does otherwise.
    app.click({volume});
    app.pick({"L2  Audio 1: LFO 2 (Offset)"});
    app.wait_value({"component:CV", "LFO name"}, "LFO 2");
}

TEST_CASE("Patch view shows the cables of one Source or of all", "[ui][UI-94]")
{
    AppWindow app;
    set_up(app);
    add_source(app, "LFO", "LFO 2");
    show_chain(app);
    app.wait_for({"jack:L2 LFO 2"});
    app.drag_to({lfo}, {volume});
    app.wait_value({volume}, "L1");
    app.drag_to({"jack:L2 LFO 2"}, {mute});
    app.wait_value({mute}, "L2");

    // The second is selected; the plugs of both are there.
    const Path first{"cable:L1 to Audio 1: Volume"};
    const Path second{"cable:L2 to Audio 1: Mute"};
    app.wait_for(second);
    CHECK_FALSE(app.shows(first));
    app.wait_value({"Transport", "Cables of the selected module"}, "L2");
    app.click({"Transport", "Cables of all CV"});
    app.wait_for(first);
    app.wait_value(second, "strong");
    CHECK(app.value(first).empty());
    app.click({lfo}); // selects it
    app.wait_value(first, "strong");
    app.click({"Transport", "Cables of the selected module"});
    app.wait_gone(second);
    app.wait_for(first);

    app.set({"Transport", "Cable opacity"}, "35");
    app.wait_value({"Transport", "Cable opacity"}, "35%");

    // The menu turns it off and on; the controls of the cables go with it.
    app.pick_from_menu({"View", "Patch View"});
    app.wait_gone({lfo});
    app.wait_gone({"Transport", "Cable opacity"});
    app.pick_from_menu({"View", "Patch View"});
    app.wait_value({"Transport", "Cable opacity"}, "35%");
    app.wait_for(first);
}

TEST_CASE("A cable to what is out of sight ends in a label that leads there", "[ui][UI-95][UI-97]")
{
    AppWindow app;
    set_up(app);
    app.drag_to({lfo}, {feedback});
    app.wait_value({feedback}, "L1");
    CHECK_FALSE(app.shows({"away:Audio 1: Feedback (Delay)"}));
    show_source(app);
    app.wait_for({"away:Audio 1: Feedback (Delay)"});
    app.wait_for({"cable:L1 to Audio 1: Feedback (Delay)"});
    app.wait_gone({feedback});
    app.click({"away:Audio 1: Feedback (Delay)"});
    app.wait_value({feedback}, "L1");
    app.wait_gone({"away:Audio 1: Feedback (Delay)"});
}

TEST_CASE("Cables to more than there is room for share a label, which lists them", "[ui][UI-97]")
{
    AppWindow app;
    set_up(app);
    for (const char* const setting :
         {"Feedback", "Mix", "Offset", "Low Cut Freq", "High Cut Freq"}) {
        CAPTURE(setting);
        const Path jack{"jack:Audio 1: " + std::string(setting) + " (Delay)"};
        app.drag_to({lfo}, jack);
        app.wait_value(jack, "L1");
    }
    show_source(app);
    app.wait_for({"away:Audio 1: Feedback (Delay)"});
    CHECK_FALSE(app.shows({"away:Audio 1: High Cut Freq (Delay)"}));
    const Path more{"away:4 more"};
    app.click(app.shows(more) ? more : Path{"away:3 more"});
    app.pick({"Audio 1: High Cut Freq (Delay)"});
    app.wait_value({"jack:Audio 1: High Cut Freq (Delay)"}, "L1");
}

TEST_CASE("Cables reach the heads of rows and lanes in the Timeline", "[ui][UI-133]")
{
    AppWindow app({.prepare = [](const AppWindow& starts) {
        write_song(starts.home() / "Song");
    }});
    open_song(app);
    app.press("ctrl+t");
    app.right_click({"Mixer", "slider:Main volume"});
    app.pick({"Show Automation"}); // which goes to the Timeline
    app.wait_for({"Timeline", "lane:Volume, Main"});
    app.click({"Timeline", "track:Bass"});
    add_source(app, "LFO", "LFO 1");
    add_source(app, "Clip Modulation", "Clip Modulation 1");
    app.click({"Transport", "Patch view"});
    app.wait_for({"jack:L1 LFO 1"});
    app.drag_to({"jack:L1 LFO 1"}, {"jack:Bass: Volume"});
    app.wait_value({"jack:Bass: Volume"}, "L1");
    app.drag_to({"jack:C1 Clip Modulation 1"}, {"jack:Bass: Mute"});
    app.wait_value({"jack:Bass: Mute"}, "C1");
    app.wait_for({"cable:C1 to Bass: Mute"});
}

TEST_CASE("Patch view has jacks at the settings of Hardware Devices", "[ui][UI-155]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Hardware Effect"});
    app.wait_for({"Chain", "component:Effect 1"});
    app.click({"Transport", "Patch view"});
    for (const char* const setting : {"Send", "Return", "Mix"}) {
        app.wait_for({"jack:Audio 1: " + std::string(setting) + " (Hardware Effect)"});
    }
}

TEST_CASE("Patch view has jacks at the settings of MIDI effects and the new effects",
          "[ui][UI-169][TEST-30]")
{
    AppWindow app;
    add_midi_track(app, "Keys");
    app.click({"Grid", "track:Keys"});
    app.click({"Chain", "+ Device"});
    app.pick({"MIDI effects", "Arpeggiator"});
    app.wait_for({"Chain", "component:MIDI effect 1"});
    app.click({"Transport", "Patch view"});
    app.wait_for({"jack:Keys: Gate (Arpeggiator)"});

    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Gate"});
    app.wait_for({"jack:Audio 1: Threshold (Gate)"});
}
