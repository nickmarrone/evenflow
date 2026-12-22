// SPDX-License-Identifier: AGPL-3.0-or-later

// Instrument Stacks in the chain area (STK-1), and turning the devices selected into a
// Stack and back (STK-2). How they sound is in
// tests/plugins/instrument_stack_playback_test.cpp.

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include "../plugins/playback_support.hpp"
#include "plugin_test_support.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test_plugins::Kind;

namespace {

InstrumentChoice choice(Kind kind)
{
    const engine::PluginInfo plugin = found_plugin(kind);
    return {plugin.format, plugin.id, plugin.name, plugin.vendor};
}

struct Rig {
    TempFolder scratch;
    engine::Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    std::size_t midi = 0;

    Rig()
    {
        PluginScanResult result;
        result.report.plugins = {found_plugin(Kind::recorder_instrument),
                                 found_plugin(Kind::crash)};
        catalog.scan_done(result);
        midi = session.grid().add_midi_track();
        session.grid().select_track(midi);
    }
    ChainModel::View view() const { return chain.view(); }
    const engine::Track& track() { return session.project().tracks().at(midi); }
};

} // namespace

TEST_CASE("An Instrument Stack is chosen as an Instrument is, and its Layers have one each",
          "[app][STK-1][UI-32]")
{
    Rig rig;
    const auto at_track = rig.view().target;
    CHECK_FALSE(rig.view().takes_effects);
    REQUIRE(rig.chain.add_instrument_stack(at_track).empty());

    // Its first Layer is shown: a chain with an Instrument position, and none of what is the
    // track's.
    auto view = rig.view();
    REQUIRE(view.stack);
    CHECK(view.path.back().name == "Instrument Stack: Layer 1");
    CHECK(view.takes_instrument);
    CHECK(view.takes_effects);
    CHECK_FALSE(view.midi_input.shown);
    CHECK_FALSE(view.midi_output.shown);
    CHECK_FALSE(view.instrument);
    const auto first = view.target;
    REQUIRE(rig.chain.choose_instrument(first, choice(Kind::recorder_instrument)).empty());
    REQUIRE(rig.view().instrument);
    CHECK(rig.view().instrument_id == found_plugin(Kind::recorder_instrument).id);

    // The pitch and gate device plays in another, with its settings.
    REQUIRE(rig.chain.add_layer(first, view.stack->id).empty());
    const auto second = rig.view().target;
    REQUIRE(rig.chain.choose_pitch_gate_device(second).empty());
    REQUIRE(rig.view().pitch_gate);
    REQUIRE(rig.chain.set_pitch_gate_voices(second, 3).empty());
    CHECK(rig.view().pitch_gate->voices.size() == 3);
    REQUIRE(rig.chain.remove_pitch_gate_device(second).empty());
    CHECK_FALSE(rig.view().pitch_gate);

    // An Effect Stack in a Layer takes no Instrument.
    REQUIRE(rig.chain.add_effect_stack(second).empty());
    CHECK_FALSE(rig.view().takes_instrument);
    CHECK_FALSE(
        rig.chain.choose_instrument(rig.view().target, choice(Kind::crash)).empty());

    rig.chain.show_layer({});
    view = rig.view();
    REQUIRE(view.instrument_stack);
    CHECK(view.instrument_stack->layers.size() == 2);
    CHECK(view.effects.empty());
    CHECK(view.takes_effects);
    CHECK(view.midi_output.shown);
    CHECK_FALSE(view.midi_output.in_use);
    REQUIRE(rig.chain.set_device_enabled(at_track, view.instrument_stack->id, false).empty());
    CHECK_FALSE(rig.view().instrument_stack->enabled);

    SECTION("removed")
    {
        REQUIRE(rig.chain.remove_instrument_stack(at_track).empty());
        CHECK_FALSE(rig.view().instrument_stack);
        CHECK(rig.track().devices.empty());
    }
    SECTION("replaced")
    {
        REQUIRE(rig.chain.choose_instrument(at_track, choice(Kind::crash)).empty());
        CHECK_FALSE(rig.view().instrument_stack);
        CHECK(rig.view().instrument);
    }
}

TEST_CASE("The devices selected are turned into a Stack and back", "[app][STK-2]")
{
    Rig rig;
    const auto target = rig.view().target;
    REQUIRE(rig.chain.choose_instrument(target, choice(Kind::recorder_instrument)).empty());
    for (const auto kind : {engine::EffectKind::utility, engine::EffectKind::delay}) {
        REQUIRE(rig.chain.add_effect(target, kind).empty());
    }
    const auto before = rig.track().devices;
    const engine::DeviceId instrument = engine::id_of(before.at(0));
    const engine::DeviceId utility = engine::id_of(before.at(1));
    const engine::DeviceId delay = engine::id_of(before.at(2));
    CHECK_FALSE(rig.chain.stack_selected(target).empty()); // none is

    // One alone; from there to another, either way; and none again.
    rig.chain.select_device(delay, false);
    CHECK(rig.view().selected == std::vector{delay});
    rig.chain.select_device(instrument, true);
    CHECK(rig.view().selected == std::vector{instrument, utility, delay});
    rig.chain.select_device(utility, true);
    CHECK(rig.view().selected == std::vector{utility, delay});
    rig.chain.select_device(utility, false);
    rig.chain.select_device(utility, false);
    CHECK(rig.view().selected.empty());

    rig.chain.select_device(instrument, false);
    rig.chain.select_device(utility, true);
    REQUIRE(rig.chain.stack_selected(target).empty());
    auto view = rig.view();
    REQUIRE(view.instrument_stack);
    REQUIRE(view.effects.size() == 1);
    CHECK(view.effects[0].id == delay);
    const engine::DeviceId stack = view.instrument_stack->id;
    CHECK(view.selected == std::vector{stack});
    // What is selected here is not in the Layer.
    rig.chain.show_layer(view.instrument_stack->layers.at(0));
    CHECK(rig.view().selected.empty());
    CHECK(rig.view().instrument);
    CHECK(rig.view().effects.size() == 1);
    rig.chain.show_layer({});

    // One step back, and forth.
    rig.session.history().undo();
    CHECK(rig.track().devices == before);
    rig.session.history().redo();

    REQUIRE(rig.chain.add_layer(target, stack).empty());
    CHECK_FALSE(rig.chain.unstack(target, stack).empty()); // two Layers
    REQUIRE(rig.chain.remove_layer(rig.view().target, rig.view().target.layer).empty());
    rig.chain.show_layer({});
    REQUIRE(rig.chain.unstack(target, stack).empty());
    CHECK(rig.track().devices == before);
    CHECK_FALSE(rig.chain.unstack(target, stack).empty()); // it is gone
}
