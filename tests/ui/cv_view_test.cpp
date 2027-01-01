// SPDX-License-Identifier: AGPL-3.0-or-later

// The CV tab: modules as strips in rows, and the cables between their jacks (TOOL-32, TOOL-33,
// TOOL-41, TOOL-68 to TOOL-70), and those that are drawn on (TOOL-35).

#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace evenflow::test::ui;

namespace {

Path jack(const std::string& name)
{
    return {"component:CV modules", "button:" + name};
}

void add_module(AppWindow& app, const std::string& kind, const std::string& name)
{
    show_modules(app);
    app.click({"+ CV module"});
    app.pick({kind});
    app.wait_for({"component:CV modules", name});
}

// The tag in the plug of a jack; empty while nothing is patched there.
void wait_plug(AppWindow& app, const std::string& name, const std::string& tag)
{
    app.wait_until(jack(name), "has the plug " + tag,
                   [&tag](const Part& part) {
                       // A button without a text reads as its name.
                       return part.value == tag || (tag.empty() && part.value == part.name);
                   });
}

} // namespace

TEST_CASE("Random notes are patched with cables, from Noise to the track",
          "[ui][TOOL-32][TOOL-33][TOOL-41][TOOL-48]")
{
    AppWindow app;
    add_midi_track(app);
    add_module(app, "Noise", "NOI 1");
    add_module(app, "Hold", "HLD 1");
    add_module(app, "Quantizer", "QNT 1");
    // Folded they have all their jacks, so three find room beside each other.
    for (const std::string name : {"NOI 1", "HLD 1", "QNT 1"}) {
        app.click({"button:Fold " + name});
        app.wait_for({"button:Open " + name});
    }
    // A line beside the pointer says what letting go does.
    app.drag_to(jack("NOI 1 Out"), jack("HLD 1 Input"), {}, [&app] {
        app.wait_until({"hint:Cable"}, "says where it goes", [](const Part& part) {
            return part.value.starts_with("Patches ") && part.value.ends_with(" to Input");
        });
    });
    wait_plug(app, "HLD 1 Input", "Z1");
    app.drag_to(jack("HLD 1 Out"), jack("QNT 1 Input"));
    app.drag_to(jack("MIDI 1: Notes"), jack("HLD 1 Gate"));
    app.drag_to(jack("QNT 1 Out"), jack("MIDI 1: Notes in"));
    wait_plug(app, "MIDI 1: Notes in", "U1");
    app.keep_picture("cv-random-notes-folded");

    // One output goes to several inputs, and an input takes several.
    app.drag_to(jack("NOI 1 Out"), jack("QNT 1 Input"));
    wait_plug(app, "QNT 1 Input", "2");
    // Pulled off it is gone, and undo brings it back.
    app.drag(jack("MIDI 1: Notes in"), -300, 60);
    wait_plug(app, "MIDI 1: Notes in", "");
    // Now notes can go in without going round. Where both ends can do both, the user says whether it carries notes or CV.
    app.drag_to(jack("MIDI 1: Notes"), jack("QNT 1 Input"));
    wait_plug(app, "QNT 1 Input", "3");
    app.click(jack("QNT 1 Input"));
    app.pick({"From MIDI 1: Notes", "Carry CV"});
    app.click(jack("QNT 1 Input"));
    app.pick({"From MIDI 1: Notes", "Carry Notes"});
    app.pick_from_menu({"Edit", "Undo Carry Notes"});
    app.pick_from_menu({"Edit", "Undo Carry CV"});
    app.pick_from_menu({"Edit", "Undo Patch Notes"});
    wait_plug(app, "QNT 1 Input", "2");
    app.press("ctrl+z");
    wait_plug(app, "MIDI 1: Notes in", "U1");
    // And to another jack it moves.
    app.drag_to(jack("HLD 1 Gate"), jack("QNT 1 Gate"));
    wait_plug(app, "HLD 1 Gate", "");
    app.press("ctrl+z");

    for (const std::string name : {"NOI 1", "HLD 1", "QNT 1"}) {
        app.click({"button:Open " + name});
    }
    app.click({"Fill the window"});
    app.wait_for({"QNT 1 C#"});
    app.keep_picture("cv-random-notes-open");
}

