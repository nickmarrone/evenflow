// SPDX-License-Identifier: AGPL-3.0-or-later

// Copy, Paste and Duplicate through the window's models, with the state of the plugins in
// what is copied (PRJ-42, PRJ-13). The Sandbox is the real program and the plugin the
// repo's recorder effect.

#include "../plugins/plugin_state_support.hpp"
#include "plugin_test_support.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/clipboard.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test::plugin_state::gain_of;
using evenflow::test_plugins::Kind;

namespace {

constexpr std::uint32_t block = 64;

// The first track with the effect, its gain turned down.
struct Rig {
    TempFolder files;
    engine::Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    Clipboard clipboard{session, engine, chain};
    std::vector<std::vector<float>> storage{2, std::vector<float>(block)};
    std::vector<float*> outputs{storage[0].data(), storage[1].data()};
    engine::DeviceId effect{};

    Rig()
    {
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {found_plugin(Kind::recorder_effect)},
                                      .wait = std::chrono::seconds(10),
                                      .loading = engine::PluginLoading::blocking});
        engine.prepare({.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2});
        session.grid().select_track(0);
        session.editor().edit("Add", [&] {
            effect = project().add_plugin_effect(project().tracks()[0].id,
                                                 found_plugin(Kind::recorder_effect));
        });
        set_gain(effect, -9.0);
    }
    ~Rig() { engine.release(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    engine::Project& project() { return session.project(); }
    void set_gain(engine::DeviceId device, double value)
    {
        REQUIRE(engine.plugins().set_parameter(device, tp::param_gain, value));
        engine.process({.inputs = {}, .outputs = outputs, .frames = block});
    }
    double gain(engine::DeviceId device) { return gain_of(engine, device); }
    std::vector<engine::DeviceId> plugins() { return engine::plugin_devices(project()); }
};

} // namespace

TEST_CASE("A pasted plugin has the state it had when it was copied", "[app][plugins][PRJ-42]")
{
    Rig rig;
    CHECK(rig.clipboard.holds().empty());
    CHECK_FALSE(rig.clipboard.paste().empty());
    CHECK_FALSE(rig.clipboard.copy_devices().empty()); // nothing is selected
    rig.chain.select_device(rig.effect, false);
    REQUIRE(rig.clipboard.copy_devices().empty());
    CHECK(rig.clipboard.holds() == "Device");

    // What is copied neither changes with the original nor goes with it.
    rig.set_gain(rig.effect, 3.0);
    REQUIRE(rig.chain.remove_effect(rig.chain.view().target, rig.effect).empty());
    REQUIRE(rig.clipboard.paste().empty());
    REQUIRE(rig.plugins().size() == 1);
    const engine::DeviceId first = rig.plugins()[0];
    CHECK(first != rig.effect);
    CHECK(rig.gain(first) == -9.0);
    CHECK(rig.chain.view().selected == std::vector{first});

    // One step; and again, after the one pasted, each its own.
    REQUIRE(rig.clipboard.paste().empty());
    REQUIRE(rig.plugins().size() == 2);
    rig.set_gain(first, 0.0);
    CHECK(rig.gain(rig.plugins()[1]) == -9.0);
    CHECK(rig.session.history().undo_name() == "Paste Device");
    rig.session.undo();
    CHECK(rig.plugins() == std::vector{first});
    rig.session.redo();
    CHECK(rig.gain(rig.plugins()[1]) == -9.0);

    // On another track, and on Main.
    rig.session.grid().select_main();
    REQUIRE(rig.clipboard.paste().empty());
    CHECK(rig.project().main().effects().size() == 1);
    CHECK(rig.gain(rig.project().main().effects()[0]->id) == -9.0);
}

TEST_CASE("Every copy of a plugin starts with its state", "[app][plugins][PRJ-42][STK-31]")
{
    Rig rig;
    const auto target = rig.chain.view().target;
    const auto check = [&rig](std::size_t count) {
        const auto plugins = rig.plugins();
        REQUIRE(plugins.size() == count);
        for (const engine::DeviceId plugin : plugins) {
            CHECK(rig.gain(plugin) == -9.0);
        }
    };
    SECTION("a duplicated track")
    {
        (void)rig.session.grid().duplicate_track(0);
        check(2);
        CHECK(rig.session.grid().duplicate_selection());
        check(3);
    }
    SECTION("a pasted track")
    {
        REQUIRE(rig.clipboard.copy_tracks().empty());
        CHECK(rig.clipboard.holds() == "Track");
        REQUIRE(rig.clipboard.paste().empty());
        check(2);
        CHECK(rig.project().tracks()[1].name == rig.project().tracks()[0].name + " copy");
        CHECK(rig.session.grid().selection().track == 1);
        rig.session.undo();
        check(1);
    }
    SECTION("duplicated devices")
    {
        rig.chain.select_device(rig.effect, false);
        REQUIRE(rig.chain.duplicate_selected(target).empty());
        check(2);
    }
    SECTION("devices deleted, as one step")
    {
        rig.chain.select_device(rig.effect, false);
        REQUIRE(rig.chain.duplicate_selected(target).empty()); // which selects the copy
        rig.chain.select_device(rig.effect, false);
        rig.chain.select_device(rig.chain.view().effects.back().id, true);
        const std::size_t steps = rig.session.history().size();
        REQUIRE(rig.chain.remove_selected(target).empty());
        CHECK(rig.chain.view().effects.empty());
        CHECK(rig.session.history().undo_name() == "Remove Devices");
        CHECK(rig.session.history().size() == steps + 1);
        CHECK_FALSE(rig.chain.remove_selected(target).empty()); // nothing is selected
        rig.session.undo();
        check(2);
    }
    SECTION("a Stack, a Layer of it, and that Layer pasted")
    {
        rig.chain.select_device(rig.effect, false);
        REQUIRE(rig.chain.stack_selected(target).empty());
        const auto stack = rig.chain.view().effects.front();
        REQUIRE(rig.chain.duplicate_stack(target, stack.id).empty());
        check(2);
        REQUIRE(rig.chain.duplicate_layer(target, stack.layers.front()).empty());
        check(3);
        REQUIRE(rig.clipboard.copy_layer(stack.layers.front()).empty());
        CHECK(rig.clipboard.holds() == "Layer");
        REQUIRE(rig.clipboard.paste().empty());
        check(4);
        // Shown, and only within a Stack.
        CHECK(rig.chain.view().stack->layers.size() == 3);
        rig.chain.show_layer({});
        CHECK_FALSE(rig.clipboard.paste().empty());
    }
}

