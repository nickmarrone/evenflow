// SPDX-License-Identifier: AGPL-3.0-or-later

// The effects on a Group as the engine plays them (GRP-3): on the sum of what is
// in it, before its strip, with the latency of everything on the way to a sum
// compensated there (LAT-1). Groups without effects are in
// tests/engine/group_playback_test.cpp.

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
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using Catch::Approx;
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

PluginHosting hosting(SandboxMode mode = SandboxMode::shared, std::chrono::nanoseconds wait = 10s)
{
    return PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                         .plugins = {recorder_effect(), recorder_effect(tp::Format::vst3),
                                     latent_effect()},
                         .wait = wait,
                         .loading = PluginLoading::blocking,
                         .sandbox_mode = mode};
}

// The process of each instance of the recorder effect in `format`, in the order
// they were opened.
std::vector<std::int64_t> processes_of(const tp::ScopedLog& log, tp::Format format)
{
    std::vector<std::int64_t> processes;
    for (const auto& event : tp::events_of_kind(tp::read_recorder_log(log.path()), "open")) {
        if (event.text("format") == (format == tp::Format::clap ? "clap" : "vst3")) {
            processes.push_back(event.integer("pid"));
        }
    }
    return processes;
}

bool silent(const std::vector<float>& samples)
{
    return std::all_of(samples.begin(), samples.end(), [](float s) { return s == 0.0f; });
}

// Four Audio Tracks, each playing the same clip with a pan of its own: one in no
// Group, one in `outer` and two in `inner`, which is in `outer`. Launches take
// effect at once.
struct Session {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    TrackId alone{};
    TrackId outer{};
    TrackId in_outer{};
    TrackId inner{};
    TrackId in_inner{};
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;

    explicit Session(const std::vector<std::vector<float>>& clip)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        engine.plugins().set_hosting(hosting());
        const auto file = sources.write("clip.wav", float_wav_file(48000, clip));
        const auto add = [&](std::optional<TrackId> group, double pan) {
            tracks.push_back(project.add_audio_track("track"));
            clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
            project.set_track_group(tracks.back(), group);
            project.set_track_pan(tracks.back(), pan);
            return tracks.back();
        };
        alone = add({}, 0.25);
        outer = project.add_group("outer");
        in_outer = add(outer, -0.5);
        inner = project.add_group("inner");
        project.set_track_group(inner, outer);
        in_inner = add(inner, 0.75);
        (void)add(inner, -0.125);
    }

    void launch_all()
    {
        for (std::size_t n = 0; n < tracks.size(); ++n) {
            REQUIRE(engine.launch_clip(tracks[n], clips[n]));
        }
    }

    // All from the start.
    RenderedChannels play(std::size_t frames, std::uint32_t block_frames = block)
    {
        OfflineRenderer renderer(engine, {.sample_rate = 48000.0,
                                          .max_block_frames = block_frames,
                                          .output_channels = 2});
        engine.update(project);
        launch_all();
        return renderer.render(frames);
    }
};

std::vector<std::vector<float>> constant(std::size_t frames, float value)
{
    return {std::vector<float>(frames, value), std::vector<float>(frames, value)};
}

// Whether `late` is `samples`, `frames` later, but for the rounding to 32 bits on
// the way through a plugin.
bool same_sound(const std::vector<float>& late, const std::vector<float>& samples,
                std::size_t frames = 0)
{
    for (std::size_t n = 0; n < late.size(); ++n) {
        if (std::abs(late[n] - (n < frames ? 0.0f : samples[n - frames])) > 2.0e-6f) {
            return false;
        }
    }
    return true;
}

float largest_step(const std::vector<float>& samples, std::size_t from = 1)
{
    float largest = 0.0f;
    for (std::size_t n = from; n < samples.size(); ++n) {
        largest = std::max(largest, std::abs(samples[n] - samples[n - 1]));
    }
    return largest;
}

} // namespace

TEST_CASE("An effect on a Group processes the sum of what is in it within the block",
          "[engine][GRP-3][PLG-11][RT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 6 * block;
    const auto clip = test_clip(8 * block);
    const RenderedChannels dry = Session(clip).play(frames);
    REQUIRE(largest_step(dry[0]) > 0.0f);

    const tp::ScopedLog log;
    Session session(clip);
    // One after the other through one Sandbox: each needs the one before.
    (void)session.project.add_plugin_effect(session.in_inner, recorder_effect());
    (void)session.project.add_plugin_effect(session.inner, recorder_effect());
    (void)session.project.add_plugin_effect(session.outer, recorder_effect());
    (void)session.project.add_plugin_effect(session.outer, recorder_effect());
    (void)session.project.add_plugin_effect(main_track, recorder_effect());
    const RenderedChannels wet = session.play(frames);
    CHECK(same_sound(wet[0], dry[0]));
    CHECK(same_sound(wet[1], dry[1]));
    CHECK(problems_of(session.engine).empty());
    CHECK(tp::events_of_kind(tp::read_recorder_log(log.path()), "activate").size() == 5);
}