TEST_CASE("A cable is patched, turned over and removed without the mouse",
          "[ui][TOOL-32][TOOL-41][UI-64]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Noise", "NOI 1");
    add_module(app, "Slew", "SLW 1");
    app.tab_to(jack("SLW 1 Input"));
    app.press("return");
    app.pick({"Patch From", "Z1 Noise", "Out"});
    wait_plug(app, "SLW 1 Input", "Z1");
    app.tab_to(jack("SLW 1 Input"));
    app.press("return");
    app.pick({"From Z1 Noise", "Invert"});
    app.pick_from_menu({"Edit", "Undo Invert Mapping"});
    app.tab_to(jack("SLW 1 Input"));
    app.press("return");
    app.pick({"From Z1 Noise", "Remove Cable"});
    wait_plug(app, "SLW 1 Input", "");
}

TEST_CASE("A cable has a strength, and its menu leads to the other end and to the Scope",
          "[ui][TOOL-32][TOOL-41][TOOL-61][sound]")
{
    AppWindow app{{.sound = true}};
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Noise", "NOI 1");
    add_module(app, "Slew", "SLW 1");
    app.click(jack("NOI 1 Out"));
    app.pick({"Patch To", "S1 Slew", "Input"});
    wait_plug(app, "SLW 1 Input", "Z1");
    app.click({"button:NOI 1 menu"});
    app.pick({"Goes To"});
    const Path strength{"component:CV modules", "slider:Audio 1: SLW 1 Input strength"};
    for (const std::string percent : {"75%", "50%", "25%", "10%", "100%"}) {
        app.click(jack("SLW 1 Input"));
        app.pick({"From Z1 Noise", "Strength", percent});
        app.wait_value(strength, percent.substr(0, percent.size() - 1) + ".0%");
    }
    app.click(jack("SLW 1 Input"));
    app.pick({"From Z1 Noise", "Go to Noise"});
    app.click(jack("SLW 1 Input"));
    app.pick({"From Z1 Noise", "Show in Scope"});
    app.wait_until({"window:Scope", "button:Trace 1"}, "shows the cable",
                   [](const Part& part) { return part.value.ends_with(" V"); });
}

TEST_CASE("A module gets a copy for each voice, and its cable into one without says mono",
          "[ui][TOOL-73][TOOL-74]")
{
    AppWindow app;
    add_midi_track(app);
    add_module(app, "Slew", "SLW 1");
    add_module(app, "Hold", "HLD 1");
    app.drag_to(jack("SLW 1 Out"), jack("HLD 1 Input"));
    wait_plug(app, "HLD 1 Input", "S1");
    app.click({"button:SLW 1 menu"});
    app.pick({"Per Voice"});
    app.wait_value({"cable:HLD 1 Input"}, "mono");
    app.keep_picture("cv-mono");
    app.click({"button:HLD 1 menu"});
    app.pick({"Per Voice"});
    app.wait_gone({"cable:HLD 1 Input"});
}

TEST_CASE("A voltage is armed at its jack and recorded into the Lane of what it moves",
          "[ui][sound][REC-40][REC-41][TOOL-73]")
{
    AppWindow app({.sound = true});
    add_midi_track(app);
    add_module(app, "LFO", "LFO 1");
    app.drag_to(jack("LFO 1 Out"), jack("MIDI 1: Volume"));
    app.click(jack("LFO 1 Out"));
    app.pick({"Record Voltage..."});
    const auto in = [](const std::string& part) {
        return Path{"component:Recording a voltage", part};
    };
    const auto is_on = [](const Part& part) { return part.on; };
    app.wait_for(in("Voltage that is recorded"));
    app.wait_until(in("button:Lane"), "is chosen", is_on);
    app.click(in("button:Per voice"));
    app.wait_until(in("button:Per voice"), "is chosen", is_on);
    app.wait_until(in("About its cables"), "says mono", [](const Part& part) {
        return part.value.find("is mono: it carries the most recent note") != std::string::npos;
    });
    app.click(in("button:One"));
    app.wait_until(in("button:One"), "is chosen", is_on);
    app.click(in("button:Audio"));
    app.choose(in("choice:Record into"), "Audio 1");
    app.wait_value(in("About this way to record"),
                   "In volts, whatever it does: a CV level plays it back.");
    app.click(in("button:Clip Modulation"));
    app.wait_until(in("button:Clip Modulation"), "is chosen", is_on);
    app.click(in("button:Lane"));
    app.wait_until(in("choice:Record into"), "offers the volume", [](const Part& part) {
        return part.value.find("Volume") != std::string::npos;
    });
    app.click(in("toggle:Armed"));
    app.wait_until(in("toggle:Armed"), "is on", is_on);
    app.keep_picture("record-voltage");
    app.press("escape");
    app.wait_gone(in("toggle:Armed"));

    app.click({"Transport", "button:Record"});
    app.click({"Transport", "button:Play"});
    app.wait_until({"Transport", "Position"}, "is in the second bar",
                   [](const Part& part) { return part.value.starts_with("2."); });
    app.click({"Transport", "button:Stop"});
    app.wait_until({"Status bar", "Message"}, "says what was recorded", [](const Part& part) {
        return part.value.starts_with("Recorded into the Timeline: MIDI 1, ");
    });
    wait_plug(app, "LFO 1 Out", ""); // the Lane does it now
    app.pick_from_menu({"Edit", "Undo Record"});
    wait_plug(app, "MIDI 1: Volume", "L1");
}

