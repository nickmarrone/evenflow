// SPDX-License-Identifier: AGPL-3.0-or-later

// The left panel: the Sources in groups, with their tags, and the CV outputs. And the way
// back, from the tag at a control to its Source.

#include "app_window.hpp"
#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

namespace {

Path in_panel(const std::string& part)
{
    return {"Left panel", part};
}

// It is folded on a window of the usual size.
void open_panel(AppWindow& app)
{
    app.click({"Open left panel"});
    app.wait_for({"Fold left panel"});
}

} // namespace

TEST_CASE("The left panel lists the Sources in groups that fold, and adds to them",
          "[ui][UI-90][MOD-23][MAC-1][VOX-2][TOOL-46]")
{
    AppWindow app;
    open_panel(app);
    CHECK_FALSE(app.shows(in_panel("This track"))); // none is selected
    add_midi_track(app);
    app.wait_for(in_panel("This track"));
    app.wait_for(listed("Note velocity"));

    app.click(in_panel("Add to this track"));
    app.pick({"LFO"});
    app.wait_value({"Module name"}, "LFO 1");
    app.wait_value({"Module owner"}, "MIDI 1");
    app.wait_for(listed("LFO 1")); // which moves the Project's group down
    app.click(in_panel("Add to the Project"));
    app.pick({"Envelope"});
    app.wait_value({"Module name"}, "Project ENV 1");
    app.wait_until(listed("Project ENV 1"), "is selected",
                   [](const Part& part) { return part.on; });
    // Each under its group's head.
    const auto y = [&](const Path& part) { return app.part(part).y; };
    CHECK(y(in_panel("This track")) < y(listed("LFO 1")));
    CHECK(y(listed("LFO 1")) < y(in_panel("Notes and voices")));
    CHECK(y(in_panel("Notes and voices")) < y(listed("Note velocity")));
    CHECK(y(in_panel("Project")) < y(listed("Project ENV 1")));

    app.click(in_panel("Notes and voices"));
    app.wait_gone(listed("Note velocity"));
    CHECK(app.shows(listed("LFO 1")));
    app.click(in_panel("Notes and voices"));
    app.wait_for(listed("Note velocity"));

    // Folded, it keeps the tags, which do the same.
    app.click({"Fold left panel"});
    app.wait_gone(in_panel("This track"));
    app.click(listed("LFO 1"));
    app.wait_value({"Module name"}, "LFO 1");
}

TEST_CASE("A Source is mapped and removed from its menu in the left panel, and Esc ends the wait",
          "[ui][UI-90][UI-93][MOD-10]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_source(app, "LFO", "LFO 1");
    show_chain(app);
    app.right_click(listed("LFO 1"));
    app.pick({"Map"});
    app.wait_for({"Mixer", "Map Audio 1 volume"});
    app.wait_value({"Cancel mapping"}, "Cancel mapping L1");
    app.press("escape");
    app.wait_gone({"Mixer", "Map Audio 1 volume"});
    app.wait_gone({"Cancel mapping"});

    app.right_click(listed("LFO 1"));
    app.pick({"Map"});
    app.click({"Cancel mapping"});
    app.wait_gone({"Mixer", "Map Audio 1 volume"});

    app.right_click(listed("LFO 1"));
    app.pick({"Remove"});
    app.wait_gone(listed("LFO 1"));
}

TEST_CASE("The tag at a control lists what moves it, and leads to each",
          "[ui][UI-92][MOD-23]")
{
    AppWindow app;
    heighten(app);
    app.click({"Grid", "track:Audio 1"});
    add_source(app, "LFO", "LFO 1");
    app.click({"component:CV", "button:Map LFO 1"});
    app.click({"Mixer", "Map Audio 1 volume"});
    app.wait_for({"Mixer", "Moved by L1"});
    add_source(app, "Envelope", "ENV 1");
    app.click({"component:CV", "button:Map ENV 1"});
    app.click({"Mixer", "Map Audio 1 volume"});
    app.wait_for({"Mixer", "Moved by L1, E1"});

    // From another track, whose Sources these are not.
    add_midi_track(app);
    app.wait_gone(listed("ENV 1"));
    app.click({"Mixer", "Moved by L1, E1"});
    app.pick({"E1  Audio 1: ENV 1 (Offset)"});
    app.wait_value({"Module name"}, "ENV 1");
    app.wait_for(listed("LFO 1"));
    CHECK(app.part({"Grid", "track:Audio 1"}).selected);
}

TEST_CASE("Main's volume and crossfader are mapped, and show what moves them",
          "[ui][MIX-14][UI-92][XFD-1][UI-160]")
{
    AppWindow app;
    heighten(app);
    app.click({"Grid", "track:Audio 1"});
    add_source(app, "LFO", "LFO 1");
    app.click({"component:CV", "button:Map LFO 1"});
    app.click({"Mixer", "Map Main volume"});
    app.wait_for({"Mixer", "Moved by L1"});
    show_rows(app, "Cue and crossfader");
    app.click({"component:CV", "button:Map LFO 1"});
    app.click({"Cue and crossfader", "Map crossfader"});
    app.wait_for({"Cue and crossfader", "Moved by L1"});
}

TEST_CASE("The left panel shows the voltage at each CV output", "[ui][UI-59]")
{
    AppWindow app{{.prepare = offer_cv_outputs}};
    open_panel(app);
    // Without a sound device there is none.
    app.wait_value({"Left panel", "Hardware CV outs", "CV 1 CV 1"}, "off");
}