TEST_CASE("A Group's effect acts on everything in it and on nothing else",
          "[engine][GRP-3][PLG-20][test_plugins][TEST-5]")
{
    const auto level = [](auto edit) {
        Session session(constant(40 * block, 0.25f));
        const DeviceId effect = session.project.add_plugin_effect(session.outer, recorder_effect());
        OfflineRenderer renderer(session.engine, {.sample_rate = 48000.0,
                                                  .max_block_frames = block,
                                                  .output_channels = 2});
        session.engine.update(session.project);
        session.launch_all();
        edit(session, effect);
        return static_cast<double>(renderer.render(16 * block)[0].back());
    };
    const double all = level([](Session&, DeviceId) {});
    const double alone = level([](Session& session, DeviceId) {
        session.project.set_track_mute(session.outer, true);
        session.engine.update_mixer(session.project);
    });
    REQUIRE(all > alone);
    const double turned_down = level([](Session& session, DeviceId effect) {
        REQUIRE(session.engine.plugins().set_parameter(effect, tp::param_gain, -20.0));
    });
    CHECK(turned_down == Approx(alone + 0.1 * (all - alone)).epsilon(1.0e-4));
}

TEST_CASE("All that goes into a sum arrives there at once, whatever Groups it went through",
          "[engine][GRP-3][LAT-1][PLG-40][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 10 * block;
    const auto clip = test_clip(6 * block);
    const RenderedChannels dry = Session(clip).play(frames);

    Session session(clip);
    Project& project = session.project;
    const auto late = [&](TrackId track) {
        (void)project.add_plugin_effect(track, latent_effect());
    };
    std::size_t total = 0;
    SECTION("on a track in a Group")
    {
        late(session.in_inner);
        total = 1;
    }
    SECTION("on a Group")
    {
        late(session.inner);
        total = 1;
    }
    SECTION("on each on the way")
    {
        late(session.in_inner);
        late(session.inner);
        late(session.outer);
        late(main_track);
        total = 4;
    }
    SECTION("more beside the Group than in it")
    {
        late(session.alone);
        late(session.alone);
        late(session.alone);
        late(session.in_outer);
        late(session.inner);
        late(session.outer);
        total = 3;
    }
    const RenderedChannels wet = session.play(frames);
    CHECK(session.engine.compensated_latency() == total * latency);
    CHECK(same_sound(wet[0], dry[0], total * latency));
    CHECK(same_sound(wet[1], dry[1], total * latency));
}

TEST_CASE("An LFO moves what is on a Group in time with the audio there",
          "[engine][GRP-3][LAT-1][MOD-14][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 8 * block;
    const bool strip = GENERATE(false, true);
    CAPTURE(strip);
    // With `before` latent effects on a track in the Group.
    const auto play = [&](std::size_t before) {
        Session session(constant(frames, 0.5f));
        for (std::size_t n = 0; n < before; ++n) {
            (void)session.project.add_plugin_effect(session.in_inner, latent_effect());
        }
        const DeviceId moved = session.project.add_plugin_effect(session.outer, latent_effect());
        const ModulatorId lfo = session.project.add_lfo();
        session.project.set_lfo_rate(lfo, 20.0);
        if (strip) {
            (void)session.project.add_offset(lfo, TrackVolumeDestination{session.outer}, -0.3);
        } else {
            (void)session.project.add_offset(
                lfo, PluginParameterDestination{moved, tp::param_gain}, 0.1);
        }
        // Blocks as long as the latency, so a parameter's points fall on the same
        // frames of the sound.
        return session.play(frames, latency)[0];
    };
    const std::vector<float> on_time = play(0);
    REQUIRE(largest_step(on_time, 2 * latency) > 0.0f); // it moves
    CHECK(same_sound(play(1), on_time, latency));
}

TEST_CASE("Edits around a Group's effects while it plays make no click",
          "[engine][GRP-3][RT-2][LAT-2][test_plugins][TEST-5]")
{
    Session session(constant(60 * block, 0.25f));
    const DeviceId effect = session.project.add_plugin_effect(session.outer, latent_effect());
    OfflineRenderer renderer(session.engine, {.sample_rate = 48000.0,
                                              .max_block_frames = block,
                                              .output_channels = 2});
    session.engine.update(session.project);
    session.launch_all();
    std::vector<float> heard = renderer.render(8 * block)[0];
    const float before = heard.back();
    bool same_level = false;
    SECTION("removing the effect")
    {
        session.project.remove_device(session.outer, effect);
        same_level = true;
    }
    SECTION("removing the Group and all in it")
    {
        session.project.remove_track(session.outer);
    }
    SECTION("moving a track out")
    {
        session.project.set_track_group(session.in_inner, std::nullopt);
    }
    SECTION("moving the inner Group out, and removing the other")
    {
        session.project.set_track_group(session.inner, std::nullopt);
        session.project.remove_track(session.outer);
    }
    session.engine.update(session.project);
    const std::vector<float> after = renderer.render(8 * block)[0];
    heard.insert(heard.end(), after.begin(), after.end());
    CHECK(after.back() > 0.1f);
    CHECK((after.back() == Approx(before).epsilon(1.0e-5)) == same_level);
    CHECK(largest_step(heard, 4 * block) < 0.02f);
}