TEST_CASE("The strips of the CV tab fold, move to other rows, and lead to their settings",
          "[ui][TOOL-41][TOOL-68][TOOL-69]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Hold", "HLD 1");
    add_module(app, "Logic", "LOG 1");
    CHECK(app.part({"component:CV modules", "HLD 1"}).x
          < app.part({"component:CV modules", "LOG 1"}).x);
    app.click({"button:HLD 1 menu"});
    app.pick({"Move Right"});
    app.wait_until("Hold is at the right", [&app] {
        return app.part({"component:CV modules", "HLD 1"}).x
               > app.part({"component:CV modules", "LOG 1"}).x;
    });
    app.click({"Fill the window"});
    app.click({"button:HLD 1 menu"});
    app.pick({"Move to the Row Below"});
    app.wait_until("Hold is below", [&app] {
        return app.part({"component:CV modules", "HLD 1"}).y
               > app.part({"component:CV modules", "LOG 1"}).y;
    });
    app.keep_picture("cv-two-rows");
    app.click({"button:HLD 1 menu"});
    app.pick({"Move to the Row Above"});
    app.wait_until("Hold is beside Logic again, at its right", [&app] {
        const Part hold = app.part({"component:CV modules", "HLD 1"});
        const Part logic = app.part({"component:CV modules", "LOG 1"});
        return hold.y == logic.y && hold.x > logic.x;
    });
    app.click({"button:HLD 1 menu"});
    app.pick({"Move Left"});
    app.wait_until("Hold is at the left", [&app] {
        return app.part({"component:CV modules", "HLD 1"}).x
               < app.part({"component:CV modules", "LOG 1"}).x;
    });
    app.click({"button:HLD 1 menu"});
    app.pick({"Duplicate"});
    app.wait_for({"component:CV modules", "HLD 2"});
    app.pick_from_menu({"Edit", "Undo Duplicate Hold"});
    app.wait_gone({"component:CV modules", "HLD 2"});
    app.click({"Fill the window"});

    app.click({"button:Fold LOG 1"});
    app.wait_for({"button:Open LOG 1"});
    // Its tag beside the tabs leads to it, and opens it.
    app.click({"button:Go to LOG 1"});
    app.wait_for({"button:Fold LOG 1"});
    add_module(app, "LFO", "LFO 1");
    app.click({"button:Go to LFO 1"}); // it may be in the row that is out of sight
    app.click({"button:LFO 1 menu"});
    app.pick({"All Settings and Mappings"});
    app.wait_value({"Module name"}, "LFO 1");
    // One without such a view leads back to the strips.
    app.click(listed("LOG 1"));
    app.wait_for({"component:CV modules"});
    app.click({"button:Go to LFO 1"});
    app.click({"button:LFO 1 menu"});
    app.pick({"All Settings and Mappings"});
    app.click({"button:All modules"});
    app.wait_for({"component:CV modules"});
    app.click({"button:Go to LOG 1"});
    app.click({"button:LOG 1 menu"});
    app.pick({"Remove"});
    app.wait_gone({"component:CV modules", "LOG 1"});
}

