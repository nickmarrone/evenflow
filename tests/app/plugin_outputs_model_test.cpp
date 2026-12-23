// SPDX-License-Identifier: AGPL-3.0-or-later

// A plugin's further outputs as the Mixer and the chain show them (PLG-60..62): as
// inputs of Audio Tracks, and the command that adds a track for each. The Sandbox is the
// real program and the plugin the repo's instrument with three outputs.

#include "plugin_test_support.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/plugin_outputs.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test_plugins::Kind;
using namespace std::chrono_literals;

namespace {

constexpr AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

// The app's models over an engine, with the instrument on a MIDI Track called Synth,
// between the Audio Track a new Project has and another, After.
struct Rig {
    TempFolder files;
    Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    OfflineRenderer renderer{hosted(), stereo};
    TrackId synth{};
    DeviceId device{};

    Rig()
    {
        PluginScanResult result;
        result.report.plugins = {found_plugin(Kind::several_outputs),
                                 found_plugin(Kind::recorder_effect)};
        catalog.scan_done(result);
        while (project().tracks().size() > 1) {
            project().remove_track(project().tracks().back().id);
        }
        const std::size_t at = session.grid().add_midi_track("Synth");
        synth = project().tracks()[at].id;
        session.grid().select_track(at);
        const PluginInfo plugin = found_plugin(Kind::several_outputs);
        REQUIRE(chain
                    .choose_instrument(chain.view().target,
                                       {plugin.format, plugin.id, plugin.name, {}})
                    .empty());
        device = chain.view().instrument_device;
        (void)session.grid().add_audio_track("After");
    }

    Project& project() { return session.project(); }
    MixerModel& mixer() { return session.mixer(); }
    std::size_t at(TrackId track) { return mixer().track_position(track).value(); }
    std::vector<std::string> names()
    {
        std::vector<std::string> found;
        for (const Track& track : project().tracks()) {
            found.push_back(track.name);
        }
        return found;
    }

private:
    Engine& hosted()
    {
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {found_plugin(Kind::several_outputs),
                                                  found_plugin(Kind::recorder_effect)},
                                      .wait = 250ms,
                                      .loading = PluginLoading::blocking});
        return engine;
    }
};

} // namespace

TEST_CASE("An output without a name goes by its place", "[app][PLG-60]")
{
    CHECK(output_name({"Low", ""}, 1) == "Low");
    CHECK(output_name({"Low", ""}, 2) == "Output 3");
    CHECK(output_name({}, 1) == "Output 2");
}

TEST_CASE("An Audio Track's strip chooses a plugin's further output as its input",
          "[app][PLG-60][TRK-23][test_plugins]")
{
    Rig rig;
    const TrackId taker = rig.project().tracks().back().id;
    const std::size_t at = rig.at(taker);

    auto offered = rig.mixer().input_tracks(at);
    REQUIRE(offered.size() == 4);
    CHECK(offered[1].name == "Synth");
    CHECK_FALSE(offered[1].output);
    CHECK(offered[2].name == "Synth: Low");
    CHECK(offered[2].id == rig.synth);
    CHECK(offered[2].output == PluginOutput{rig.device, 1});
    CHECK(offered[3].name == "Synth: High");
    CHECK(offered[3].output == PluginOutput{rig.device, 2});

    rig.mixer().set_input(at, rig.synth, PluginOutput{rig.device, 2});
    auto input = rig.mixer().strip(at).input.value();
    CHECK(input.chosen.output == PluginOutput{rig.device, 2});
    CHECK(input.from == "Synth: High");
    CHECK(rig.session.history().undo_name() == "Change Input");

    // One that the plugin does not say it has, as while it is not loaded, is still shown.
    rig.project().set_track_input(taker, rig.synth, PluginOutput{rig.device, 7});
    CHECK(rig.mixer().strip(at).input->from == "Synth: Output 8");
    offered = rig.mixer().input_tracks(at);
    REQUIRE(offered.size() == 5);
    CHECK(offered[4].output == PluginOutput{rig.device, 7});

    // One that would close a loop says so, and is not taken.
    const TrackId first = rig.project().tracks().front().id;
    const DeviceId effect =
        rig.project().add_plugin_effect(first, found_plugin(Kind::recorder_effect));
    rig.project().set_track_input(taker, first, PluginOutput{effect, 1});
    CHECK(rig.mixer().input_tracks(at)[1].output == PluginOutput{effect, 1});
    rig.mixer().set_input(at, std::nullopt, TapPoint::after_effects);
    rig.project().set_track_output(taker, AudioOutput::to_track(first));
    CHECK(rig.mixer().input_tracks(at)[0].loop == "Audio 1 > After > Audio 1");
    rig.mixer().set_input(at, first, PluginOutput{effect, 1});
    CHECK_FALSE(rig.mixer().strip(at).input->chosen.track);
    rig.project().set_track_output(taker, {});

    // Nor is one whose plugin went away while it was offered.
    rig.project().remove_instrument(rig.synth);
    rig.mixer().set_input(at, rig.synth, PluginOutput{rig.device, 1});
    CHECK_FALSE(rig.mixer().strip(at).input->chosen.track);
}