TEST_CASE("A pasted clip brings its groove, which may be gone by then", "[app][PRJ-56][PRJ-42][GRV-3]")
{
    Rig rig;
    const std::size_t at = rig.session.grid().add_midi_track();
    const engine::TrackId keys = rig.project().tracks()[at].id;
    const engine::Groove swing{.name = "Mine", .steps = {{}, {.move = 5'000}}};
    engine::GrooveId groove{};
    REQUIRE(rig.session.editor().edit("Clip", [&] {
        const engine::ClipId clip = rig.project().create_midi_clip(keys, 0).id;
        groove = rig.project().add_groove(swing);
        rig.project().set_clip_groove(clip, engine::GrooveUse{.groove = groove, .timing = 70});
    }).empty());
    rig.clipboard.copy_clips(rig.session.grid().copied(at, 0));
    REQUIRE(rig.session.editor().edit("Remove", [&] {
        rig.project().remove_groove(groove);
    }).empty());
    rig.session.grid().select_slot(at, 1);
    REQUIRE(rig.clipboard.paste().empty());
    const engine::MidiClip& pasted = *rig.project().track(keys).slots[1].clip.midi();
    REQUIRE(pasted.groove);
    CHECK(pasted.groove->timing == 70);
    REQUIRE(rig.project().groove(pasted.groove->groove) != nullptr);
    CHECK(rig.project().groove(pasted.groove->groove)->steps == swing.steps);
}

TEST_CASE("A Modulator is pasted where the chain shown is", "[app][PRJ-42][MOD-18][STK-30]")
{
    Rig rig;
    const engine::ModulatorId lfo = rig.project().add_lfo();
    REQUIRE(rig.clipboard.copy_modulator(lfo).empty());
    CHECK(rig.clipboard.holds() == "LFO");
    REQUIRE(rig.clipboard.paste().empty());
    REQUIRE(rig.clipboard.pasted_modulator());
    CHECK(rig.project().modulator_owner(*rig.clipboard.pasted_modulator())
          == engine::ModulatorOwner{rig.project().tracks()[0].id});
    REQUIRE(rig.chain.add_effect_stack(rig.chain.view().target).empty());
    REQUIRE(rig.clipboard.paste().empty());
    CHECK(rig.project().modulator_owner(*rig.clipboard.pasted_modulator()).stack
          == rig.chain.view().stack->id);
    CHECK_FALSE(rig.clipboard.copy_modulator(engine::ModulatorId{9999}).empty());
}

TEST_CASE("A device goes to its state B and back, as undo steps", "[app][plugins][DEV-1][PRJ-30]")
{
    Rig rig;
    const auto target = [&] { return rig.chain.view().target; };
    REQUIRE(rig.chain.switch_state(target(), rig.effect).empty());
    CHECK(rig.chain.view().effects[0].in_b);
    CHECK(rig.session.history().undo_name() == "Switch A/B");
    rig.set_gain(rig.effect, 3.0);
    rig.session.undo();
    CHECK_FALSE(rig.chain.view().effects[0].in_b);
    CHECK(rig.gain(rig.effect) == -9.0);
    rig.session.redo();
    CHECK(rig.gain(rig.effect) == 3.0);
    REQUIRE(rig.chain.copy_to_other_state(target(), rig.effect).empty());
    REQUIRE(rig.chain.switch_state(target(), rig.effect).empty());
    CHECK(rig.gain(rig.effect) == 3.0);

    // A built-in one, whose copying is a step too.
    REQUIRE(rig.chain.add_effect(target(), engine::EffectKind::utility).empty());
    const engine::DeviceId utility = rig.chain.view().effects[1].id;
    REQUIRE(rig.chain.switch_state(target(), utility).empty());
    CHECK(rig.chain.view().effects[1].in_b);
    REQUIRE(rig.chain.set_effect_setting(target(), utility, engine::UtilitySetting::gain, -6.0)
                .empty());
    REQUIRE(rig.chain.copy_to_other_state(target(), utility).empty());
    CHECK(rig.session.history().undo_name() == "Copy to the Other State");
    rig.session.undo();
    REQUIRE(rig.chain.switch_state(target(), utility).empty());
    CHECK(rig.project().tracks()[0].device<engine::EffectDevice>(utility)
              ->values[engine::UtilitySetting::gain]
          == 0.0);
    CHECK_FALSE(rig.chain.switch_state(target(), engine::DeviceId{9999}).empty());
}