TEST_CASE("The strip that was clicked is copied, duplicated and deleted, whatever its kind",
          "[ui][TOOL-41][PRJ-42][UI-20]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Hold", "HLD 1");
    add_module(app, "LFO", "LFO 1");
    app.click(listed("LFO 1")); // selected in the left panel, and not the strip that is clicked
    app.click({"button:All modules"});
    const Point head{90, 12};
    app.click_at({"component:CV modules", "HLD 1"}, head);
    app.press("ctrl+d");
    app.wait_for({"component:CV modules", "HLD 2"});
    app.press("delete"); // the copy
    app.wait_gone({"component:CV modules", "HLD 2"});
    app.click_at({"component:CV modules", "HLD 1"}, head);
    app.press("ctrl+c");
    app.press("ctrl+v");
    app.wait_for({"component:CV modules", "HLD 2"});
    app.click_at({"component:CV modules", "HLD 1"}, head);
    app.pick_from_menu({"Edit", "Delete"});
    app.wait_gone({"component:CV modules", "HLD 1"});
    CHECK(app.shows({"component:CV modules", "HLD 2"}));
    CHECK(app.shows({"component:CV modules", "LFO 1"}));
    CHECK(app.shows({"Grid", "track:Audio 1"}));
    app.pick_from_menu({"Edit", "Undo Remove Hold"});
    app.wait_for({"component:CV modules", "HLD 1"});
}

TEST_CASE("The CV of the Project is patched into that of a track", "[ui][TOOL-70]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    show_modules(app);
    app.click({"CV of the Project"});
    wait_on(app, {"CV of the Project"});
    add_module(app, "Noise", "Project NOI 1");
    app.click({"CV of the track"});
    add_module(app, "Slew", "SLW 1");
    app.drag_to(jack("Project: Z1 Noise"), jack("SLW 1 Input"));
    wait_plug(app, "SLW 1 Input", "Z1");
}

TEST_CASE("A control of the window is picked for an output", "[ui][TOOL-41]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Noise", "NOI 1");
    app.drag_to(jack("NOI 1 Out"), jack("A control"));
    app.click({"Mixer", "Map Audio 1 mute"});
    app.wait_for(jack("Goes to: Audio 1: Mute"));
}

TEST_CASE("A module is set on its strip", "[ui][TOOL-41][TOOL-12]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Quantizer", "QNT 1");
    wait_on(app, {"QNT 1 D"});
    app.click({"QNT 1 D"});
    wait_off(app, {"QNT 1 D"});
    app.choose({"choice:QNT 1 Root"}, "G");
    app.wait_value({"choice:QNT 1 Root"}, "G");
    app.click({"QNT 1 on"});
    wait_off(app, {"QNT 1 on"});
}

TEST_CASE("A curve of segments is drawn, looped and changed with the keys",
          "[ui][TOOL-26][TOOL-28][TOOL-35]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Segments", "SEG 1");
    const Path end{"segment end:End of segment 1"};
    app.wait_value(end, "10.0 V");
    // One stroke is one undo step.
    app.drag(end, 40, 30);
    app.wait_until(end, "is lower", [](const Part& part) { return part.value != "10.0 V"; });
    app.press("ctrl+z");
    app.wait_value(end, "10.0 V");
    app.press("ctrl+shift+z");
    app.wait_until(end, "is lower", [](const Part& part) { return part.value != "10.0 V"; });

    // The settings of the segment that is picked are under the curve.
    app.click({"segment:Segment 2"});
    app.wait_value({"choice:SEG 1 Kind 2"}, "Wait");
    app.click({"SEG 1 + Segment"});
    app.wait_value({"segment:Segment 3"}, "Wait");
    app.choose({"choice:SEG 1 Kind 3"}, "Ramp");
    app.wait_value({"segment:Segment 3"}, "Ramp");
    app.drag_to({"segment:Segment 3"}, {"segment:Segment 1"});
    app.wait_value({"segment:Segment 1"}, "Ramp");
    app.wait_value({"segment:Segment 3"}, "Wait");

    app.drag({"loop:Loop"}, 150, 0);
    app.wait_until({"loop:Loop"}, "is on", [](const Part& part) { return part.on; });
    wait_on(app, {"SEG 1 Loop"});
    app.click({"SEG 1 Loop"});
    wait_off(app, {"SEG 1 Loop"});
    for (const char* flag : {"SEG 1 Steps", "SEG 1 For ever", "SEG 1 From zero"}) {
        app.click({flag});
        wait_on(app, {flag});
    }
    app.keep_picture("cv-segments");

    // With the keys: to the curve, along it, a drag, and a segment away.
    app.tab_to({"SEG 1 curve"});
    app.press("delete");
    app.wait_gone({"segment:Segment 4"});
}

