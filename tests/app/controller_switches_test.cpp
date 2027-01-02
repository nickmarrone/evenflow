// SPDX-License-Identifier: AGPL-3.0-or-later

// What a button switches of a track or a Device, and the tempo that is tapped, without a window.

#include "recording_bench.hpp"

#include <evenflow/app/controller_switches.hpp>
#include <evenflow/app/project_models.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <vector>

using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using namespace evenflow::app;
using namespace evenflow::engine;
using namespace evenflow::test;

using Kind = SwitchTarget::Kind;

namespace {

struct Rig {
    Bench bench;
    PluginCatalog catalog;
    ProjectModels models{*bench.session, bench.engine, catalog, bench.folder.path() / "settings"};
    ControllerSwitches& switches = models.open().switches;
    Project& project = bench.project();
    TrackId track = project.add_audio_track("Drums");
    DeviceId effect = project.add_device(track, EffectDevice{});

    Rig() { bench.engine.update(project); }
    SwitchMappingId map(SwitchTarget target, bool follows = false)
    {
        return project.add_switch_mapping(
            {.port = "Desk", .target = target, .follows = follows});
    }
    std::string press(SwitchMappingId mapping, bool down = true)
    {
        const std::vector<ControlPress> presses{{.down = down, .mapping = mapping}};
        return switches.follow(presses);
    }
};

} // namespace

TEST_CASE("A button changes over what it is mapped to", "[app][MAP-15]")
{
    Rig rig;
    const SwitchTarget solo{.kind = Kind::solo, .track = rig.track};
    const SwitchTarget device{.kind = Kind::device, .device = rig.effect};
    const SwitchMappingId on_solo = rig.map(solo);
    const SwitchMappingId on_device = rig.map(device);
    CHECK_FALSE(rig.switches.is_on(solo));
    CHECK(rig.press(on_solo).empty());
    CHECK(rig.switches.is_on(solo));
    CHECK(rig.project.track(rig.track).mixer.solo);
    CHECK(rig.press(on_solo, false).empty()); // letting go does nothing
    CHECK(rig.switches.is_on(solo));
    CHECK(rig.press(on_solo).empty());
    CHECK_FALSE(rig.switches.is_on(solo));

    CHECK(rig.switches.is_on(device));
    CHECK(rig.press(on_device).empty());
    CHECK_FALSE(rig.switches.is_on(device));
    REQUIRE(rig.bench.session->undo());
    CHECK(rig.switches.is_on(device));

    // One that is gone, or a command's press, does nothing.
    rig.project.remove_switch_mapping(on_solo);
    CHECK(rig.press(on_solo).empty());
    CHECK(rig.switches.follow(std::vector<ControlPress>{{.trigger = 1}}).empty());
    CHECK_FALSE(rig.switches.is_on(solo));
}

TEST_CASE("A switch that follows its button is on while that is held, and Lock holds back none",
          "[app][MAP-15][MAP-12]")
{
    Rig rig;
    const SwitchTarget device{.kind = Kind::device, .device = rig.effect};
    const SwitchMappingId mapping = rig.map(device, true);
    rig.bench.session->edit_lock().set(true);
    CHECK(rig.press(mapping, false).empty());
    CHECK_FALSE(rig.switches.is_on(device));
    CHECK(rig.press(mapping, true).empty());
    CHECK(rig.switches.is_on(device));
    CHECK(rig.press(mapping, true).empty()); // it is already
    CHECK(rig.switches.is_on(device));
}

TEST_CASE("Cue and Arm by a button say why they cannot be", "[app][MAP-15][CUE-2]")
{
    Rig rig;
    const SwitchTarget cue{.kind = Kind::cue, .track = rig.track};
    REQUIRE_FALSE(rig.bench.session->mixer().can_cue());
    CHECK_THAT(rig.press(rig.map(cue)), ContainsSubstring("Cue output"));
    CHECK_FALSE(rig.switches.is_on(cue));

    const SwitchTarget arm{.kind = Kind::arm, .track = rig.track};
    const std::string said = rig.press(rig.map(arm));
    CHECK(rig.switches.is_on(arm) == said.empty()); // armed, or the reason
    CHECK(rig.switches.is_on(arm) == rig.bench.engine.recorder().is_armed(rig.track));
}

TEST_CASE("The switches are listed by track and named", "[app][MAP-15]")
{
    Rig rig;
    const TrackId back = rig.project.add_return("Room");
    const auto of = [&](const std::string& name) {
        std::vector<std::string> names;
        for (const ControllerSwitches::Owner& owner : rig.switches.all()) {
            if (owner.name == name) {
                for (const ControllerSwitches::Switch& each : owner.switches) {
                    names.push_back(each.name);
                }
            }
        }
        return names;
    };
    using Names = std::vector<std::string>;
    CHECK(of("Drums") == Names{"Solo", "Arm", "Cue", "Stop", "Utility on"});
    CHECK(of("Room") == Names{"Solo", "Cue"});
    CHECK(of("Main").empty()); // it has no Device
    (void)rig.project.add_device(main_track, EffectDevice{});
    CHECK(of("Main") == Names{"Utility on"});
    CHECK(rig.switches.name_of({.kind = Kind::cue, .track = back}) == "Room: Cue");
    CHECK(rig.switches.name_of({.kind = Kind::device, .device = rig.effect})
          == "Drums: Utility on");
}

TEST_CASE("Taps set the tempo of the Project, as one undo step", "[app][MAP-16]")
{
    Rig rig;
    ProjectSession& session = *rig.bench.session;
    const Tempo before = rig.project.tempo();
    const auto position = session.history().position();
    CHECK(session.tap_tempo(10.0).empty());
    CHECK(rig.project.tempo() == before);
    for (const double at : {10.4, 10.8, 11.2}) {
        CHECK(session.tap_tempo(at).empty());
    }
    CHECK(rig.project.tempo().bpm() == Approx(150.0));
    CHECK(session.history().position() == position + 1);
    REQUIRE(session.undo());
    CHECK(rig.project.tempo() == before);
    session.edit_lock().set(true); // playing goes on
    (void)session.tap_tempo(30.0);
    (void)session.tap_tempo(30.5);
    CHECK(rig.project.tempo().bpm() == Approx(120.0));
}
