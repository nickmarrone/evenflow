// SPDX-License-Identifier: AGPL-3.0-or-later

// Latency compensation of the audio paths (LAT-1, LAT-2, PLG-40): tracks stay
// aligned at Main, and the metronome with them, whatever latency their plugins
// report, and so do the Modulators (MOD-14). The latent effect's output is its
// input, as late as it says.

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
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

PluginInfo latent_effect(tp::Format format = tp::Format::clap)
{
    return found_plugin(tp::Kind::latent_effect, format);
}

PluginHosting hosting()
{
    return PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                         .plugins = {latent_effect(), latent_effect(tp::Format::vst3)},
                         .wait = 10s,
                         .loading = PluginLoading::blocking};
}

// Audio Tracks each playing the same clip from their first Slot; launches take
// effect at once.
struct Session {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;
    std::filesystem::path file;

    explicit Session(const std::vector<std::vector<float>>& clip)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        file = sources.write("clip.wav", float_wav_file(48000, clip));
        engine.plugins().set_hosting(hosting());
    }

    TrackId add_track()
    {
        tracks.push_back(project.add_audio_track("track " + std::to_string(tracks.size())));
        clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
        return tracks.back();
    }

    void launch_all()
    {
        for (std::size_t t = 0; t < tracks.size(); ++t) {
            REQUIRE(engine.launch_clip(tracks[t], clips[t]));
        }
    }
};

std::vector<float> delayed(const std::vector<float>& samples, std::size_t frames)
{
    std::vector<float> late(samples.size(), 0.0f);
    std::copy(samples.begin(), samples.end() - static_cast<std::ptrdiff_t>(frames),
              late.begin() + static_cast<std::ptrdiff_t>(frames));
    return late;
}

std::vector<std::vector<float>> constant(std::size_t frames, float value)
{
    return {std::vector<float>(frames, value), std::vector<float>(frames, value)};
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

// Where the sound begins.
std::size_t onset(const std::vector<float>& samples)
{
    return static_cast<std::size_t>(
        std::find_if(samples.begin(), samples.end(), [](float s) { return s != 0.0f; })
        - samples.begin());
}

void append(RenderedChannels& to, const RenderedChannels& more)
{
    to.resize(more.size());
    for (std::size_t c = 0; c < more.size(); ++c) {
        to[c].insert(to[c].end(), more[c].begin(), more[c].end());
    }
}

} // namespace

TEST_CASE("Tracks stay sample-aligned at Main when one has a latent effect",
          "[engine][LAT-1][PLG-40][RT-1][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const bool vst3 = format == tp::Format::vst3;
    CAPTURE(vst3);
    constexpr std::size_t frames = 8 * block;
    const auto clip = test_clip(6 * block);

    Session plain(clip);
    (void)plain.add_track();
    plain.project.set_track_pan(plain.add_track(), -0.5);
    plain.engine.update(plain.project);
    plain.launch_all();
    const RenderedChannels together = render_offline(plain.engine, stereo, frames);

    Session latent(clip);
    const TrackId first = latent.add_track();
    latent.project.set_track_pan(latent.add_track(), -0.5);
    SECTION("one effect") { (void)latent.project.add_plugin_effect(first, latent_effect(format)); }
    SECTION("an effect on each track, two on the first")
    {
        (void)latent.project.add_plugin_effect(first, latent_effect(format));
        (void)latent.project.add_plugin_effect(first, latent_effect(format));
        (void)latent.project.add_plugin_effect(latent.tracks[1], latent_effect(format));
    }
    const std::size_t late = latent.project.track(first).effects().size() * latency;
    RenderedChannels mix;
    {
        OfflineRenderer renderer(latent.engine, stereo);
        latent.engine.update(latent.project);
        latent.launch_all();
        mix = renderer.render(frames);
    }
    // The same mix, as late as the chain with the most latency.
    CHECK(onset(mix[0]) == late);
    CHECK(same_bits(mix[0], delayed(together[0], late)));
    CHECK(same_bits(mix[1], delayed(together[1], late)));
    CHECK(problems_of(latent.engine).empty());
}

