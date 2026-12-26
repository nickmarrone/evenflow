// SPDX-License-Identifier: AGPL-3.0-or-later

// Main selected in the app, and the effects on it (MIX-7): its chain, its
// plugins' names, and what is shown of one that crashed. The plugins are the
// repo's recorder effect, in real Sandboxes.

#include "plugin_test_support.hpp"
#include "../plugins/process_support.hpp"
#include "../plugins/test_desktop.hpp"

#include "module_views.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/plugin_editors_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/app/upkeep.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include "common/plugin_spec.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::found_plugin;
using evenflow::test::kill_process;
using evenflow::test::TempFolder;
using evenflow::test::TestDesktop;
using evenflow::test_plugins::Kind;
namespace tp = evenflow::test_plugins;
using namespace std::chrono_literals;
using Selected = GridModel::Selection::Kind;
namespace engine = evenflow::engine;
using evenflow::test::of_kind;

namespace {

constexpr std::size_t block = 64;
constexpr AudioFormat stereo{
    .sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

// A new Project with Main selected.
struct Rig {
    TempFolder files;
    Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog,
                     [] { return DevicePorts{.cv = {{.name = "CV 1"}}}; }};

    Rig()
    {
        PluginScanResult result;
        result.report.plugins = {found_plugin(Kind::recorder_instrument),
                                 found_plugin(Kind::recorder_effect)};
        catalog.scan_done(result);
        session.grid().select_main();
    }

    DeviceId add_effect()
    {
        const PluginInfo plugin = found_plugin(Kind::recorder_effect);
        REQUIRE(chain.add_effect(chain.view().target, {plugin.format, plugin.id, plugin.name, {}})
                    .empty());
        return chain.view().effects.back().id;
    }
    [[nodiscard]] std::vector<DeviceId> effects() const
    {
        std::vector<DeviceId> ids;
        for (const ChainModel::EffectView& effect : chain.view().effects) {
            ids.push_back(effect.id);
        }
        return ids;
    }
    void play_plugins()
    {
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {found_plugin(Kind::recorder_effect)},
                                      .wait = 10s,
                                      .loading = PluginLoading::blocking});
    }
};

} // namespace

TEST_CASE("Main can be selected, and the Grid's edits leave it alone", "[app][MIX-7][UI-20]")
{
    Rig rig;
    GridModel& grid = rig.session.grid();
    CHECK(grid.selection().kind == Selected::main);
    const std::size_t tracks = grid.track_count();
    const std::uint64_t selections = grid.selections();
    CHECK_FALSE(grid.delete_selection());
    CHECK_FALSE(grid.duplicate_selection());
    CHECK_FALSE(grid.launch_selection());
    CHECK(grid.track_count() == tracks);
    CHECK(grid.selection().kind == Selected::main);
    CHECK(grid.selections() == selections);
    CHECK_FALSE(rig.session.has_unsaved_changes());

    grid.select_track(0);
    CHECK(grid.selection().kind == Selected::track);
}

TEST_CASE("Main's chain is shown while Main is selected", "[app][MIX-7][UI-4]")
{
    Rig rig;
    const ChainModel::View view = rig.chain.view();
    REQUIRE(view.shown);
    CHECK(view.target.track == main_track);
    CHECK(view.track_name == "Main");
    // Effects, and nothing else.
    CHECK(view.takes_effects);
    CHECK_FALSE(view.takes_instrument);
    CHECK_FALSE(view.takes_cv_devices);
    CHECK_FALSE(view.midi_input.shown);
    CHECK_FALSE(view.midi_output.shown);
    CHECK(view.effects.empty());

    rig.session.grid().select_track(0);
    CHECK(rig.chain.view().takes_cv_devices);
}

TEST_CASE("Effects on Main are added, moved, switched off and removed, and each can be undone",
          "[app][MIX-7][TRK-2][TRK-3][PRJ-30]")
{
    Rig rig;
    const ChainModel::Target target = rig.chain.view().target;
    const DeviceId one = rig.add_effect();
    CHECK(rig.session.has_unsaved_changes());
    const DeviceId two = rig.add_effect();
    CHECK(rig.effects() == std::vector{one, two});
    CHECK(rig.session.project().main().effects().size() == 2);

    CHECK(rig.chain.move_effect(target, two, 0).empty());
    CHECK(rig.effects() == std::vector{two, one});
    CHECK(rig.chain.set_device_enabled(target, one, false).empty());
    CHECK_FALSE(rig.chain.view().effects[1].enabled);
    CHECK(rig.chain.remove_effect(target, two).empty());
    CHECK(rig.effects() == std::vector{one});
    CHECK_FALSE(rig.chain.remove_effect(target, two).empty()); // gone: says so

    UndoHistory& history = rig.session.history();
    (void)history.undo();
    CHECK(rig.effects() == std::vector{two, one});
    (void)history.undo();
    CHECK(rig.chain.view().effects[1].enabled);
    (void)history.undo();
    CHECK(rig.effects() == std::vector{one, two});
    (void)history.undo();
    (void)history.undo();
    CHECK(rig.effects().empty());
}

