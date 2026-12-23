// SPDX-License-Identifier: AGPL-3.0-or-later

// Effect Stacks in the chain area (STK-1, STK-3, STK-5, STK-10, STK-11, UI-32): a
// Stack is added and opened, its Layers are listed with their strips, and the chain
// shown is the selected Layer's, with a path back out. How Stacks sound is in
// tests/engine/effect_stack_test.cpp.

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include "plugin_test_support.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using evenflow::test::TempFolder;

namespace {

struct Rig {
    TempFolder scratch;
    engine::Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};

    Rig() { session.grid().select_track(0); } // the Audio Track

    ChainModel::View view() const { return chain.view(); }
    const engine::Track& track() { return session.project().tracks().at(0); }
};

} // namespace

TEST_CASE("An Effect Stack is added with one Layer, whose chain is then shown",
          "[app][STK-1][STK-5][UI-32]")
{
    Rig rig;
    const auto at_track = rig.view().target;
    REQUIRE(rig.chain.add_effect(at_track, engine::EffectKind::utility).empty());
    REQUIRE(rig.chain.add_effect_stack(at_track).empty());

    const auto inside = rig.view();
    REQUIRE(inside.stack);
    CHECK(inside.stack->name == "Effect Stack");
    REQUIRE(inside.stack->layers.size() == 1);
    CHECK(inside.stack->layers[0].name == "Layer 1");
    CHECK(inside.stack->layers[0].shown);
    CHECK(inside.target.layer == inside.stack->layers[0].id);
    CHECK(inside.effects.empty()); // the Layer's chain
    REQUIRE(inside.path.size() == 2);
    CHECK(inside.path[0].name == rig.track().name);
    CHECK(inside.path[0].layer == engine::LayerId{});
    CHECK(inside.path[1].name == "Effect Stack: Layer 1");

    // Back out: the track's chain, with the Stack in it after the utility.
    rig.chain.show_layer(inside.path[0].layer);
    const auto outside = rig.view();
    CHECK_FALSE(outside.stack);
    CHECK(outside.path.empty());
    REQUIRE(outside.effects.size() == 2);
    CHECK(outside.effects[1].stack);
    CHECK(outside.effects[1].status.text == "Effect Stack");
    CHECK(outside.effects[1].layers == std::vector{inside.stack->layers[0].id});

    // One undo step takes it all away.
    rig.session.history().undo();
    CHECK(rig.view().effects.size() == 1);
}

TEST_CASE("Devices added in a Layer go in its chain, and nested Stacks show their path",
          "[app][STK-3][UI-32][UI-84]")
{
    Rig rig;
    REQUIRE(rig.chain.add_effect_stack(rig.view().target).empty());
    const auto first = rig.view().target;
    REQUIRE(rig.chain.add_effect(first, engine::EffectKind::utility).empty());
    REQUIRE(rig.chain.add_effect(first, engine::EffectKind::delay).empty());
    REQUIRE(rig.chain.add_cv_level_device(first).empty());
    auto view = rig.view();
    REQUIRE(view.effects.size() == 2);
    CHECK(view.cv_devices.size() == 1);
    CHECK(rig.track().devices.size() == 1); // only the Stack

    // Moved and switched off within the Layer.
    REQUIRE(rig.chain.move_effect(first, view.effects[1].id, 0).empty());
    CHECK(rig.view().effects[0].kind == engine::EffectKind::delay);
    REQUIRE(rig.chain.set_device_enabled(first, view.effects[1].id, false).empty());
    CHECK_FALSE(rig.view().effects[0].enabled);

    REQUIRE(rig.chain.add_effect_stack(first).empty());
    view = rig.view();
    REQUIRE(view.path.size() == 3);
    CHECK(view.path[1].name == "Effect Stack: Layer 1");
    CHECK(view.path[2].name == "Effect Stack: Layer 1");
    CHECK(view.path[1].layer == first.layer);
    CHECK(view.path[0].stack.empty());
    CHECK(view.path[2].stack == "Effect Stack");
    CHECK(view.path[2].layer_name == "Layer 1");

    rig.chain.show_layer(view.path[1].layer);
    view = rig.view();
    REQUIRE(view.effects.size() == 3);
    CHECK(view.effects[2].stack);
    // An outer Stack is switched off as any device is.
    rig.chain.show_layer({});
    const auto stack = rig.view().effects.at(0).id;
    REQUIRE(rig.chain.set_device_enabled(rig.view().target, stack, false).empty());
    CHECK_FALSE(rig.view().effects.at(0).enabled);
}