TEST_CASE("Add tracks for outputs adds one for each that has none, in one undo step",
          "[app][PLG-61][PLG-62][PRJ-30][test_plugins]")
{
    Rig rig;
    const auto outputs = [&rig] { return rig.chain.view().instrument_outputs; };
    const ChainModel::Target target = rig.chain.view().target;
    const std::vector<std::string> before = rig.names();
    CHECK(outputs().count == 2);
    CHECK(outputs().untaken == 2);
    using Output = ChainModel::OutputsView::Output;
    CHECK(outputs().each == std::vector<Output>{{"Low", ""}, {"High", ""}});

    REQUIRE(rig.chain.add_output_tracks(target, rig.device).empty());
    auto wanted = before;
    wanted.insert(wanted.begin() + 2, {"Low", "High"});
    CHECK(rig.names() == wanted);
    CHECK(outputs().untaken == 0);
    CHECK(outputs().each == std::vector<Output>{{"Low", "Low"}, {"High", "High"}});
    const Track& low = rig.project().tracks()[2];
    CHECK(low.kind == TrackKind::audio);
    CHECK(low.audio_input.track == rig.synth);
    CHECK(low.audio_input.output == PluginOutput{rig.device, 1});
    CHECK(rig.project().tracks()[3].audio_input.output == PluginOutput{rig.device, 2});
    // Nothing is left to add.
    CHECK_FALSE(rig.chain.add_output_tracks(target, rig.device).empty());
    CHECK(rig.names() == wanted);

    CHECK(rig.session.history().undo_name() == "Add Tracks for Outputs");
    rig.session.undo();
    CHECK(rig.names() == before);
    CHECK(outputs().untaken == 2);
    rig.session.redo();
    CHECK(rig.names() == wanted);

    // Saved and opened again, they take what they took.
    rig.session.save_as(rig.files.path() / "Song");
    rig.session.open(rig.files.path() / "Song");
    CHECK(rig.project().tracks()[3].audio_input.output == PluginOutput{rig.device, 2});

    // Only the one that has none gets a track.
    rig.session.grid().select_track(1);
    rig.project().remove_track(rig.project().tracks()[2].id);
    CHECK(outputs().untaken == 1);
    REQUIRE(rig.chain.add_output_tracks(rig.chain.view().target, rig.device).empty());
    CHECK(rig.names() == wanted);
}

TEST_CASE("The tracks for a plugin's outputs go into the Group its track is in",
          "[app][PLG-61][GRP-1][test_plugins]")
{
    Rig rig;
    const TrackId group = rig.project().group_tracks({rig.synth}, "Keys");
    rig.session.grid().select_track(rig.at(rig.synth));
    REQUIRE(rig.chain.add_output_tracks(rig.chain.view().target, rig.device).empty());
    const std::size_t at = rig.at(rig.synth);
    REQUIRE(rig.project().tracks().size() == at + 4);
    CHECK(rig.project().tracks()[at + 1].group == group);
    CHECK(rig.project().tracks()[at + 2].group == group);
    CHECK(rig.project().tracks()[at + 3].name == "After");
}

TEST_CASE("A plugin with one output has none to add a track for", "[app][PLG-62][test_plugins]")
{
    Rig rig;
    const PluginInfo plugin = found_plugin(Kind::recorder_effect);
    const ChainModel::Target target = rig.chain.view().target;
    REQUIRE(
        rig.chain.add_effect(target, {plugin.format, plugin.id, plugin.name, {}}).empty());
    CHECK(rig.chain.view().effects.at(0).outputs.count == 0);
    CHECK_FALSE(rig.chain.add_output_tracks(target, rig.chain.view().effects.at(0).id).empty());
}