TEST_CASE("Keyframes are made, dragged, copied and turned in their lanes",
          "[ui][TOOL-22][TOOL-24][TOOL-35]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Keyframes", "KEY 1");
    app.set({"slider:KEY 1 Level 1"}, "80");
    app.click({"KEY 1 Add keyframe"});
    app.wait_value({"keyframe:Keyframe 1"}, "0%");
    app.wait_value({"level:Keyframe 1 of channel 1"}, "80%");
    // A second one at the end, by a double-click on the line.
    const Part lanes = app.part({"KEY 1 keyframes"});
    app.double_click_at({"KEY 1 keyframes"}, {lanes.width * 3 / 4, lanes.height - 17});
    app.wait_for({"keyframe:Keyframe 2"});
    app.drag({"level:Keyframe 2 of channel 1"}, 0, 14);
    app.wait_until({"level:Keyframe 2 of channel 1"}, "is lower",
                   [](const Part& part) { return part.value != "80%"; });
    app.press("ctrl+z");
    app.wait_value({"level:Keyframe 2 of channel 1"}, "80%");

    app.drag({"keyframe:Keyframe 2"}, 40, 0);
    app.wait_until({"keyframe:Keyframe 2"}, "is further on",
                   [](const Part& part) { return part.value > "76%"; });
    app.drag({"keyframe:Keyframe 2"}, -160, 0, "ctrl");
    app.wait_for({"keyframe:Keyframe 3"});
    app.choose({"choice:KEY 1 Move 1"}, "Smooth");
    app.click({"KEY 1 + Channel"});
    app.wait_for({"level:Keyframe 1 of channel 5"});
    app.click({"button:KEY 1 menu"});
    app.pick({"Remove Last Channel"});
    app.wait_gone({"level:Keyframe 1 of channel 5"});
    app.click({"button:KEY 1 menu"});
    app.pick({"Add Channel"});
    app.wait_for({"level:Keyframe 1 of channel 5"});
    app.press("ctrl+z");
    app.wait_gone({"level:Keyframe 1 of channel 5"});
    app.double_click({"KEY 1 channel 2 name"});
    app.press("ctrl+a");
    app.type("Pad");
    app.press("return");
    app.wait_for(jack("KEY 1 Pad"));
    app.keep_picture("cv-keyframes");
    app.tab_to({"KEY 1 keyframes"});
    app.press("delete");
    app.wait_gone({"keyframe:Keyframe 3"});
}

