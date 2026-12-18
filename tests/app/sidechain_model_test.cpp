// SPDX-License-Identifier: AGPL-3.0-or-later

// A plugin's sidechain as the chain shows it (SIDE-1..6): what it listens to, where, how
// loud, and listening to that. The Sandbox is the real program and the plugin the repo's
// effect with a sidechain.

#include "plugin_test_support.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <limits>
#include <string>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test_plugins::Kind;
using namespace std::chrono_literals;

namespace {

constexpr AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

// The app's models over an engine, with the effect on the Audio Track called Bass, and
// another track, Kick.
struct Rig {
    TempFolder files;
    Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    OfflineRenderer renderer{hosted(), stereo};
    TrackId bass{};
    TrackId kick{};
    ChainModel::Target target;
    DeviceId device{};

    Rig()
    {
        PluginScanResult result;
        result.report.plugins = {found_plugin(Kind::sidechain),
                                 found_plugin(Kind::recorder_effect)};
        catalog.scan_done(result);
        const std::size_t at = session.grid().add_audio_track("Bass");
        bass = project().tracks()[at].id;
        kick = project().tracks()[session.grid().add_audio_track("Kick")].id;
        session.grid().select_track(session.mixer().track_position(bass).value());
        target = chain.view().target;
        add(Kind::sidechain);
        device = chain.view().effects.at(0).id;
    }

    Project& project() { return session.project(); }
    void add(Kind kind)
    {
        const PluginInfo plugin = found_plugin(kind);
        REQUIRE(chain.add_effect(target, {plugin.format, plugin.id, plugin.name, {}}).empty());
    }
    ChainModel::SidechainView shown() { return chain.view().effects.at(0).sidechain; }
    // Once the engine plays what has been edited.
    bool shown_late()
    {
        (void)renderer.render(stereo.max_block_frames);
        return shown().late;
    }

private:
    Engine& hosted()
    {
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {found_plugin(Kind::sidechain),
                                                  found_plugin(Kind::recorder_effect)},
                                      .wait = 250ms,
                                      .loading = PluginLoading::blocking});
        return engine;
    }
};

} // namespace

TEST_CASE("A plugin shows what it listens to, and the settings are undo steps",
          "[app][SIDE-1][SIDE-2][SIDE-3][PRJ-30][test_plugins]")
{
    Rig rig;
    rig.add(Kind::recorder_effect);
    CHECK_FALSE(rig.chain.view().effects.at(1).sidechain.shown);
    CHECK(rig.shown().shown);
    CHECK_FALSE(rig.shown().source);
    CHECK(rig.shown().tap == TapPoint::after_effects);
    CHECK(rig.shown().gain == 0.0);
    CHECK(rig.chain.sidechain_tracks().size() == rig.project().tracks().size());

    REQUIRE(rig.chain.set_sidechain_source(rig.target, rig.device, rig.kick).empty());
    CHECK(rig.shown().source == rig.kick);
    CHECK(rig.shown().track == "Kick");
    REQUIRE(rig.chain.set_sidechain_tap(rig.target, rig.device, TapPoint::after_strip).empty());
    CHECK(rig.shown().tap == TapPoint::after_strip);

    const ControlSpec control = ChainModel::sidechain_gain_control();
    CHECK(control.max == 24.0);
    CHECK(control.default_value == 0.0);
    REQUIRE(rig.chain.set_sidechain_gain(rig.target, rig.device, 30.0).empty());
    CHECK(rig.shown().gain == Catch::Approx(24.0));
    REQUIRE(rig.chain.set_sidechain_gain(rig.target, rig.device, control.min).empty());
    const auto* const plugin = rig.project().track(rig.bass).device<PluginDevice>(rig.device);
    REQUIRE(plugin != nullptr);
    CHECK(plugin->sidechain.gain_db == -std::numeric_limits<double>::infinity());
    CHECK(rig.shown().gain == control.min);

    rig.session.editor().undo();
    CHECK(rig.shown().gain == Catch::Approx(24.0));
    rig.session.editor().undo();
    rig.session.editor().undo();
    CHECK(rig.shown().tap == TapPoint::after_effects);
    rig.session.editor().undo();
    CHECK_FALSE(rig.shown().source);
}

