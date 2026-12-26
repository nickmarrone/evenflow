// SPDX-License-Identifier: AGPL-3.0-or-later

// Modulators of Stacks in the modulation panel (STK-30), and Stacks copied in the chain
// (STK-31). What a copy holds is in tests/engine/stack_modulator_test.cpp.

#include "module_views.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include "plugin_test_support.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using evenflow::test::TempFolder;
using evenflow::test::of_kind;

namespace {

// The selected Audio Track, with an Effect Stack whose first Layer is shown.
struct Rig {
    TempFolder scratch;
    engine::Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    ModulationModel modulation{session, engine};

    Rig()
    {
        session.grid().select_track(0);
        REQUIRE(chain.add_effect_stack(chain.view().target).empty());
    }
    engine::Project& project() { return session.project(); }
};

} // namespace

TEST_CASE("Modulators are moved to a Stack, and listed with it", "[app][STK-30][MOD-17][MOD-18]")
{
    Rig rig;
    const auto on_track = *rig.modulation.view().track;
    REQUIRE(rig.modulation.add_module(on_track, engine::Lfo{}).empty());
    const engine::ModulatorId lfo = of_kind<engine::Lfo>(rig.modulation.view()).front().id;

    // After the tracks, the Stacks that are listed can hold it.
    const auto owner = rig.modulation.view().owners.back();
    CHECK(owner.name == "Audio 1: Effect Stack");
    REQUIRE(owner.target.stack);
    REQUIRE(rig.modulation.move_modulator(on_track, lfo, owner.target).empty());
    auto view = rig.modulation.view();
    REQUIRE(of_kind<engine::Lfo>(view).size() == 1);
    CHECK(of_kind<engine::Lfo>(view)[0].name == "Effect Stack: LFO 1");
    CHECK(of_kind<engine::Lfo>(view)[0].target == owner.target);
    CHECK(view.selected == engine::ModulationSource{lfo});

    // It is set, renamed and copied where it is.
    const auto target = owner.target;
    REQUIRE(rig.modulation.rename_modulator(target, lfo, "Sweep").empty());
    REQUIRE(rig.modulation.duplicate_modulator(target, lfo, false).empty());
    view = rig.modulation.view();
    REQUIRE(of_kind<engine::Lfo>(view).size() == 2);
    CHECK(of_kind<engine::Lfo>(view)[1].name == "Effect Stack: Sweep copy");
    REQUIRE(rig.modulation.add_module(target, engine::Envelope{}).empty());
    CHECK(of_kind<engine::Envelope>(rig.modulation.view()).size() == 1);

    // In the track's own chain too; it goes with the Stack.
    rig.chain.show_layer({});
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).size() == 2);
    REQUIRE(rig.chain.remove_effect(rig.chain.view().target, *target.stack).empty());
    CHECK(of_kind<engine::Lfo>(rig.modulation.view()).empty());
    CHECK_FALSE(rig.modulation.add_module(target, engine::Lfo{}).empty());
    CHECK_FALSE(rig.modulation.rename_modulator(target, lfo, "Gone").empty());
}

TEST_CASE("An Effect Stack is copied in its chain in one step", "[app][STK-3][STK-31][UI-32]")
{
    Rig rig;
    rig.chain.show_layer({});
    const auto target = rig.chain.view().target;
    const engine::DeviceId stack = rig.chain.view().effects.front().id;
    REQUIRE(rig.chain.duplicate_stack(target, stack).empty());
    REQUIRE(rig.chain.view().effects.size() == 2);
    CHECK(rig.chain.view().effects[1].id != stack);
    rig.session.undo();
    CHECK(rig.chain.view().effects.size() == 1);
    CHECK_FALSE(rig.chain.duplicate_stack(target, engine::DeviceId{9999}).empty());
}
