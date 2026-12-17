// SPDX-License-Identifier: AGPL-3.0-or-later

// The effects on Main as the engine plays them (MIX-7): on the sum of the
// tracks, before Main's volume, in Sandboxes like a track's (PLG-11), with
// their latency compensated (LAT-1) and the metronome kept out of them. How the
// Project holds them is in tests/engine/main_effects_test.cpp.

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"
#include "process_support.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::kill_process;
using evenflow::test::problems_of;
using evenflow::test::same_bits;
using evenflow::test::TempFolder;
using evenflow::test::test_clip;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
// What the latent effect reports unless told otherwise.
constexpr std::size_t latency = 256;
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

PluginInfo recorder_effect(tp::Format format = tp::Format::clap)
{
    return found_plugin(tp::Kind::recorder_effect, format);
}

PluginInfo latent_effect()
{
    return found_plugin(tp::Kind::latent_effect);
}

PluginHosting hosting(std::optional<std::chrono::nanoseconds> wait = 10s,
                      SandboxMode mode = SandboxMode::shared)
{
    return PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                         .plugins = {recorder_effect(), recorder_effect(tp::Format::vst3),
                                     latent_effect()},
                         .wait = wait,
                         .loading = PluginLoading::blocking,
                         .sandbox_mode = mode};
}

// Audio Tracks each playing the same clip from their first Slot; launches take
// effect at once. Each has its own pan, so that the mix is not twice one track.
struct Session {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;
    std::filesystem::path file;

    explicit Session(const std::vector<std::vector<float>>& clip, std::size_t count = 2)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        file = sources.write("clip.wav", float_wav_file(48000, clip));
        engine.plugins().set_hosting(hosting());
        for (std::size_t n = 0; n < count; ++n) {
            tracks.push_back(project.add_audio_track("track " + std::to_string(n)));
            clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
            project.set_track_pan(tracks.back(), n % 2 == 0 ? 0.25 : -0.5);
        }
    }

    void launch_all()
    {
        for (std::size_t t = 0; t < tracks.size(); ++t) {
            REQUIRE(engine.launch_clip(tracks[t], clips[t]));
        }
    }

    // All from the start.
    RenderedChannels play(std::size_t frames, const AudioFormat& format = stereo)
    {
        OfflineRenderer renderer(engine, format);
        engine.update(project);
        launch_all();
        return renderer.render(frames);
    }
};

std::vector<std::vector<float>> constant(std::size_t frames, float value)
{
    return {std::vector<float>(frames, value), std::vector<float>(frames, value)};
}

bool silent(const std::vector<float>& samples)
{
    return std::all_of(samples.begin(), samples.end(), [](float s) { return s == 0.0f; });
}

std::vector<float> delayed(const std::vector<float>& samples, std::size_t frames)
{
    std::vector<float> late(samples.size(), 0.0f);
    std::copy(samples.begin(), samples.end() - static_cast<std::ptrdiff_t>(frames),
              late.begin() + static_cast<std::ptrdiff_t>(frames));
    return late;
}

// The largest step between two samples in a row.
float largest_step(const std::vector<float>& samples)
{
    float largest = 0.0f;
    for (std::size_t n = 1; n < samples.size(); ++n) {
        largest = std::max(largest, std::abs(samples[n] - samples[n - 1]));
    }
    return largest;
}

std::set<std::int64_t> processes(const std::filesystem::path& log)
{
    std::set<std::int64_t> pids;
    for (const auto& event : tp::events_of_kind(tp::read_recorder_log(log), "open")) {
        pids.insert(event.integer("pid"));
    }
    return pids;
}

} // namespace

