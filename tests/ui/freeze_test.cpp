// SPDX-License-Identifier: AGPL-3.0-or-later

// Freeze and Bounce in the window (UI-164).

#include "app_window.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <evenflow/engine/effects.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <utility>

namespace {

using namespace evenflow::test::ui;
using Catch::Matchers::ContainsSubstring;

// The Project of the tests with the Timeline, with two effects on Kick.
AppWindow::Options song_with_effects()
{
    return {.prepare = [](const AppWindow& app) {
        using namespace evenflow::engine;
        write_song(app.home() / "Song");
        Project project = open_project(app.home() / "Song");
        for (const Track& track : project.tracks()) {
            if (track.name == "Kick") {
                const TrackId kick = track.id;
                project.add_device(kick, EffectDevice::of(EffectKind::filter));
                project.add_device(kick, EffectDevice::of(EffectKind::delay));
                break;
            }
        }
        save_project(project);
    }};
}

void wait_slot(const AppWindow& app, const std::string& slot, bool frozen)
{
    app.wait_until({"Grid", "slot:" + slot}, frozen ? "is frozen" : "is not frozen",
                   [frozen](const Part& part) {
                       return (part.value.find("frozen") != std::string::npos) == frozen;
                   });
}

} // namespace

TEST_CASE("A Group is frozen, and one track of it unfrozen", "[ui][UI-164][acceptance]")
{
    AppWindow app(song_with_effects());
    open_song(app);
    app.press("ctrl+t");
    app.right_click({"Grid", "track:Drums"});
    app.pick({"Freeze"});
    wait_slot(app, "Kick, 1", true);
    wait_slot(app, "Breaks, 1", true);
    app.wait_for({"Mixer", "component:Kick: Frozen"});

    // Its Devices are there and cannot be changed.
    app.click({"Grid", "track:Kick"});
    show_chain(app);
    app.wait_for({"Chain", "component:Frozen"});
    CHECK_FALSE(app.part({"Chain", "component:Effect 2 settings", "slider:Mix"}).enabled);
    CHECK_FALSE(app.part({"Lower area", "button:+ Device"}).enabled);
    app.keep_picture("frozen-grid");

    // On the Timeline too, and at another tempo it says that it is stretched.
    app.press("ctrl+t");
    app.wait_for({"Timeline", "component:Breaks: Frozen"});
    app.set({"Transport", "slider:Tempo"}, "124");
    app.wait_for({"Timeline", "component:Kick: Frozen, stretched"});
    app.wait_until({"Chain", "label:About the frozen sound"}, "says why", says_something);
    CHECK_THAT(app.value({"Chain", "label:About the frozen sound"}),
               ContainsSubstring("Made at 120 BPM, now 124"));
    app.keep_picture("frozen-timeline");
    app.click({"Chain", "button:Freeze again"});
    app.wait_gone({"Timeline", "component:Kick: Frozen, stretched"});
    app.wait_for({"Timeline", "component:Kick: Frozen"});

    // One of them, from its card; and from the menu.
    app.click({"Chain", "button:Unfreeze"});
    app.wait_gone({"Timeline", "component:Kick: Frozen"});
    app.wait_gone({"Chain", "component:Frozen"});
    CHECK(app.part({"Chain", "component:Effect 2 settings", "slider:Mix"}).enabled);
    CHECK(app.shows({"Timeline", "component:Breaks: Frozen, stretched"}));
    app.press("ctrl+z");
    app.wait_for({"Timeline", "component:Kick: Frozen"});
    app.right_click({"Timeline", "track:Breaks"});
    app.pick({"Freeze again"});
    app.wait_for({"Timeline", "component:Breaks: Frozen"});
    app.right_click({"Timeline", "track:Breaks"});
    app.pick({"Unfreeze"});
    app.wait_gone({"Timeline", "component:Breaks: Frozen"});
}

TEST_CASE("Clips are bounced to a new track and in place", "[ui][UI-164][BNC-1][BNC-2]")
{
    AppWindow app(song_with_effects());
    open_song(app);
    app.press("ctrl+t");
    const auto in_window = [](const std::string& part) { return Path{"window:Bounce", part}; };

    // A clip of a Slot, from its menu.
    app.right_click({"Grid", "slot:Kick, 1"});
    app.pick({"Bounce..."});
    app.wait_for({"window:Bounce"});
    CHECK(app.value(in_window("choice:What")) == "1 clip");
    app.choose(in_window("choice:Taken"), "Before effects");
    app.choose(in_window("choice:Taken"), "After the strip");
    app.choose(in_window("choice:Goes"), "In place");
    app.wait_until(in_window("label:About the bounce"), "says why not", says_something);
    CHECK_FALSE(app.part(in_window("button:Bounce")).enabled);
    app.choose(in_window("choice:Goes"), "To a new track");
    app.choose(in_window("choice:Taken"), "After effects");
    app.click(in_window("toggle:Tail: let it ring out"));
    app.keep_picture("bounce");
    app.click(in_window("button:Bounce"));
    app.wait_for({"Grid", "track:Kick bounced"});
    app.wait_until({"Grid", "slot:Kick bounced, 1"}, "has the clip", says_something);
    app.press("ctrl+z");
    app.wait_gone({"Grid", "track:Kick bounced"});

    // The whole track in place: its Devices go.
    app.click({"Grid", "track:Kick"});
    show_chain(app);
    app.wait_for({"Chain", "component:Effect 1"});
    app.right_click({"Grid", "track:Kick"});
    app.pick({"Bounce..."});
    app.wait_until(in_window("choice:What"), "is the track", [](const Part& part) {
        return part.value == "Kick, 9 clips, each by itself";
    });
    app.choose(in_window("choice:What"), "Kick, 9 clips as one");
    app.choose(in_window("choice:Goes"), "In place");
    app.wait_until(in_window("button:Bounce"), "can be pressed",
                   [](const Part& part) { return part.enabled; });
    app.click(in_window("button:Bounce"));
    app.wait_gone({"Chain", "component:Effect 1"});

    // Cancel leaves everything as it is.
    app.right_click({"Grid", "track:Breaks"});
    app.pick({"Bounce..."});
    app.wait_for(in_window("button:Cancel"));
    app.click(in_window("button:Cancel"));
    app.wait_gone({"window:Bounce"});
    CHECK_FALSE(app.shows({"Grid", "track:Breaks bounced"}));
}