TEST_CASE("Rows of gates are drawn", "[ui][TOOL-55][TOOL-58][TOOL-35]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Gate Sequencer", "GSQ 1");
    app.click({"GSQ 1 + Row"});
    const auto step = [](int row, int number) {
        return Path{"step:Row " + std::to_string(row) + " step " + std::to_string(number)};
    };
    app.wait_value(step(2, 16), "off");
    app.drag_to(step(1, 1), step(1, 5));
    for (int n = 1; n <= 5; ++n) {
        app.wait_value(step(1, n), "on");
    }
    app.wait_value(step(1, 6), "off");
    app.press("ctrl+z");
    app.wait_value(step(1, 3), "off");
    app.press("ctrl+shift+z");
    app.wait_value(step(1, 3), "on");
    app.click(step(1, 2));
    app.wait_value(step(1, 2), "off");
    app.click(step(2, 3));
    app.wait_value(step(2, 3), "on");

    app.click({"GSQ 1 Draw ties"});
    app.click(step(1, 3));
    app.wait_value(step(1, 3), "tied");
    for (const auto& [mode, before] :
         {std::pair{"GSQ 1 Draw length", "50%"}, std::pair{"GSQ 1 Draw velocity", "100"},
          std::pair{"GSQ 1 Draw chance", "100%"}, std::pair{"GSQ 1 Draw repeats", "1"}}) {
        app.click({mode});
        app.wait_value(step(1, 1), before);
        const bool low = std::string(before) == "1" || std::string(before) == "50%";
        app.drag(step(1, 1), 0, low ? -12 : 12);
        app.wait_until(step(1, 1), "has changed",
                       [before](const Part& part) { return part.value != before; });
    }
    app.click({"GSQ 1 Draw gates"});
    app.choose({"GSQ 1 row 2 steps"}, "12");
    app.wait_gone(step(2, 13));
    app.choose({"GSQ 1 row 2 note"}, "D2");
    app.wait_value({"GSQ 1 row 2 note"}, "D2");
    // A name goes to its outputs too.
    app.double_click({"GSQ 1 row 2 name"});
    app.press("ctrl+a");
    app.type("Hats");
    app.press("return");
    app.wait_value({"GSQ 1 row 2 name"}, "Hats");
    app.wait_for(jack("GSQ 1 Hats gate"));
    app.keep_picture("cv-gates");
    app.click({"button:GSQ 1 menu"});
    app.pick({"Remove Last Row"});
    app.wait_gone(step(2, 1));
    app.click({"button:GSQ 1 menu"});
    app.pick({"Add Row"});
    app.wait_for(step(2, 1));
}

TEST_CASE("The Scope shows an LFO and a gate, and reads a voltage while it holds",
          "[ui][TOOL-61][TOOL-62][TOOL-63][TOOL-64][TOOL-65][sound]")
{
    AppWindow app{{.sound = true, .prepare = offer_cv_outputs}};
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "LFO", "LFO 1");
    app.click({"Scope"});
    app.wait_for({"Scope picture"});
    const auto trace = [](int number) {
        return Path{"button:Trace " + std::to_string(number)};
    };
    app.wait_value(trace(1), "");
    // A jack dragged into it draws no cable.
    app.drag_to(jack("LFO 1 Out"), {"Scope picture"}, {}, [&app] {
        app.wait_value({"hint:Cable"}, "Shows it in the Scope");
    });
    app.wait_until(trace(1), "shows volts", [](const Part& part) {
        return part.value.starts_with("L1 ") && part.value.ends_with(" V");
    });
    wait_plug(app, "LFO 1 Out", "");
    // And from the menu of a jack.
    app.click(jack("LFO 1 Rise"));
    app.pick({"Show in Scope"});
    app.wait_until(trace(2), "shows a gate", [](const Part& part) {
        return part.value.ends_with(": on") || part.value.ends_with(": off");
    });

    app.choose({"Scope time"}, "2 s");
    app.wait_value({"Scope time"}, "2 s");
    app.choose({"Scope starts"}, "Starts: L1, trace 1");
    app.wait_value({"start:Start voltage"}, "1.0 V");
    app.drag({"start:Start voltage"}, 0, -30);
    app.wait_until({"start:Start voltage"}, "is higher",
                   [](const Part& part) { return part.value != "1.0 V"; });
    app.choose({"Scope volts"}, "Fitted");
    app.choose({"Scope volts"}, "\u00b110 V");
    app.keep_picture("scope");

    app.click({"Hold the Scope"});
    wait_on(app, {"Hold the Scope"});
    app.hover({"Scope picture"});
    app.wait_until({"Scope reading"}, "reads volts", [](const Part& part) {
        return part.value.find("L1, trace 1") != std::string::npos
               && part.value.find(" V") != std::string::npos;
    });
    app.keep_picture("scope-holds");
    app.click({"Hold the Scope"});
    wait_off(app, {"Hold the Scope"});

    app.click(trace(2));
    app.pick({"Remove Trace"});
    app.wait_value(trace(2), "");
    app.click(trace(1));
    app.pick({"Read as Notes"});
    app.wait_until(trace(1), "is a note",
                   [](const Part& part) { return !part.value.ends_with(" V"); });
    app.click(trace(2));
    app.pick({"Hardware CV Out", "CV 1"});
    app.wait_until(trace(2), "shows the output", [](const Part& part) {
        return part.value.starts_with("CV CV 1: ");
    });
    app.click(trace(3));
    app.pick({"Follow What Is Selected"});
    // It stays open over the other tabs, and moves by its head.
    app.close_window("Scope");
    app.wait_gone({"Scope picture"});
    wait_off(app, {"button:Scope"});
}