TEST_CASE("An effect on Main processes the sum of the tracks within the block",
          "[engine][MIX-7][PLG-11][RT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 6 * block;
    const auto clip = test_clip(8 * block);
    const RenderedChannels dry = Session(clip).play(frames);
    REQUIRE_FALSE(silent(dry[0]));

    const tp::ScopedLog log;
    Session session(clip);
    std::size_t sandboxes = 1;
    SECTION("one effect")
    {
        const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
        (void)session.project.add_plugin_effect(main_track, recorder_effect(format));
    }
    SECTION("two effects, after one on a track in the same Sandbox")
    {
        (void)session.project.add_plugin_effect(session.tracks[0], recorder_effect());
        (void)session.project.add_plugin_effect(main_track, recorder_effect());
        (void)session.project.add_plugin_effect(main_track, recorder_effect());
    }
    SECTION("each effect in a Sandbox of its own")
    {
        session.engine.plugins().set_hosting(hosting(10s, SandboxMode::each_alone));
        (void)session.project.add_plugin_effect(session.tracks[0], recorder_effect());
        (void)session.project.add_plugin_effect(main_track, recorder_effect());
        (void)session.project.add_plugin_effect(main_track, recorder_effect());
        sandboxes = 3;
    }
    const std::size_t effects =
        session.project.main().effects().size()
        + session.project.track(session.tracks[0]).effects().size();
    const RenderedChannels wet = session.play(frames);
    // Unchanged to the bit, and not a sample late.
    CHECK(same_bits(wet[0], dry[0]));
    CHECK(same_bits(wet[1], dry[1]));
    CHECK(problems_of(session.engine).empty());
    // They did run.
    CHECK(tp::events_of_kind(tp::read_recorder_log(log.path()), "activate").size() == effects);
    CHECK(processes(log.path()).size() == sandboxes);
}

TEST_CASE("Main's effects change everything the tracks play, and nothing once switched off",
          "[engine][MIX-7][TRK-3][PLG-20][test_plugins][TEST-5]")
{
    const auto clip = test_clip(20 * block);
    const RenderedChannels dry = Session(clip).play(8 * block);
    Session session(clip);
    const DeviceId effect = session.project.add_plugin_effect(main_track, recorder_effect());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    REQUIRE(session.engine.plugins().set_parameter(effect, tp::param_gain, -6.0));
    const RenderedChannels wet = renderer.render(4 * block);
    const auto reduced = static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    for (std::size_t n = 0; n < wet[0].size(); ++n) {
        REQUIRE(wet[0][n] == Catch::Approx(dry[0][n] * reduced).margin(1e-6));
        REQUIRE(wet[1][n] == Catch::Approx(dry[1][n] * reduced).margin(1e-6));
    }

    session.project.set_device(main_track, effect, &PluginDevice::enabled, false);
    session.engine.update(session.project);
    const RenderedChannels off = renderer.render(4 * block);
    CHECK(same_bits(off[0], {dry[0].begin() + 4 * block, dry[0].end()}));
}

TEST_CASE("An effect on Main that cannot play makes Main silent, and is reported",
          "[engine][MIX-7][PLG-50][test_plugins][TEST-5]")
{
    Session session(test_clip(8 * block));
    const DeviceId device = session.project.add_plugin_effect(main_track, recorder_effect());
    // The scan found nothing.
    session.engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                       .plugins = {},
                                                       .wait = 10s,
                                                       .loading = PluginLoading::blocking});
    const RenderedChannels out = session.play(4 * block);
    CHECK(silent(out[0]));
    CHECK(silent(out[1]));
    // The tracks play on, as their meters show.
    CHECK(session.engine.track_level(session.tracks[0]).peak_left > 0.0);
    const auto problems = problems_of(session.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::missing_plugin);
    CHECK(problems[0].subject == static_cast<std::uint32_t>(device));
}

