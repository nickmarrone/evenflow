// SPDX-License-Identifier: AGPL-3.0-or-later

// Instrument Stacks in the chain area (STK-1), and turning the devices selected into a
// Stack and back (STK-2). How they sound is in
// tests/plugins/instrument_stack_playback_test.cpp.

#include <cmath>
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

TEST_CASE("The zones of a Layer are set end by end, and stay zones", "[app][STK-20][STK-21][UI-33]")
{
    Rig rig;
    REQUIRE(rig.chain.add_instrument_stack(rig.view().target).empty());
    const auto target = rig.view().target;
    const auto zones = [&] { return rig.view().stack->layers.at(0).zones; };
    const auto set = [&](ZoneKind kind, ZonePart part, double value, Gesture gesture = {}) {
        return rig.chain.set_layer_zone(
            target, target.layer, kind,
            ChainModel::with_zone_part(
                ChainModel::zone_of(rig.view().stack->layers.at(0), kind), kind, part, value),
            gesture);
    };
    CHECK(rig.view().stack->has_note_zones);
    CHECK(zones() == engine::NoteZones{});

    REQUIRE(set(ZoneKind::keys, ZonePart::low, 48).empty());
    REQUIRE(set(ZoneKind::keys, ZonePart::high, 72).empty());
    REQUIRE(set(ZoneKind::keys, ZonePart::fade_low, 12).empty());
    REQUIRE(set(ZoneKind::keys, ZonePart::fade_high, 99).empty()); // more than there is
    CHECK(zones().keys == engine::NoteZone{.low = 48, .high = 72, .fade_low = 12, .fade_high = 24});
    // An end stops at the other, and takes the fades with it.
    REQUIRE(set(ZoneKind::keys, ZonePart::low, 64).empty());
    CHECK(zones().keys == engine::NoteZone{.low = 64, .high = 72, .fade_low = 8, .fade_high = 8});
    REQUIRE(set(ZoneKind::keys, ZonePart::high, 3).empty());
    CHECK(zones().keys == engine::NoteZone{.low = 64, .high = 64});
    REQUIRE(set(ZoneKind::velocities, ZonePart::low, 0).empty());
    CHECK(zones().velocities.low == 1);

    // What is set does so for each value the controls give.
    for (const ZoneKind kind : {ZoneKind::keys, ZoneKind::velocities, ZoneKind::selector}) {
        for (const ZonePart part :
             {ZonePart::low, ZonePart::high, ZonePart::fade_low, ZonePart::fade_high}) {
            const ControlSpec control = ChainModel::zone_control(kind, part);
            CHECK(control.default_value
                  == ChainModel::zone_value(ChainModel::zone_of({}, kind), part));
            for (const double value : {control.min, control.max}) {
                CHECK(set(kind, part, value).empty());
            }
        }
    }

    // The edits of a drag are one step.
    REQUIRE(set(ZoneKind::velocities, ZonePart::low, 1).empty());
    const auto before = zones();
    const Gesture drag = Gesture::start();
    REQUIRE(set(ZoneKind::velocities, ZonePart::high, 100, drag).empty());
    REQUIRE(set(ZoneKind::velocities, ZonePart::high, 90, drag).empty());
    CHECK(zones().velocities.high == 90);
    rig.session.history().undo();
    CHECK(zones() == before);

    CHECK_FALSE(rig.chain.set_layer_zone(target, target.layer, ZoneKind::keys,
                                         {.low = 5, .high = 4}).empty());
    CHECK_FALSE(rig.chain.set_layer_zone(target, engine::LayerId{999}, ZoneKind::keys, {}).empty());
    REQUIRE(rig.chain.add_effect_stack(target).empty());
    const auto inner = rig.view().target;
    CHECK_FALSE(rig.view().stack->has_note_zones);
    CHECK_FALSE(rig.chain.set_layer_zone(inner, inner.layer, ZoneKind::keys, {}).empty());
    CHECK(zones() == engine::NoteZones{});
}

TEST_CASE("A Stack's Layer Selector and its zones are set, and the zones spread",
          "[app][STK-22][STK-26][UI-33][MOD-5]")
{
    Rig rig;
    REQUIRE(rig.chain.add_instrument_stack(rig.view().target).empty());
    REQUIRE(rig.chain.add_effect_stack(rig.view().target).empty());
    const auto target = rig.view().target;
    const engine::DeviceId stack = rig.view().stack->id;
    REQUIRE(rig.chain.add_layer(target, stack).empty());
    CHECK(rig.view().stack->selector == 0);

    // A drag is one step, and whole numbers within the range are what is kept.
    const Gesture drag = Gesture::start();
    REQUIRE(rig.chain.set_layer_selector(target, stack, 40.4, drag).empty());
    REQUIRE(rig.chain.set_layer_selector(target, stack, 300.0, drag).empty());
    CHECK(rig.view().stack->selector == 127);
    rig.session.history().undo();
    CHECK(rig.view().stack->selector == 0);
    CHECK_FALSE(rig.chain.set_layer_selector(target, stack, std::nan("")).empty());
    CHECK_FALSE(rig.chain.set_layer_selector(target, engine::DeviceId{999}, 1.0).empty());

    // An Effect Stack's Layers have this kind of zone.
    const engine::NoteZone zone{.low = 10, .high = 20, .fade_low = 5, .fade_high = 5};
    const auto zone_of = [&](std::size_t n) {
        return rig.view().stack->layers.at(n).selector_zone;
    };
    const engine::LayerId first = rig.view().stack->layers.at(0).id;
    REQUIRE(rig.chain.set_layer_zone(target, first, ZoneKind::selector, zone).empty());
    CHECK(zone_of(0) == zone);
    CHECK_FALSE(rig.chain.set_layer_zone(target, first, ZoneKind::selector,
                                         {.low = 5, .high = 4}).empty());

    REQUIRE(rig.chain.spread_selector_zones(target, stack).empty());
    CHECK(zone_of(0) == engine::NoteZone{.low = 0, .high = 63});
    CHECK(zone_of(1) == engine::NoteZone{.low = 64, .high = 127});
    rig.session.history().undo();
    CHECK(zone_of(0) == zone);
    CHECK(zone_of(1) == engine::NoteZone{});
    CHECK_FALSE(rig.chain.spread_selector_zones(target, engine::DeviceId{999}).empty());
}