TEST_CASE("A switched-off plugin keeps reporting its latency, so nothing moves",
          "[engine][TRK-3][LAT-1][PLG-40][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 8 * block;
    const auto clip = test_clip(6 * block);
    Session plain(clip);
    (void)plain.add_track();
    (void)plain.add_track();
    plain.engine.update(plain.project);
    plain.launch_all();
    const RenderedChannels together = render_offline(plain.engine, stereo, frames);

    Session latent(clip);
    const TrackId first = latent.add_track();
    (void)latent.add_track();
    const DeviceId effect = latent.project.add_plugin_effect(first, latent_effect());
    latent.project.set_device(first, effect, &PluginDevice::enabled, false);
    OfflineRenderer renderer(latent.engine, stereo);
    latent.engine.update(latent.project);
    latent.launch_all();
    const RenderedChannels mix = renderer.render(frames);
    CHECK(same_bits(mix[0], delayed(together[0], latency)));
    CHECK(same_bits(mix[1], delayed(together[1], latency)));

    // Without it there is nothing to wait for.
    latent.project.remove_device(first, effect);
    latent.engine.update(latent.project);
    (void)renderer.render(4 * block); // what the lines fade over
    latent.launch_all();
    const RenderedChannels without = renderer.render(frames);
    CHECK(same_bits(without[0], together[0]));
}

TEST_CASE("Switching a latent plugin off while it plays leaves the sound after it in time",
          "[engine][TRK-3][LAT-2][RT-2][test_plugins][TEST-5]")
{
    constexpr std::size_t before = 4 * block;
    constexpr std::size_t frames = 16 * block;
    const auto clip = test_clip(frames);
    Session plain(clip);
    (void)plain.add_track();
    (void)plain.add_track();
    plain.engine.update(plain.project);
    plain.launch_all();
    const RenderedChannels together = render_offline(plain.engine, stereo, frames);

    Session latent(clip);
    const TrackId first = latent.add_track();
    (void)latent.add_track();
    const DeviceId effect = latent.project.add_plugin_effect(first, latent_effect());
    OfflineRenderer renderer(latent.engine, stereo);
    latent.engine.update(latent.project);
    latent.launch_all();
    RenderedChannels mix = renderer.render(before);
    latent.project.set_device(first, effect, &PluginDevice::enabled, false);
    latent.engine.update(latent.project);
    append(mix, renderer.render(frames - before));

    const std::vector<float> expected = delayed(together[0], latency);
    // Up to the switch, and once the short fade after it is over.
    const auto same = [&](std::size_t from, std::size_t to) {
        return std::equal(mix[0].begin() + static_cast<std::ptrdiff_t>(from),
                          mix[0].begin() + static_cast<std::ptrdiff_t>(to),
                          expected.begin() + static_cast<std::ptrdiff_t>(from));
    };
    CHECK(same(0, before));
    CHECK(same(before + 4 * block, frames));
}

TEST_CASE("A plugin that changes its latency while it plays is compensated again",
          "[engine][LAT-2][PLG-40][RT-2][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const bool vst3 = format == tp::Format::vst3;
    CAPTURE(vst3);
    constexpr std::size_t new_latency = 1000;
    constexpr std::size_t second = 48000;
    const auto clip = test_clip(12 * second);
    Session plain(clip);
    (void)plain.add_track();
    (void)plain.add_track();
    plain.engine.update(plain.project);
    plain.launch_all();

    Session latent(clip);
    const TrackId first = latent.add_track();
    (void)latent.add_track();
    const DeviceId effect = latent.project.add_plugin_effect(first, latent_effect(format));
    OfflineRenderer renderer(latent.engine, stereo);
    latent.engine.update(latent.project);
    latent.engine.transport().play();
    latent.launch_all();
    RenderedChannels mix = renderer.render(4 * block);
    CHECK_FALSE(latent.engine.poll_plugins());

    // The blocks go on while the plugin is activated again, and the engine
    // hears of the new latency from its regular poll.
    REQUIRE(latent.engine.plugins().set_parameter(effect, tp::param_latency,
                                               static_cast<double>(new_latency)));
    bool compiled = false;
    for (int n = 0; n < 500 && !compiled; ++n) {
        append(mix, renderer.render(block));
        std::this_thread::sleep_for(5ms);
        compiled = latent.engine.poll_plugins();
    }
    REQUIRE(compiled);
    append(mix, renderer.render(8 * block));
    const std::size_t settled = mix[0].size();
    append(mix, renderer.render(8 * block));
    CHECK_FALSE(latent.engine.poll_plugins());

    const RenderedChannels together = render_offline(plain.engine, stereo, mix[0].size());
    const std::vector<float> expected = delayed(together[0], new_latency);
    CHECK(std::equal(mix[0].begin() + static_cast<std::ptrdiff_t>(settled), mix[0].end(),
                     expected.begin() + static_cast<std::ptrdiff_t>(settled)));
}