TEST_CASE("A Sandbox of Main's effects that dies is not waited for, and can be started again",
          "[engine][MIX-7][PLG-12][RT-1][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    const auto clip = test_clip(200 * block);
    Session session(clip);
    const DeviceId device = session.project.add_plugin_effect(main_track, recorder_effect());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    CHECK_FALSE(silent(renderer.render(2 * block)[0]));

    session.engine.plugins().set_hosting(hosting(30ms));
    (void)session.engine.poll_plugins();
    REQUIRE(processes(log.path()).size() == 1);
    kill_process(*processes(log.path()).begin());
    const auto start = std::chrono::steady_clock::now();
    const RenderedChannels late = renderer.render(4 * block);
    CHECK(std::chrono::steady_clock::now() - start < 2s);
    CHECK(silent(late[0]));
    const auto problems = problems_of(session.engine);
    REQUIRE_FALSE(problems.empty());
    CHECK(problems[0].kind == ProblemKind::sandbox_late);

    // The system may take a moment to end the process.
    const auto give_up = std::chrono::steady_clock::now() + 10s;
    while (!session.engine.poll_plugins()) {
        REQUIRE(std::chrono::steady_clock::now() < give_up);
        std::this_thread::sleep_for(1ms);
    }
    // Reloaded, it plays again.
    session.engine.plugins().set_hosting(hosting());
    REQUIRE(session.engine.plugins().reload({{.device = device}}));
    session.engine.update(session.project);
    CHECK_FALSE(silent(renderer.render(2 * block)[0]));
}

TEST_CASE("An edit keeps the effects on Main playing", "[engine][MIX-7][RT-2][test_plugins][TEST-5]")
{
    const auto clip = test_clip(20 * block);
    const RenderedChannels dry = Session(clip).play(8 * block);
    const tp::ScopedLog log;
    Session session(clip);
    (void)session.project.add_plugin_effect(main_track, recorder_effect());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    RenderedChannels wet = renderer.render(4 * block);
    (void)session.project.add_audio_track("another");
    session.engine.update(session.project);
    const RenderedChannels rest = renderer.render(4 * block);
    wet[0].insert(wet[0].end(), rest[0].begin(), rest[0].end());
    CHECK(same_bits(wet[0], dry[0]));
    CHECK(tp::events_of_kind(tp::read_recorder_log(log.path()), "open").size() == 1);
    CHECK(tp::events_of_kind(tp::read_recorder_log(log.path()), "activate").size() == 1);
}

TEST_CASE("What Main's effects report is added to the latency of the tracks",
          "[engine][MIX-7][LAT-1][PLG-40][TRK-3][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 8 * block;
    const auto clip = test_clip(6 * block);
    const RenderedChannels dry = Session(clip).play(frames);

    Session session(clip);
    (void)session.project.add_plugin_effect(session.tracks[0], latent_effect());
    const DeviceId first = session.project.add_plugin_effect(main_track, latent_effect());
    (void)session.project.add_plugin_effect(main_track, latent_effect());
    // Switched off, it still counts, so switching it moves nothing.
    const bool enabled = GENERATE(true, false);
    CAPTURE(enabled);
    session.project.set_device(main_track, first, &PluginDevice::enabled, enabled);
    const RenderedChannels wet = session.play(frames);
    CHECK(session.engine.compensated_latency() == 3 * latency);
    CHECK(same_bits(wet[0], delayed(dry[0], 3 * latency)));
    CHECK(same_bits(wet[1], delayed(dry[1], 3 * latency)));
}

TEST_CASE("A MIDI port sends ahead of the audio by as much as Main's effects make it late",
          "[engine][MIX-7][LAT-1][SYNC-3][test_plugins][TEST-5]")
{
    Session session(test_clip(block));
    (void)session.project.add_plugin_effect(main_track, latent_effect());
    // 192 frames ahead, less than the 256 the effect takes: nothing more waits.
    // 480: the tracks wait for the rest.
    const bool further = GENERATE(false, true);
    CAPTURE(further);
    session.engine.set_midi_outputs(
        {{.name = "synth", .sync = true, .offset_ms = further ? -10.0 : -4.0}});
    const RenderedChannels dry = Session(test_clip(block)).play(4 * block);
    const RenderedChannels wet = session.play(4 * block);
    const std::size_t late = further ? 480 : latency;
    CHECK(session.engine.compensated_latency() == late);
    CHECK(same_bits(wet[0], delayed(dry[0], late)));
}