TEST_CASE("A Group takes audio effects, and no Instrument or MIDI", "[app][GRP-3][TRK-2]")
{
    Rig rig;
    GridModel& grid = rig.session.grid();
    grid.select_track(grid.add_group());
    const ChainModel::View view = rig.chain.view();
    REQUIRE(view.shown);
    CHECK(view.track_name == "Group 1");
    CHECK(view.is_group);
    CHECK(view.takes_effects);
    CHECK_FALSE(view.takes_instrument);
    CHECK_FALSE(view.midi_input.shown);
    CHECK_FALSE(view.midi_output.shown);

    const DeviceId effect = rig.add_effect();
    CHECK(rig.effects() == std::vector{effect});
    const PluginInfo synth = found_plugin(Kind::recorder_instrument);
    CHECK_FALSE(rig.chain.choose_instrument(view.target, {synth.format, synth.id, synth.name, {}})
                    .empty());
    CHECK_FALSE(rig.chain.choose_pitch_gate_device(view.target).empty());
    CHECK_FALSE(rig.chain.set_midi_channel(view.target, 3).empty());
    CHECK(rig.effects() == std::vector{effect});

    grid.select_track(0);
    CHECK_FALSE(rig.chain.view().is_group);
}

TEST_CASE("What cannot go on Main is refused", "[app][MIX-7][PLG-4]")
{
    Rig rig;
    const ChainModel::Target target = rig.chain.view().target;
    const PluginInfo synth = found_plugin(Kind::recorder_instrument);
    const std::size_t steps = rig.session.history().position();
    CHECK_FALSE(
        rig.chain.choose_instrument(target, {synth.format, synth.id, synth.name, {}}).empty());
    CHECK_FALSE(rig.chain.choose_pitch_gate_device(target).empty());
    CHECK_FALSE(rig.chain.add_cv_level_device(target).empty());
    CHECK_FALSE(rig.chain.add_clock_device(target).empty());
    CHECK_FALSE(rig.chain.set_midi_channel(target, 3).empty());
    CHECK(rig.session.project().main().devices.empty());
    CHECK(rig.session.history().position() == steps);
}

TEST_CASE("A parameter of an effect on Main is mapped and named after Main",
          "[app][MIX-7][MOD-10][test_plugins][TEST-5]")
{
    Rig rig;
    rig.play_plugins();
    OfflineRenderer renderer(rig.engine, stereo);
    const DeviceId effect = rig.add_effect();
    ModulationModel modulation{rig.session, rig.engine};
    REQUIRE(modulation.add_module(modulation.view().project, engine::Lfo{}).empty());
    modulation.start_mapping(*modulation.view().selected);
    REQUIRE(modulation.click_plugin_parameter(effect, tp::param_gain).empty());
    modulation.cancel_mapping();
    const ModulationModel::View view = modulation.view();
    // Main can hold Modulators of its own (MOD-17); this one is the Project's.
    REQUIRE(view.track.has_value());
    CHECK(view.track->track == main_track);
    CHECK(of_kind<engine::Lfo>(view).size() == 1);
    REQUIRE(view.amounts.size() == 1);
    const std::string plugin = found_plugin(Kind::recorder_effect).name;
    CHECK(view.amounts[0].destination.starts_with("Main: "));
    CHECK(view.amounts[0].destination.ends_with(" (" + plugin + ")"));
}

TEST_CASE("The editor of an effect on Main opens, titled with Main",
          "[app][MIX-7][PLG-30][test_plugins][TEST-5]")
{
    TestDesktop desktop;
    const tp::ScopedEnvironment editor{tp::editor_env, "plain"};
    Rig rig;
    rig.play_plugins();
    const OfflineRenderer renderer(rig.engine, stereo);
    const DeviceId effect = rig.add_effect();
    PluginEditorsModel editors{rig.session, rig.engine.plugins()};
    CHECK(editors.open(effect) == "");
#ifdef __linux__
    CHECK(desktop.find("Main – " + found_plugin(Kind::recorder_effect).name).id != 0);
#endif
}

TEST_CASE("A crashed effect on Main is shown, listed by name and reloaded",
          "[app][MIX-7][PLG-12][UI-22][test_plugins][TEST-5]")
{
    Rig rig;
    rig.play_plugins();
    OfflineRenderer renderer(rig.engine, stereo);
    StatusModel status;
    Upkeep upkeep{rig.engine, rig.session, status};
    const DeviceId effect = rig.add_effect();
    const auto processes = rig.engine.plugins().sandbox_processes();
    REQUIRE(processes.size() == 1);
    kill_process(processes.front());
    (void)renderer.render(2 * block);
    upkeep.tick();

    using State = InstrumentStatus::State;
    CHECK(rig.chain.view().effects.at(0).status.state == State::crashed);
    // The block that waited for it was late, so there may be a dropout too.
    REQUIRE_FALSE(status.entries().empty());
    CHECK(status.worst_first()[0].message.starts_with(found_plugin(Kind::recorder_effect).name
                                                  + " crashed"));
    CHECK(rig.chain.reload_plugin(rig.chain.view().target, effect).empty());
    upkeep.tick();
    CHECK(rig.chain.view().effects.at(0).status.state == State::ready);
}
