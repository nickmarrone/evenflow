// SPDX-License-Identifier: AGPL-3.0-or-later

// The CV tab: modules as strips in rows, and the cables between their jacks (TOOL-32, TOOL-33,
// TOOL-41, TOOL-68 to TOOL-70).

#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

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
                   [&tag](const Part& part) { return part.value == tag; });
}

} // namespace

TEST_CASE("Random notes are patched with cables, from Noise to the track",
          "[ui][TOOL-32][TOOL-33][TOOL-41]")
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
    app.drag_to(jack("NOI 1 Out"), jack("HLD 1 Input"));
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
    app.click({"Fill the window"});

    app.click({"button:Fold LOG 1"});
    app.wait_for({"button:Open LOG 1"});
    app.click({"button:Open LOG 1"});
    add_module(app, "LFO", "LFO 1");
    app.click({"button:LFO 1 menu"});
    app.pick({"All Settings and Mappings"});
    app.wait_value({"Module name"}, "LFO 1");
    // One without such a view leads back to the strips.
    app.click(listed("LOG 1"));
    app.wait_for({"component:CV modules"});
    app.click({"button:LFO 1 menu"});
    app.pick({"All Settings and Mappings"});
    app.click({"button:All modules"});
    app.wait_for({"component:CV modules"});
    app.click({"button:LOG 1 menu"});
    app.pick({"Remove"});
    app.wait_gone({"component:CV modules", "LOG 1"});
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
    app.click({"Mixer", "Map Audio 1 pan"});
    app.wait_for(jack("Goes to: Audio 1: Pan"));
}

TEST_CASE("A module is set on its strip", "[ui][TOOL-41]")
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