TEST_CASE("The Scope compares CV of different tracks, in groups with names",
          "[ui][TOOL-61][TOOL-62][TOOL-72][sound]")
{
    AppWindow app{{.sound = true}};
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "LFO", "LFO 1");
    add_midi_track(app);
    add_module(app, "Envelope", "ENV 1");
    // From the menu View, or with its keys.
    app.press("ctrl+shift+o");
    app.wait_for({"window:Scope", "Scope picture"});
    wait_on(app, {"button:Scope"});
    const auto trace = [](int number) {
        return Path{"window:Scope", "button:Trace " + std::to_string(number)};
    };
    const auto shows = [&](int number, const std::string& start) {
        app.wait_until(trace(number), "shows " + start, [&start](const Part& part) {
            return part.value.starts_with(start);
        });
    };
    // Those of any track are in the menu of a trace.
    app.click(trace(1));
    app.pick({"Show", "Audio 1", "L1  LFO 1"});
    shows(1, "L1 LFO 1 (Audio 1): ");
    app.click(trace(2));
    app.pick({"Show", "MIDI 1", "E1  ENV 1"});
    shows(2, "E1 ENV 1 (MIDI 1): ");
    app.keep_picture("scope-two-tracks");

    // Another group has its own, and its name is typed at once.
    app.click({"window:Scope", "New group"});
    app.wait_value({"window:Scope", "Scope group"}, "Group 2");
    app.wait_for({"window:Scope", "Name of the group"});
    app.press("ctrl+a");
    app.type("Drums");
    app.press("return");
    app.wait_value({"window:Scope", "Scope group"}, "Drums");
    app.wait_value(trace(1), "");
    app.click(trace(1));
    app.pick({"Show", "Audio 1", "L1  LFO 1 Rise"});
    shows(1, "L1 LFO 1 Rise (Audio 1): ");

    app.choose({"window:Scope", "Scope group"}, "Group 1");
    shows(2, "E1 ENV 1 (MIDI 1): ");
    app.click({"window:Scope", "Group menu"});
    app.pick({"Rename Group"});
    app.press("ctrl+a");
    app.type("Slow");
    app.press("return");
    app.wait_value({"window:Scope", "Scope group"}, "Slow");
    app.click({"window:Scope", "Group menu"});
    app.pick({"Duplicate Group"});
    app.wait_value({"window:Scope", "Scope group"}, "Slow copy");
    shows(2, "E1 ENV 1 (MIDI 1): ");
    app.click({"window:Scope", "Group menu"});
    app.pick({"Remove Group"});
    app.wait_value({"window:Scope", "Scope group"}, "Drums");
    shows(1, "L1 LFO 1 Rise (Audio 1): ");
}

TEST_CASE("The step that a row of gates is at is lit while it plays", "[ui][TOOL-35][TOOL-55][sound]")
{
    AppWindow app{{.sound = true}};
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Gate Sequencer", "GSQ 1");
    app.wait_for({"step:Row 1 step 5"});
    CHECK_FALSE(app.part({"step:Row 1 step 5"}).selected);
    app.press("space");
    for (const char* const step : {"step:Row 1 step 5", "step:Row 1 step 13"}) {
        app.wait_until({step}, "is where the row is", [](const Part& part) { return part.selected; });
    }
    app.keep_picture("cv-gates-playing");
}