TEST_CASE("The metronome is as late as Main's effects, and does not go through them",
          "[engine][MIX-7][LAT-1][TR-7][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 60 * block;
    const AudioFormat three{
        .sample_rate = 48000.0, .max_block_frames = block, .output_channels = 3};
    // To Main, or to an output of its own.
    const std::size_t channel = GENERATE(std::size_t{0}, std::size_t{2});
    CAPTURE(channel);
    const auto clicks = [&](bool effects) {
        Session session(test_clip(block), 1);
        DeviceId gain{};
        if (effects) {
            (void)session.project.add_plugin_effect(main_track, latent_effect());
            gain = session.project.add_plugin_effect(main_track, recorder_effect());
        }
        session.engine.metronome().set_enabled(true);
        if (channel != 0) {
            session.engine.metronome().set_output(static_cast<std::int32_t>(channel));
        }
        OfflineRenderer renderer(session.engine, three);
        session.engine.update(session.project);
        if (effects) {
            REQUIRE(session.engine.plugins().set_parameter(gain, tp::param_gain, -24.0));
        }
        session.engine.transport().play();
        return renderer.render(frames);
    };
    const RenderedChannels on_time = clicks(false);
    REQUIRE_FALSE(silent(on_time[channel]));
    CHECK(same_bits(clicks(true)[channel], delayed(on_time[channel], latency)));
}

TEST_CASE("Main's volume comes after its effects", "[engine][MIX-7][test_plugins][TEST-5]")
{
    Session session(constant(40 * block, 0.5f));
    (void)session.project.add_plugin_effect(main_track, latent_effect());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    const float before = renderer.render(8 * block)[0].back();
    REQUIRE(before > 0.1f);
    session.project.set_main_volume(-std::numeric_limits<double>::infinity());
    session.engine.update_mixer(session.project);
    const RenderedChannels after = renderer.render(4 * block);
    // At once, not as late as the effect: its ramp begins with the block.
    CHECK(after[0][latency / 2] < before);
    CHECK(after[0].back() == 0.0f);
}

TEST_CASE("Removing a latent effect from Main while it plays makes no click",
          "[engine][MIX-7][LAT-2][RT-2][test_plugins][TEST-5]")
{
    Session session(constant(40 * block, 0.5f));
    const DeviceId first = session.project.add_plugin_effect(main_track, latent_effect());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    (void)renderer.render(8 * block);
    session.project.remove_device(main_track, first);
    session.engine.update(session.project);
    const RenderedChannels after = renderer.render(8 * block);
    CHECK(after[0].back() > 0.1f);
    CHECK(largest_step(after[0]) < 0.02f);
    CHECK(session.engine.compensated_latency() == 0);
}

TEST_CASE("An LFO moves a parameter on Main in time with the audio there",
          "[engine][MIX-7][MOD-14][PLG-23][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 8 * block;
    // With `on_track` latent effects on a track, and `before` ahead on Main.
    const auto play = [&](std::size_t on_track, std::size_t before) {
        Session session(constant(frames, 0.5f));
        for (std::size_t n = 0; n < on_track; ++n) {
            (void)session.project.add_plugin_effect(session.tracks[0], latent_effect());
        }
        for (std::size_t n = 0; n < before; ++n) {
            (void)session.project.add_plugin_effect(main_track, latent_effect());
        }
        const DeviceId moved = session.project.add_plugin_effect(main_track, latent_effect());
        const ModulatorId lfo = session.project.add_lfo();
        session.project.set_lfo_rate(lfo, 20.0);
        (void)session.project.add_offset(lfo, PluginParameterDestination{moved, tp::param_gain},
                                         0.1);
        // Blocks as long as the latency, so a parameter's points fall on the same
        // frames of the sound.
        return session.play(frames, {.sample_rate = 48000.0,
                                     .max_block_frames = latency,
                                     .output_channels = 2});
    };
    const RenderedChannels alone = play(0, 0);
    REQUIRE(largest_step({alone[0].begin() + latency, alone[0].end()}) > 0.0f); // it moves
    CHECK(same_bits(play(0, 1)[0], delayed(alone[0], latency)));
    CHECK(same_bits(play(1, 0)[0], delayed(alone[0], latency)));
    CHECK(same_bits(play(1, 1)[0], delayed(alone[0], 2 * latency)));
}