TEST_CASE("Plugins late on a track, a Group and Main share a bounded wait in a block",
          "[engine][GRP-3][MIX-7][PLG-12][RT-1][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Session session(test_clip(8 * block));
    session.engine.plugins().set_hosting(hosting(SandboxMode::each_alone));
    (void)session.project.add_plugin_effect(session.in_inner, recorder_effect());
    (void)session.project.add_plugin_effect(session.inner, recorder_effect());
    (void)session.project.add_plugin_effect(main_track, recorder_effect());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    CHECK_FALSE(silent(renderer.render(block)[0]));

    session.engine.plugins().set_hosting(hosting(SandboxMode::each_alone, 300ms));
    (void)session.engine.poll_plugins();
    const auto processes = processes_of(log, tp::Format::clap);
    REQUIRE(processes.size() == 3);
    for (const std::int64_t process : processes) {
        kill_process(process);
    }
    const auto start = std::chrono::steady_clock::now();
    const RenderedChannels late = renderer.render(block);
    const auto took = std::chrono::steady_clock::now() - start;
    // Each is waited for after the one before: 300 ms, half as long again, and not
    // at all, rather than 300 ms each.
    CHECK(took < 750ms);
    CHECK(silent(late[0]));
    CHECK(silent(late[1]));
    CHECK(problems_of(session.engine).size() == 3);
}

TEST_CASE("A Sandbox that dies on a Group silences what is in the Group and nothing else",
          "[engine][GRP-3][PLG-10][PLG-12][RT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t before = 2 * block;
    constexpr std::size_t after = 3 * block;
    const auto clip = test_clip(8 * block);
    // What the track outside the Groups plays on its own.
    RenderedChannels outside;
    {
        Session session(clip);
        session.project.set_track_mute(session.outer, true);
        outside = session.play(before + after);
    }

    const tp::ScopedLog log;
    Session session(clip);
    session.engine.plugins().set_hosting(hosting(SandboxMode::each_alone));
    (void)session.project.add_plugin_effect(session.alone, recorder_effect(tp::Format::vst3));
    (void)session.project.add_plugin_effect(session.outer, recorder_effect());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    CHECK_FALSE(same_bits(renderer.render(before)[0],
                          {outside[0].begin(), outside[0].begin() + before}));

    session.engine.plugins().set_hosting(hosting(SandboxMode::each_alone, 500ms));
    (void)session.engine.poll_plugins();
    const auto processes = processes_of(log, tp::Format::clap);
    REQUIRE(processes.size() == 1);
    kill_process(processes.front());
    // The track's own plugin, in another Sandbox, is done before the Group's begins.
    const RenderedChannels heard = renderer.render(after);
    for (std::size_t side = 0; side < 2; ++side) {
        CHECK(same_bits(heard[side], {outside[side].begin() + before, outside[side].end()}));
    }
    const auto problems = problems_of(session.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::sandbox_late);
}

TEST_CASE("A Sandbox that dies on a track leaves the plugins that come after it time to play",
          "[engine][GRP-3][MIX-7][PLG-10][PLG-12][RT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t before = 2 * block;
    constexpr std::size_t after = 3 * block;
    const auto clip = test_clip(8 * block);
    const auto add_healthy = [](Session& session) {
        // A second round of the tracks', a Group's and Main's, each in a Sandbox
        // of its own.
        (void)session.project.add_plugin_effect(session.alone, recorder_effect(tp::Format::vst3));
        (void)session.project.add_plugin_effect(session.alone, recorder_effect(tp::Format::vst3));
        (void)session.project.add_plugin_effect(session.outer, recorder_effect(tp::Format::vst3));
        (void)session.project.add_plugin_effect(main_track, recorder_effect(tp::Format::vst3));
    };
    // What plays without the track.
    RenderedChannels others;
    {
        Session session(clip);
        session.engine.plugins().set_hosting(hosting(SandboxMode::each_alone));
        add_healthy(session);
        session.project.set_track_mute(session.in_inner, true);
        others = session.play(before + after);
    }
    REQUIRE_FALSE(silent({others[0].begin() + before, others[0].begin() + before + block}));

    const tp::ScopedLog log;
    Session session(clip);
    session.engine.plugins().set_hosting(hosting(SandboxMode::each_alone));
    (void)session.project.add_plugin_effect(session.in_inner, recorder_effect());
    add_healthy(session);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    CHECK_FALSE(same_bits(renderer.render(before)[0],
                          {others[0].begin(), others[0].begin() + before}));

    session.engine.plugins().set_hosting(hosting(SandboxMode::each_alone, 1s));
    (void)session.engine.poll_plugins();
    const auto processes = processes_of(log, tp::Format::clap);
    REQUIRE(processes.size() == 1);
    kill_process(processes.front());
    // It uses up the block's wait, and the others still get their turn.
    const RenderedChannels heard = renderer.render(after);
    for (std::size_t side = 0; side < 2; ++side) {
        CHECK(same_bits(heard[side], {others[side].begin() + before, others[side].end()}));
    }
    CHECK(problems_of(session.engine).size() == 1);
}