TEST_CASE("Every kind of module has a strip with its jacks, and a range for its outputs",
          "[ui][TOOL-8][TOOL-9][TOOL-10][TOOL-11][TOOL-12][TOOL-13][TOOL-14][TOOL-15][TOOL-16]"
          "[TOOL-17][TOOL-18][TOOL-19][TOOL-21][TOOL-23][TOOL-25][TOOL-27][TOOL-29][TOOL-30]"
          "[TOOL-31][TOOL-36][TOOL-37][TOOL-43][TOOL-54][TOOL-56][TOOL-57][TOOL-59][TOOL-60]"
          "[TOOL-66][TOOL-67][TOOL-71]")
{
    AppWindow app;
    add_midi_track(app);
    show_modules(app);
    app.click({"Fill the window"});
    struct Kind {
        const char* name;
        const char* called;
        std::vector<const char*> jacks;
    };
    for (const Kind& kind : std::vector<Kind>{
             {"Attenuverter", "ATT 1", {"Mix"}},
             {"VCA", "VCA 1", {"Mix"}},
             {"Rectifier", "REC 1", {"Input"}},
             {"Logic", "LOG 1", {"And"}},
             {"Compare", "CMP 1", {"A", "B", "A above B", "Not above"}},
             {"Div / Mult", "DIV 1", {"Gate"}},
             {"Bernoulli Gate", "BRN 1", {"Heads", "Tails"}},
             {"Noise", "NOI 1", {"Out"}},
             {"Hold", "HLD 1", {"Input", "Gate"}},
             {"Slew", "SLW 1", {"Input"}},
             {"Quantizer", "QNT 1", {"Input", "Out"}},
             {"Keyframes", "KEY 1", {}},
             {"Segments", "SEG 1", {"Gate", "Rise", "Fall", "EOC"}},
             {"Gate Sequencer", "GSQ 1", {"Gate", "Velocity"}},
             {"Notes to CV", "NCV 1", {"Pitch", "Gate", "Velocity"}},
             {"LFO", "LFO 1", {"Rise", "Fall", "EOC"}},
             {"Envelope", "ENV 1", {"Gate", "Rise", "Fall", "EOC"}},
             {"Random", "RND 1", {"Out"}},
         }) {
        app.click({"+ CV module"});
        app.pick({kind.name});
        app.wait_for({"component:CV modules", kind.called});
        const std::string called = kind.called;
        for (const char* const name : kind.jacks) {
            app.wait_for(jack(called + " " + name));
        }
        if (called == "NOI 1") {
            app.click(jack("NOI 1 Out"));
            app.pick({"Range", "0\u20138 V"});
            app.click(jack("NOI 1 Out"));
            app.pick({"Range", "Usual"});
            app.pick_from_menu({"Edit", "Undo Change Output Range"});
            app.pick_from_menu({"Edit", "Undo Change Output Range"});
        }
        app.keep_picture("cv-strip-" + called.substr(0, 3));
        app.click({"button:" + called + " menu"});
        app.pick({"Remove"});
        app.wait_gone({"component:CV modules", called});
    }
}

TEST_CASE("Where a module goes folds out of its strip", "[ui][TOOL-41][TOOL-45]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_module(app, "Noise", "NOI 1");
    add_module(app, "Slew", "SLW 1");
    app.drag_to(jack("NOI 1 Out"), jack("SLW 1 Input"));
    app.drag_to(jack("NOI 1 Out"), jack("A control"));
    app.click({"Mixer", "Map Audio 1 mute"});
    app.click({"button:NOI 1 menu"});
    app.pick({"Goes To"});
    app.set({"Audio 1: Mute strength"}, "40");
    app.wait_value({"Audio 1: Mute strength"}, "40.0%");
    app.click({"Invert Audio 1: Mute"});
    app.wait_value({"Audio 1: Mute strength"}, "-40.0%");
    app.keep_picture("cv-goes-to");
    app.click({"Remove Audio 1: Mute"});
    app.wait_gone({"Audio 1: Mute strength"});
    // To a frequency a volt can be an octave.
    show_chain(app);
    app.click({"Chain", "+ Device"});
    app.pick({"Filter"});
    app.wait_for({"Chain", "component:Effect 1 settings"});
    show_modules(app);
    app.drag_to(jack("NOI 1 Out"), jack("A control"));
    show_chain(app);
    app.click({"Chain", "component:Effect 1 settings", "Map Frequency"});
    show_modules(app);
    const Path octaves{"component:CV modules", "button:Audio 1: Frequency (Filter) by octaves"};
    app.click(octaves);
    wait_on(app, octaves);
    app.pick_from_menu({"Edit", "Undo Change Mapping to 1 V/oct"});
    wait_off(app, octaves);
    app.click({"button:NOI 1 menu"});
    app.pick({"Goes To"});
}