TEST_CASE("A track removed while its sound is delayed fades out without a click",
          "[engine][LAT-1][RT-2][test_plugins][TEST-5]")
{
    // A removed track has a latent effect of its own, or waits for another's.
    const bool own = GENERATE(true, false);
    CAPTURE(own);
    const auto clip = constant(40 * block, 0.5f);
    Session session(clip);
    const TrackId kept = session.add_track();
    const TrackId removed = session.add_track();
    (void)session.project.add_plugin_effect(own ? removed : kept, latent_effect());
    // The kept track is heard of only through its latency.
    session.project.set_track_mute(kept, true);
    // Blocks so short that the old graph is gone before the late sound is.
    OfflineRenderer renderer(session.engine, {.sample_rate = 48000.0,
                                              .max_block_frames = latency / 8,
                                              .output_channels = 2});
    session.engine.update(session.project);
    session.launch_all();
    (void)renderer.render(8 * block);

    session.project.remove_track(removed);
    session.engine.update(session.project);
    const RenderedChannels after = renderer.render(8 * block);
    CHECK(after[0].front() > 0.3f); // 0.5, panned to the centre
    CHECK(after[0].back() == 0.0f);
    CHECK(largest_step(after[0]) < 0.02f);
}

TEST_CASE("The metronome stays aligned with the tracks at its output",
          "[engine][LAT-1][TR-7][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 60 * block;
    const AudioFormat three{
        .sample_rate = 48000.0, .max_block_frames = block, .output_channels = 3};
    // To Main, or to an output of its own.
    const std::size_t channel = GENERATE(std::size_t{0}, std::size_t{2});
    CAPTURE(channel);
    const auto clicks = [&](bool latent) {
        Session session(test_clip(block));
        const TrackId track = session.add_track();
        if (latent) {
            (void)session.project.add_plugin_effect(track, latent_effect());
        }
        session.engine.metronome().set_enabled(true);
        if (channel != 0) {
            session.engine.metronome().set_output(static_cast<std::int32_t>(channel));
        }
        OfflineRenderer renderer(session.engine, three);
        session.engine.update(session.project);
        session.engine.transport().play();
        return renderer.render(frames);
    };
    const RenderedChannels on_time = clicks(false);
    const RenderedChannels late = clicks(true);
    REQUIRE(onset(on_time[channel]) < frames);
    CHECK(same_bits(late[channel], delayed(on_time[channel], latency)));
}

TEST_CASE("An LFO on a parameter after a latent plugin moves it in time with the audio there",
          "[engine][MOD-14][LAT-1][PLG-23][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const bool vst3 = format == tp::Format::vst3;
    CAPTURE(vst3);
    constexpr std::size_t frames = 8 * block;
    // With `before` latent effects ahead of the one that the LFO moves, the last
    // of them switched off.
    const auto play = [&](std::size_t before, bool last_enabled) {
        Session session(constant(frames, 0.5f));
        const TrackId track = session.add_track();
        DeviceId last{};
        for (std::size_t n = 0; n < before; ++n) {
            last = session.project.add_plugin_effect(track, latent_effect());
        }
        if (before != 0) {
            session.project.set_device(track, last, &PluginDevice::enabled, last_enabled);
        }
        const DeviceId moved = session.project.add_plugin_effect(track, latent_effect(format));
        const ModulatorId lfo = session.project.add_lfo(track);
        session.project.set_lfo_rate(lfo, 20.0);
        (void)session.project.add_offset(lfo, PluginParameterDestination{moved, tp::param_gain},
                                         0.1);
        // Blocks as long as the latency, so a parameter's points fall on the same
        // frames of the sound.
        OfflineRenderer renderer(session.engine, {.sample_rate = 48000.0,
                                                  .max_block_frames = latency,
                                                  .output_channels = 2});
        session.engine.update(session.project);
        session.launch_all();
        return renderer.render(frames);
    };
    const RenderedChannels alone = play(0, true);
    REQUIRE(largest_step({alone[0].begin() + latency, alone[0].end()}) > 0.0f); // it moves
    CHECK(same_bits(play(1, true)[0], delayed(alone[0], latency)));
    CHECK(same_bits(play(2, true)[0], delayed(alone[0], 2 * latency)));
    CHECK(same_bits(play(2, false)[0], delayed(alone[0], 2 * latency)));
}

