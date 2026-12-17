// SPDX-License-Identifier: AGPL-3.0-or-later

// Latency compensation where the ways to Main part and meet again (LAT-4): what goes
// there at once, through Groups and through Returns arrives together, and with what
// goes to a hardware output of its own; and what
// modulates it is in time with it on each way. Compensation between tracks, and what
// loops leave behind, are in latency_compensation_test.cpp; Groups alone in
// group_effects_playback_test.cpp.

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::problems_of;
using evenflow::test::TempFolder;
using evenflow::test::test_clip;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
// What the latent effect reports unless told otherwise.
constexpr std::size_t latency = 256;
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

PluginInfo latent_effect()
{
    return found_plugin(tp::Kind::latent_effect);
}

// Four Audio Tracks that play the same clip, with a pan of their own each: one goes
// to Main, one through two Groups, and one only through a Return; the last one is in
// a Group that sends to another Return, and that to the first. Launches take effect
// at once.
struct Session {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    std::filesystem::path file;
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;
    TrackId direct{};
    TrackId outer{};
    TrackId inner{};
    TrackId in_inner{};
    TrackId sending{};
    TrackId sending_group{};
    TrackId in_sending{};
    TrackId first{};
    TrackId second{};

    explicit Session(const std::vector<std::vector<float>>& clip)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                   .plugins = {latent_effect()},
                                                   .wait = 10s,
                                                   .loading = PluginLoading::blocking});
        file = sources.write("clip.wav", float_wav_file(48000, clip));
        direct = add_track(0.25);
        outer = project.add_group("outer");
        inner = project.add_group("inner");
        project.set_track_group(inner, outer);
        in_inner = add_track(-0.5);
        project.set_track_group(in_inner, inner);
        sending = add_track(0.75);
        sending_group = project.add_group("sending");
        in_sending = add_track(-0.125);
        project.set_track_group(in_sending, sending_group);
        // In this order, so that the Send between them is not the one into the later.
        second = project.add_return("second");
        first = project.add_return("first");
        send_only(sending, second);
        send_only(sending_group, first);
        project.set_send_level(first, second, -6.0);
    }

    TrackId add_track(double pan)
    {
        tracks.push_back(project.add_audio_track("track " + std::to_string(tracks.size())));
        clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
        project.set_track_pan(tracks.back(), pan);
        return tracks.back();
    }
    // Its sound goes nowhere else.
    void send_only(TrackId from, TrackId to)
    {
        project.set_track_volume(from, MixerStrip::min_volume_db);
        project.set_send_level(from, to, -3.0);
        project.set_send_pre_fader(from, to, true);
    }
    DeviceId make_late(TrackId track, std::size_t times = 1)
    {
        DeviceId last{};
        for (std::size_t n = 0; n < times; ++n) {
            last = project.add_plugin_effect(track, latent_effect());
        }
        return last;
    }
    void launch_all()
    {
        for (std::size_t n = 0; n < tracks.size(); ++n) {
            REQUIRE(engine.launch_clip(tracks[n], clips[n]));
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

// A clip that is silent but for one frame.
std::vector<std::vector<float>> impulse(std::size_t at)
{
    std::vector<std::vector<float>> clip = constant(at + 1, 0.0f);
    clip[0][at] = clip[1][at] = 0.5f;
    return clip;
}

// Whether `late` is `samples`, `frames` later, from its frame `from` on, but for the
// rounding to 32 bits on the way through a plugin.
bool same_sound(const std::vector<float>& late, const std::vector<float>& samples,
                std::size_t frames, std::size_t from = 0)
{
    for (std::size_t n = from; n < late.size(); ++n) {
        if (std::abs(late[n] - (n < frames ? 0.0f : samples[n - frames])) > 2.0e-6f) {
            return false;
        }
    }
    return true;
}

// The frames that are not silent.
std::vector<std::size_t> heard_at(const std::vector<float>& samples)
{
    std::vector<std::size_t> frames;
    for (std::size_t n = 0; n < samples.size(); ++n) {
        if (samples[n] != 0.0f) {
            frames.push_back(n);
        }
    }
    return frames;
}

float largest_step(const std::vector<float>& samples)
{
    float largest = 0.0f;
    for (std::size_t n = 1; n < samples.size(); ++n) {
        largest = std::max(largest, std::abs(samples[n] - samples[n - 1]));
    }
    return largest;
}

void append(RenderedChannels& to, const RenderedChannels& more)
{
    to.resize(more.size());
    for (std::size_t c = 0; c < more.size(); ++c) {
        to[c].insert(to[c].end(), more[c].begin(), more[c].end());
    }
}

} // namespace

TEST_CASE("An impulse arrives at once by every way to Main, whatever plugins are on it",
          "[engine][LAT-4][LAT-1][SEND-2][GRP-3][test_plugins][TEST-5]")
{
    constexpr std::size_t at = 100;
    constexpr std::size_t frames = 8 * block;
    const RenderedChannels dry = Session(impulse(at)).play(frames);
    REQUIRE(heard_at(dry[0]) == std::vector<std::size_t>{at});

    Session session(impulse(at));
    std::size_t total = 0;
    SECTION("on a Return")
    {
        (void)session.make_late(session.second);
        total = 1;
    }
    SECTION("on a Return that sends to another")
    {
        (void)session.make_late(session.first, 2);
        total = 2;
    }
    SECTION("on a track that sends")
    {
        (void)session.make_late(session.sending, 2);
        total = 2;
    }
    SECTION("a different latency on each way")
    {
        (void)session.make_late(session.direct);
        (void)session.make_late(session.in_inner);
        (void)session.make_late(session.inner, 2);
        (void)session.make_late(session.in_sending, 2);
        (void)session.make_late(session.sending_group);
        (void)session.make_late(session.first);
        (void)session.make_late(session.second, 2);
        (void)session.make_late(main_track);
        total = 7;
    }
    const RenderedChannels wet = session.play(frames);
    CHECK(session.engine.compensated_latency() == total * latency);
    CHECK(heard_at(wet[0]) == std::vector<std::size_t>{at + total * latency});
    CHECK(same_sound(wet[0], dry[0], total * latency));
    CHECK(same_sound(wet[1], dry[1], total * latency));
    CHECK(problems_of(session.engine).empty());
}

TEST_CASE("A track on a hardware output of its own is in time with Main",
          "[engine][LAT-4][TRK-20][test_plugins][TEST-5]")
{
    constexpr std::size_t at = 100;
    constexpr std::size_t frames = 8 * block;
    const AudioFormat four{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 4};
    Session session(impulse(at));
    session.engine.set_outputs(MainOutputs{}, {}, {{.name = "Out 3/4", .left = 2, .right = 3}});
    session.project.set_track_output(session.direct, AudioOutput::to_hardware("Out 3/4"));
    // How late Main is, after its chain.
    std::size_t total = 0;
    SECTION("nothing is late")
    {
        total = 0;
    }
    SECTION("Main's chain is late")
    {
        (void)session.make_late(main_track);
        total = 1;
    }
    SECTION("a way into Main is late")
    {
        (void)session.make_late(session.in_inner, 2);
        (void)session.make_late(main_track);
        total = 3;
    }
    SECTION("the track is later than Main")
    {
        (void)session.make_late(session.direct, 3);
        (void)session.make_late(session.inner);
        (void)session.make_late(main_track);
        total = 3;
    }
    const RenderedChannels wet = session.play(frames, four);
    CHECK(session.engine.compensated_latency() == total * latency);
    for (std::size_t channel = 0; channel < 4; ++channel) {
        CAPTURE(channel);
        CHECK(heard_at(wet[channel]) == std::vector<std::size_t>{at + total * latency});
    }
    CHECK(problems_of(session.engine).empty());
}

TEST_CASE("A plugin that changes its latency while it plays lines up every way again",
          "[engine][LAT-4][LAT-2][SEND-2][GRP-3][test_plugins][TEST-5]")
{
    constexpr std::size_t second = 48000;
    const auto clip = test_clip(12 * second);
    // The way there is as late as its own plugin, and what comes before it.
    const std::size_t where = GENERATE(0u, 1u, 2u, 3u);
    // Longer than what the delays have heard, and shorter.
    const std::size_t changed = GENERATE(std::size_t{1000}, std::size_t{40});
    CAPTURE(where, changed);

    Session session(clip);
    const TrackId on[]{session.in_inner, session.outer, session.first, session.second};
    const DeviceId effect = session.make_late(on[where]);
    (void)session.make_late(session.sending);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    RenderedChannels mix = renderer.render(4 * block);
    CHECK_FALSE(session.engine.poll_plugins());

    REQUIRE(session.engine.plugins().set_parameter(effect, tp::param_latency,
                                                static_cast<double>(changed)));
    bool compiled = false;
    for (int n = 0; n < 500 && !compiled; ++n) {
        append(mix, renderer.render(block));
        std::this_thread::sleep_for(5ms);
        compiled = session.engine.poll_plugins();
    }
    REQUIRE(compiled);
    append(mix, renderer.render(8 * block));
    const std::size_t settled = mix[0].size();
    append(mix, renderer.render(8 * block));

    // Only the Return `second` is behind the other plugin.
    const std::size_t total = where == 3 ? changed + latency : std::max(changed, latency);
    CHECK(session.engine.compensated_latency() == total);
    const RenderedChannels dry = Session(clip).play(mix[0].size());
    CHECK(same_sound(mix[0], dry[0], total, settled));
    CHECK(same_sound(mix[1], dry[1], total, settled));
}

TEST_CASE("What modulates a track's strip is in time with its sound in each Send",
          "[engine][LAT-4][MOD-14][SEND-4][SEND-5][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 10 * block;
    const int moved = GENERATE(0, 1, 2);
    const bool pre_fader = GENERATE(false, true);
    // Plugins on the Return, so the Send's sound is earlier than what the track itself
    // brings to Main; or later than what it brings to its Group, with plugins on the
    // outer Group and on what else goes into the Return.
    const int where = GENERATE(0, 1);
    CAPTURE(moved, pre_fader, where);
    const auto play = [&](bool latent) {
        Session session(test_clip(frames));
        Project& project = session.project;
        const TrackId track = where == 0 ? session.direct : session.in_inner;
        project.set_send_level(track, session.second, 0.0);
        project.set_send_pre_fader(track, session.second, pre_fader);
        const ModulatorId lfo = project.add_lfo();
        project.set_lfo_rate(lfo, 20.0);
        if (moved == 0) {
            (void)project.add_offset(lfo, TrackVolumeDestination{track}, -0.4);
        } else if (moved == 1) {
            (void)project.add_offset(lfo, TrackPanDestination{track}, 0.5);
        } else {
            (void)project.add_offset(lfo, TrackMuteDestination{track}, 1.0);
        }
        if (latent && where == 0) {
            (void)session.make_late(session.second, 2);
        } else if (latent) {
            (void)session.make_late(session.sending, 2);
            (void)session.make_late(session.outer, 2);
        }
        return session.play(frames);
    };
    const RenderedChannels on_time = play(false);
    const RenderedChannels late = play(true);
    CHECK(same_sound(late[0], on_time[0], 2 * latency));
    CHECK(same_sound(late[1], on_time[1], 2 * latency));
}

TEST_CASE("A Send that is turned up while its sound is held back comes in without a click",
          "[engine][LAT-4][SEND-7][RT-2][test_plugins][TEST-5]")
{
    Session session(constant(100 * block, 0.25f));
    // All else that goes into the Return is later than this by more than a fade.
    (void)session.make_late(session.sending, 4);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    (void)renderer.render(8 * block);
    std::vector<float> heard = renderer.render(block)[0];
    const float before = heard.back();
    session.project.set_send_level(session.direct, session.second, 0.0);
    session.engine.update(session.project);
    if (GENERATE(false, true)) { // an edit comes before its sound does
        const std::vector<float> between = renderer.render(block)[0];
        heard.insert(heard.end(), between.begin(), between.end());
        (void)session.project.add_return("another");
        session.engine.update(session.project);
    }
    const std::vector<float> after = renderer.render(12 * block)[0];
    heard.insert(heard.end(), after.begin(), after.end());
    CHECK(after.back() > before + 0.05f);
    CHECK(largest_step(heard) < 0.01f);
}

TEST_CASE("What modulates a Send's strip goes on without a click when the latency changes",
          "[engine][LAT-2][LAT-4][MOD-14][RT-2][test_plugins][TEST-5]")
{
    Session session(constant(100 * block, 0.25f));
    Project& project = session.project;
    project.set_send_level(session.direct, session.second, 0.0);
    const ModulatorId lfo = project.add_lfo();
    project.set_lfo_rate(lfo, 20.0);
    (void)project.add_offset(lfo, TrackVolumeDestination{session.direct}, -0.4);
    (void)project.add_offset(lfo, TrackPanDestination{session.direct}, 0.5);
    // Silent itself, but the Return waits for it.
    const TrackId silent = project.add_audio_track("silent");
    project.set_send_level(silent, session.second, 0.0);

    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(project);
    session.launch_all();
    RenderedChannels heard = renderer.render(8 * block);
    const std::size_t from = heard[0].size() - 1;
    const DeviceId effect = session.make_late(silent);
    session.engine.update(project);
    append(heard, renderer.render(5 * block));
    CHECK(session.engine.compensated_latency() == latency);
    project.remove_device(silent, effect);
    session.engine.update(project);
    append(heard, renderer.render(5 * block));
    CHECK(session.engine.compensated_latency() == 0);
    for (const std::vector<float>& channel : heard) {
        CHECK(largest_step({channel.begin() + static_cast<std::ptrdiff_t>(from), channel.end()})
              < 0.01f);
    }
}