TEST_CASE("Listen is on for one device, is no undo step and ends with its source",
          "[app][SIDE-4][test_plugins]")
{
    Rig rig;
    rig.add(Kind::sidechain);
    const DeviceId second = rig.chain.view().effects.at(1).id;
    const auto listens = [&rig](std::size_t n) {
        return rig.chain.view().effects.at(n).sidechain.listening;
    };
    CHECK_FALSE(rig.chain.listen_to_sidechain(rig.target, rig.device, true).empty());
    REQUIRE(rig.chain.set_sidechain_source(rig.target, rig.device, rig.kick).empty());
    REQUIRE(rig.chain.set_sidechain_source(rig.target, second, rig.kick).empty());
    const std::string step = rig.session.editor().history().undo_name();

    REQUIRE(rig.chain.listen_to_sidechain(rig.target, rig.device, true).empty());
    CHECK(listens(0));
    REQUIRE(rig.chain.listen_to_sidechain(rig.target, second, true).empty());
    CHECK_FALSE(listens(0));
    CHECK(listens(1));
    // Not this one's to switch off.
    REQUIRE(rig.chain.listen_to_sidechain(rig.target, rig.device, false).empty());
    CHECK(listens(1));
    CHECK(rig.session.editor().history().undo_name() == step);

    REQUIRE(rig.chain.set_sidechain_source(rig.target, second, std::nullopt).empty());
    REQUIRE(rig.chain.set_sidechain_source(rig.target, second, rig.kick).empty());
    CHECK_FALSE(listens(1));

    REQUIRE(rig.chain.listen_to_sidechain(rig.target, second, true).empty());
    rig.session.start_new(rig.files.path() / "Another");
    CHECK(rig.engine.sidechain_listened_to() == DeviceId{});
}

TEST_CASE("A sidechain that closes a loop is shown as late, and a deleted source as none",
          "[app][SIDE-5][SIDE-6][test_plugins]")
{
    Rig rig;
    REQUIRE(rig.chain.set_sidechain_source(rig.target, rig.device, rig.bass).empty());
    CHECK(rig.shown_late());
    REQUIRE(rig.chain.set_sidechain_tap(rig.target, rig.device, TapPoint::before_effects).empty());
    CHECK_FALSE(rig.shown_late());

    REQUIRE(rig.chain.set_sidechain_source(rig.target, rig.device, rig.kick).empty());
    CHECK_FALSE(rig.shown_late());
    const std::size_t at = rig.session.mixer().track_position(rig.kick).value();
    rig.session.grid().remove_track(at);
    CHECK_FALSE(rig.shown().source);
    rig.session.editor().undo();
    CHECK(rig.shown().source == rig.kick);
}

TEST_CASE("A compressor and a filter show a sidechain as a plugin does, and no other effect",
          "[app][SIDE-1][SIDE-2][SIDE-4][CMP-6][FLT-4]")
{
    Rig rig;
    REQUIRE(rig.chain.add_effect(rig.target, EffectKind::compressor).empty());
    REQUIRE(rig.chain.add_effect(rig.target, EffectKind::filter).empty());
    REQUIRE(rig.chain.add_effect(rig.target, EffectKind::utility).empty());
    const auto effects = rig.chain.view().effects;
    REQUIRE(effects.size() == 4);
    const DeviceId compressor = effects[1].id;
    const DeviceId utility = effects[3].id;
    CHECK(effects[1].sidechain.shown);
    CHECK(effects[2].sidechain.shown);
    CHECK_FALSE(effects[3].sidechain.shown);

    CHECK_FALSE(rig.chain.listen_to_sidechain(rig.target, compressor, true).empty());
    REQUIRE(rig.chain.set_sidechain_source(rig.target, compressor, rig.kick).empty());
    REQUIRE(rig.chain.set_sidechain_tap(rig.target, compressor, TapPoint::before_effects)
                .empty());
    REQUIRE(rig.chain.set_sidechain_gain(rig.target, compressor, -6.0).empty());
    const ChainModel::SidechainView shown = rig.chain.view().effects[1].sidechain;
    CHECK(shown.source == rig.kick);
    CHECK(shown.track == "Kick");
    CHECK(shown.tap == TapPoint::before_effects);
    CHECK(shown.gain == Catch::Approx(-6.0));
    CHECK(rig.session.editor().history().undo_name() == "Change Sidechain Gain");

    REQUIRE(rig.chain.listen_to_sidechain(rig.target, compressor, true).empty());
    CHECK(rig.chain.view().effects[1].sidechain.listening);
    REQUIRE(rig.chain.set_sidechain_source(rig.target, compressor, std::nullopt).empty());
    CHECK(rig.engine.sidechain_listened_to() == DeviceId{});

    CHECK_FALSE(rig.chain.set_sidechain_source(rig.target, utility, rig.kick).empty());
    CHECK_FALSE(rig.chain.listen_to_sidechain(rig.target, utility, true).empty());
}