TEST_CASE("Layers are added, duplicated, moved, named, coloured and removed",
          "[app][STK-5][UI-32]")
{
    Rig rig;
    REQUIRE(rig.chain.add_effect_stack(rig.view().target).empty());
    const auto target = rig.view().target;
    const engine::DeviceId stack = rig.view().stack->id;
    REQUIRE(rig.chain.add_effect(target, engine::EffectKind::utility).empty());

    REQUIRE(rig.chain.add_layer(target, stack).empty());
    auto view = rig.view();
    REQUIRE(view.stack->layers.size() == 2);
    CHECK(view.stack->layers[1].name == "Layer 2");
    CHECK(view.stack->layers[1].shown); // the new one is shown
    CHECK(view.effects.empty());

    REQUIRE(rig.chain.duplicate_layer(view.target, view.stack->layers[0].id).empty());
    view = rig.view();
    REQUIRE(view.stack->layers.size() == 3);
    CHECK(view.stack->layers[1].shown);
    CHECK(view.effects.size() == 1); // a copy of the first

    const engine::LayerId copy = view.stack->layers[1].id;
    REQUIRE(rig.chain.move_layer(view.target, copy, 2).empty());
    REQUIRE(rig.chain.rename_layer(view.target, copy, "Wet").empty());
    CHECK_FALSE(rig.chain.rename_layer(view.target, copy, "  ").empty());
    const engine::Colour red{.red = 0xe0, .green = 0x20, .blue = 0x20};
    REQUIRE(rig.chain.set_layer_colour(view.target, copy, red).empty());
    view = rig.view();
    CHECK(view.stack->layers[2].name == "Wet");
    CHECK(view.stack->layers[2].colour == red);
    CHECK(view.path.back().name == "Effect Stack: Wet");

    // Removing the Layer shown shows the one before it, as it was last.
    REQUIRE(rig.chain.remove_layer(view.target, copy).empty());
    view = rig.view();
    REQUIRE(view.stack->layers.size() == 2);
    CHECK(view.stack->layers[1].shown);
    REQUIRE(rig.chain.remove_layer(view.target, view.stack->layers[0].id).empty());
    REQUIRE(rig.chain.remove_layer(rig.view().target, rig.view().stack->layers[0].id).empty());
    // With none left, the track's chain, where the Stack stays.
    view = rig.view();
    CHECK_FALSE(view.stack);
    REQUIRE(view.effects.size() == 1);
    CHECK(view.effects[0].layers.empty());
    CHECK_FALSE(rig.chain.remove_layer(view.target, copy).empty());
}

TEST_CASE("A Layer's strip is set within its limits, one step at a time",
          "[app][STK-10][STK-11][UI-32]")
{
    Rig rig;
    REQUIRE(rig.chain.add_effect_stack(rig.view().target).empty());
    const auto target = rig.view().target;
    const engine::LayerId layer = target.layer;

    REQUIRE(rig.chain.set_layer_volume(target, layer, -6.0).empty());
    REQUIRE(rig.chain.set_layer_volume(target, layer, 20.0).empty()); // up to the limit
    REQUIRE(rig.chain.set_layer_pan(target, layer, -2.0).empty());
    REQUIRE(rig.chain.set_layer_mute(target, layer, true).empty());
    REQUIRE(rig.chain.set_layer_solo(target, layer, true).empty());
    CHECK_FALSE(rig.chain.set_layer_volume(target, layer, std::nan("")).empty());
    auto shown = rig.view().stack->layers.at(0);
    CHECK(shown.volume_db == engine::MixerStrip::max_volume_db);
    CHECK(shown.pan == -1.0);
    CHECK(shown.mute);
    CHECK(shown.solo);
    CHECK(rig.session.project().layer(layer)->strip.solo);

    rig.session.history().undo();
    CHECK_FALSE(rig.view().stack->layers.at(0).solo);

    CHECK_FALSE(rig.chain.set_layer_solo(target, engine::LayerId{999}, true).empty());
    CHECK(rig.chain.layer_level(layer).peak_left == 0.0);
}

TEST_CASE("An effect in a Layer, and a whole Stack, are removed as effects are",
          "[app][STK-1][UI-32]")
{
    Rig rig;
    REQUIRE(rig.chain.add_effect_stack(rig.view().target).empty());
    const auto inside = rig.view().target;
    REQUIRE(rig.chain.add_effect(inside, engine::EffectKind::utility).empty());
    REQUIRE(rig.chain.remove_effect(inside, rig.view().effects.at(0).id).empty());
    CHECK(rig.view().effects.empty());

    rig.chain.show_layer({});
    const auto outside = rig.view();
    REQUIRE(rig.chain.remove_effect(outside.target, outside.effects.at(0).id).empty());
    CHECK(rig.track().devices.empty());
    CHECK(rig.view().effects.empty());
    // The Layer shown went with it: the track's chain is shown.
    rig.chain.show_layer(inside.layer);
    CHECK(rig.view().path.empty());
    CHECK_FALSE(rig.view().stack);
}
