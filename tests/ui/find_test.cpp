// SPDX-License-Identifier: AGPL-3.0-or-later

// Finding a track, Scene, clip or device by its name (UI-77).

#include "material.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

namespace {

const Path field{"Find", "editor:Name"};

bool is_selected(const Part& part)
{
    return part.selected;
}

void open_and_type(AppWindow& app, const std::string& text)
{
    app.press("ctrl+f");
    app.wait_until(field, "has the keyboard", [](const Part& part) { return part.focused; });
    app.type(text);
    app.wait_value(field, text);
}

} // namespace

TEST_CASE("Something is found by part of its name, and gone to, with the keyboard alone",
          "[ui][UI-77]")
{
    AppWindow app;
    add_midi_track(app, "MIDI 1");
    for (int n = 2; n <= 14; ++n) {
        app.click({"Grid", "+ Track"});
        app.pick({"Add Audio Track"});
        app.wait_for({"All tracks", "block:Audio " + std::to_string(n)});
    }
    const Path last{"Grid", "track:Audio 14"};
    app.wait_until(last, "is selected", is_selected);

    // Escape leaves everything as it was.
    open_and_type(app, "midi");
    app.wait_for({"Find", "MIDI 1, MIDI Track"});
    app.press("escape");
    app.wait_gone(field);
    CHECK(app.part(last).selected);

    // Return goes to the first, the arrows to another.
    open_and_type(app, "MIDI");
    app.press("return");
    app.wait_gone(field);
    app.wait_until({"Grid", "track:MIDI 1"}, "is selected", is_selected);
    open_and_type(app, "audio 1");
    app.wait_for({"Find", "Audio 14, Audio Track"});
    for (int n = 0; n < 5; ++n) { // from Audio 1 past 10, 11, 12 and 13
        app.press("down");
    }
    app.press("return");
    app.wait_until(last, "is selected", is_selected);

    // A clip in a folded Group far to the left: it is unfolded.
    app.click({"All tracks", "block:MIDI 1"});
    app.click({"Grid", "slot:MIDI 1, 3"});
    app.wait_value({"Grid", "slot:MIDI 1, 3"}, "MIDI clip");
    app.click({"Grid", "track:MIDI 1"});
    app.press("ctrl+g");
    app.wait_for({"Grid", "track:Group 1"});
    app.click({"Grid", "Fold Group 1"});
    app.wait_gone({"Grid", "track:MIDI 1"});
    open_and_type(app, "clip");
    app.press("return");
    app.wait_until({"Grid", "slot:MIDI 1, 3"}, "is selected", is_selected);
}

TEST_CASE("A click goes to what was found, a device in a Stack too", "[ui][UI-77]")
{
    AppWindow app;
    widen(app);
    app.click({"Grid", "track:Audio 1"});
    app.click({"Chain", "+ Device"});
    app.pick({"Effect Stack"});
    const Path path{"Chain", "component:Path", "Caption"};
    app.wait_value(path, "Audio 1 > Effect Stack > Layer 1");
    app.click({"Chain", "+ Device"});
    app.pick({"Delay"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Delay");
    app.click({"Grid", "track:Main"});
    app.wait_value({"Chain", "Track"}, "Main");

    app.pick_from_menu({"Edit", "Find..."});
    app.wait_for(field);
    app.type("delay");
    app.click({"Find", "Delay, Device, Audio 1 > Effect Stack: Layer 1"});
    app.wait_gone(field);
    // Which is only in the Layer: the track itself has the Stack there.
    app.wait_value({"Chain", "Track"}, "Audio 1");
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Delay");
}

TEST_CASE("A Source on another track is found by its tag", "[ui][UI-77]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    add_source(app, "LFO", "LFO 1");
    add_midi_track(app);
    app.wait_gone(listed("LFO 1"));
    open_and_type(app, "l1");
    app.click({"Find", "LFO 1, CV L1, Audio 1"});
    app.wait_gone(field);
    app.wait_until({"Grid", "track:Audio 1"}, "is selected", is_selected);
    app.wait_value({"Module name"}, "LFO 1");
}

TEST_CASE("A clip on the Timeline is found, and gone to there", "[ui][UI-134]")
{
    AppWindow app({.prepare = [](const AppWindow& starts) {
        write_song(starts.home() / "Song");
    }});
    open_song(app);
    for (int n = 0; n < 4; ++n) {
        app.press("ctrl+equal"); // so that it is out of sight
    }
    app.press("ctrl+t");
    app.wait_for({"Grid", "slot:Pad, 1"});
    open_and_type(app, "wash");
    app.click({"Find", "Wash, Clip, Pad, bar 9"});
    app.wait_gone(field);
    app.wait_until({"Timeline", "clip:Wash"}, "is selected", is_selected);
    app.wait_until({"Timeline", "track:Pad"}, "is selected", is_selected);
    app.press("delete"); // the keys are on it
    app.wait_gone({"Timeline", "clip:Wash"});
}

TEST_CASE("What is in the browser is found too, and chosen there", "[ui][UI-169][TEST-30]")
{
    AppWindow app;
    add_midi_track(app, "Keys");
    app.click({"Grid", "track:Keys"});
    CHECK_FALSE(app.shows({"Browser", "Search the browser"}));
    open_and_type(app, "arpegg");
    app.wait_for({"Find", "Arpeggiator, Device, Browser: MIDI effect"});
    app.keep_picture("find-in-browser");
    app.press("return");
    app.wait_gone(field);
    app.wait_value({"Browser", "label:Chosen in the browser"}, "Arpeggiator");
    app.press("return"); // which puts it where it belongs
    app.wait_for({"Chain", "component:MIDI effect 1"});

    open_and_type(app, "arpegg");
    app.click({"Find", "Arpeggiator, MIDI effect, Keys"});
    app.wait_gone(field);
    app.wait_value({"Chain", "Track"}, "Keys");
}
