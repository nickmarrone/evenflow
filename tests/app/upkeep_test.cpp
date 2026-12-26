// SPDX-License-Identifier: AGPL-3.0-or-later

// The app's regular work, with no window: plugins that load in the background
// come into play, and the status follows the engine and the open Project.

#include "../engine/wav_writer.hpp"
#include "plugin_test_support.hpp"
#include "../support/device.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/app/upkeep.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test::wait_until;
using evenflow::test_plugins::Kind;
using evenflow::test::set_midi_inputs;
namespace fs = std::filesystem;

namespace {

constexpr AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

struct Rig {
    TempFolder files;
    Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    StatusModel status;
    Upkeep upkeep{engine, session, status};

    // Saves a Project whose MIDI Track plays the recorder instrument.
    fs::path save_song()
    {
        Project project{files.path() / "scratch", 4};
        const TrackId track = project.add_midi_track("Keys");
        (void)project.set_instrument(track, found_plugin(Kind::recorder_instrument));
        const fs::path folder = files.path() / "Song";
        save_project_as(project, folder);
        return folder;
    }
    void run_blocks() { (void)render_offline(engine, stereo, 640); }
    [[nodiscard]] std::ptrdiff_t listed(ProblemKind kind) const
    {
        return std::ranges::count(status.entries(), kind,
                                  [](const StatusModel::Entry& e) { return e.problem.kind; });
    }
    // All but the dropouts, of which a busy computer may have some.
    [[nodiscard]] std::ptrdiff_t all_listed() const
    {
        return std::ssize(status.entries()) - listed(ProblemKind::dropouts);
    }
};

} // namespace

TEST_CASE("The status says what the engine reports, with nothing on screen", "[app][UI-22]")
{
    Rig rig;
    rig.engine.request_test_problem();
    rig.run_blocks();
    CHECK(rig.status.entries().empty());
    rig.upkeep.tick();
    CHECK(rig.listed(ProblemKind::test) == 1);
    rig.upkeep.tick();
    REQUIRE(rig.listed(ProblemKind::test) == 1);
    CHECK(rig.status.entries()[0].count == 1);
}

TEST_CASE("The status names the Returns of a loop that grew without end",
          "[app][SEND-6][SIG-5][UI-22]")
{
    Rig rig;
    Project& project = rig.session.project();
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = project.add_audio_track("Drums");
    const TrackId echo = project.add_return("Echo");
    const auto file = rig.files.write(
        "hit.wav", evenflow::test::float_wav_file(48000, {std::vector<float>(4800, 0.5f)}));
    const auto clip = project.import_audio_clip(track, 0, file).id;
    const DeviceId utility = project.add_device(echo, EffectDevice::of(EffectKind::utility));
    project.set_effect_setting(echo, utility, UtilitySetting::gain, 24.0);
    for (const TrackId from : {track, echo}) {
        project.set_send_level(from, echo, 0.0);
    }
    OfflineRenderer renderer(rig.engine, stereo);
    rig.engine.update(project);
    REQUIRE(rig.engine.launch_clip(track, clip));
    (void)renderer.render(std::size_t{20} * 64);
    rig.upkeep.tick();
    REQUIRE(rig.listed(ProblemKind::broken_loop) == 1);
    CHECK(rig.all_listed() == 1);
    CHECK(rig.status.entries()[0].message
          == "The Send from Echo to itself grew without end: it was silenced and reset");
}

TEST_CASE("Audio device trouble outlives the Project, whose own problems leave with it",
          "[app][IO-1][UI-22]")
{
    Rig rig;
    const fs::path song = rig.save_song();
    rig.status.report({ProblemKind::audio_device, 0, 0}, "No audio: device busy");
    rig.session.open(song);
    rig.run_blocks();
    rig.upkeep.tick();
    CHECK(rig.listed(ProblemKind::audio_device) == 1);
    // Reported while the new Project was opened, so it is the new one's.
    CHECK(rig.listed(ProblemKind::missing_plugin) == 1);

    Project other{rig.files.path() / "other scratch", 4};
    (void)other.add_audio_track("Audio");
    save_project_as(other, rig.files.path() / "Other");
    rig.session.open(rig.files.path() / "Other");
    rig.run_blocks();
    rig.upkeep.tick();
    CHECK(rig.listed(ProblemKind::missing_plugin) == 0);
    REQUIRE(rig.all_listed() == 1);
    CHECK(rig.status.entries()[0].message == "No audio: device busy");
}

TEST_CASE("A plugin loaded in the background comes into play without the Grid",
          "[app][plugins][PLG-13]")
{
    Rig rig;
    rig.engine.plugins().set_hosting({.sandbox = evenflow::test::real_programs().sandbox,
                                      .plugins = {found_plugin(Kind::recorder_instrument)},
                                      .wait = std::chrono::seconds(10),
                                      .loading = PluginLoading::background});
    rig.engine.prepare(stereo);
    rig.session.open(rig.save_song());
    REQUIRE(rig.engine.plugins().loading_devices().size() == 1);
    CHECK(wait_until([&] {
        rig.upkeep.tick();
        return rig.engine.plugins().loading_devices().empty();
    }));
    CHECK(rig.engine.plugins().missing().empty());
    rig.engine.release();
}

TEST_CASE("The status lists a lost clock until it comes again", "[app][SYNC-13][UI-22]")
{
    Rig rig;
    LoopbackDevice device(rig.engine, AudioFormat{.sample_rate = 48000.0,
                                                  .max_block_frames = 64,
                                                  .output_channels = 2,
                                                  .midi_input_ports = 1});
    set_midi_inputs(rig.engine, {{.name = "In", .sync = true}});
    device.start();
    rig.engine.update(rig.session.project());
    const auto clocks = [&](int count) {
        for (int n = 0; n < count; ++n) {
            device.send_midi(0, device.frames_run(), MidiMessage::clock());
            device.step(1000);
        }
    };
    device.send_midi(0, 0, MidiMessage::start());
    clocks(48);
    rig.upkeep.tick();
    REQUIRE(rig.engine.transport().state().playing);
    CHECK(rig.all_listed() == 0);

    device.step(49'000);
    rig.upkeep.tick();
    CHECK(rig.listed(ProblemKind::lost_sync) == 1);
    rig.upkeep.tick();
    CHECK(rig.listed(ProblemKind::lost_sync) == 1);

    SECTION("the clock comes again")
    {
        clocks(48);
    }
    SECTION("the transport stops")
    {
        REQUIRE(rig.engine.transport().stop());
        device.step(64);
    }
    rig.upkeep.tick();
    CHECK(rig.all_listed() == 0);
    device.stop();
}