TEST_CASE("An LFO on a volume moves it in time with the audio that latency holds back",
          "[engine][MOD-14][LAT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 8 * block;
    const auto play = [&](bool latent) {
        Session session(test_clip(frames));
        const TrackId first = session.add_track();
        const TrackId second = session.add_track();
        if (latent) {
            (void)session.project.add_plugin_effect(first, latent_effect());
        }
        const ModulatorId lfo = session.project.add_lfo(first);
        session.project.set_lfo_rate(lfo, 20.0);
        (void)session.project.add_offset(lfo, TrackVolumeDestination{first}, 0.2);
        (void)session.project.add_offset(lfo, TrackVolumeDestination{second}, -0.3);
        OfflineRenderer renderer(session.engine, stereo);
        session.engine.update(session.project);
        session.launch_all();
        return renderer.render(frames);
    };
    CHECK(same_bits(play(true)[0], delayed(play(false)[0], latency)));
}

TEST_CASE("Nothing is left in any delay of a loop that got too loud",
          "[engine][SIG-5][SEND-6][LAT-1][test_plugins][TEST-5]")
{
    // As long as once round the loop, so that there is always some of it in every delay.
    std::vector<std::vector<float>> burst = constant(100 * block, 0.0f);
    for (std::vector<float>& side : burst) {
        std::fill_n(side.begin(), block + latency, 0.5f);
    }
    Session session(burst);
    Project& project = session.project;
    const TrackId track = session.add_track();
    const TrackId first = project.add_return("First");
    const TrackId second = project.add_return("Second");
    const TrackId last = project.add_return("Last");
    const auto send = [&](TrackId from, TrackId to) {
        project.set_send_level(from, to, 0.0);
        project.set_send_pre_fader(from, to, true);
    };
    send(track, first);
    send(first, second);
    send(second, first);
    // The second is late, so what the first sends here is held back, and so is what
    // it puts out itself.
    send(first, last);
    send(second, last);
    (void)project.add_plugin_effect(second, latent_effect());
    // Main holds it back as well, in a plugin and in place of one that is off.
    (void)project.add_plugin_effect(main_track, latent_effect());
    const DeviceId off = project.add_plugin_effect(main_track, latent_effect());
    project.set_device(main_track, off, &PluginDevice::enabled, false);
    const DeviceId utility = project.add_device(first, EffectDevice::of(EffectKind::utility));
    project.set_effect_setting(first, utility, UtilitySetting::gain, 24.0);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(project);
    session.launch_all();

    std::vector<Problem> problems;
    for (std::size_t n = 0; n < 50 && problems.empty(); ++n) {
        (void)renderer.render(block);
        problems = problems_of(session.engine);
    }
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::broken_loop);
    // Looked at on each Return too: what is left there would break the loop anew,
    // which silences Main before it is heard.
    const std::array returns{first, second, last};
    for (const TrackId at : returns) {
        (void)session.engine.track_level(at); // a peak is the highest since the last look
    }
    const auto is_silent = [](const RenderedChannels& out) {
        return onset(out[0]) == out[0].size() && onset(out[1]) == out[1].size();
    };
    CHECK(is_silent(renderer.render(block)));
    for (const TrackId at : returns) {
        const LevelReading level = session.engine.track_level(at);
        CHECK(level.peak_left == 0.0);
        CHECK(level.peak_right == 0.0);
    }
    CHECK(is_silent(renderer.render(10 * block)));
}
