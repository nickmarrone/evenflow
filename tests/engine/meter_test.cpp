// SPDX-License-Identifier: AGPL-3.0-or-later

// The meters' measurements: peak and RMS of each track after its strip, and
// of Main after Main volume, rendered offline through the engine, and the
// meter itself (MIX-5, SIG-2).

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/level_meter.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <thread>
#include <vector>

using Catch::Approx;
using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::db_to_gain;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::level_to_db;
using evenflow::engine::LevelMeter;
using evenflow::engine::LevelReading;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::PublishedLevel;
using evenflow::engine::Project;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr double sample_rate = 48000.0;
constexpr double inf = std::numeric_limits<double>::infinity();
const AudioFormat stereo{.sample_rate = sample_rate, .max_block_frames = 64, .output_channels = 2};
const std::size_t slot_frames = LevelMeter::slot_frames_for(sample_rate);
constexpr std::size_t window_frames = 14400; // 300 ms at 48 kHz
// Long enough for any gain ramp to have finished.
constexpr std::size_t settled_after = 960; // 20 ms

// A 1 kHz sine of the given amplitude: a whole number of periods in 48 frames,
// with a sample on its crest.
std::vector<float> sine(std::size_t frames, double amplitude)
{
    std::vector<float> samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(
            amplitude * std::sin(2.0 * std::numbers::pi * static_cast<double>(n) / 48.0));
    }
    return samples;
}

// A track at unity (see unity_level.hpp) playing `samples`, and an engine.
struct Meters {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    TrackId track;
    ClipId clip;

    explicit Meters(const std::vector<float>& samples)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        track = evenflow::test::add_unity_track(project, "Audio");
        const auto file = sources.write("level.wav", float_wav_file(48000, {samples}));
        clip = project.import_audio_clip(track, 0, file).id;
        engine.update(project);
    }
};

} // namespace

TEST_CASE("The meter measures peak and RMS of each channel", "[engine][MIX-5]")
{
    LevelMeter meter;
    meter.configure(slot_frames);
    for (std::size_t n = 0; n < window_frames + 1000; ++n) {
        meter.add(0.5, -0.25);
    }
    const LevelReading reading = meter.take();
    CHECK(reading.peak_left == 0.5);
    CHECK(reading.peak_right == 0.25);
    CHECK(reading.rms_left == Approx(0.5).epsilon(1e-12));
    CHECK(reading.rms_right == Approx(0.25).epsilon(1e-12));

    // The peaks start again after a reading; the RMS is of the window.
    const LevelReading next = meter.take();
    CHECK(next.peak_left == 0.0);
    CHECK(next.peak_right == 0.0);
    CHECK(next.rms_left == Approx(0.5).epsilon(1e-12));
}

TEST_CASE("The meter reads the same however the signal is cut up", "[engine][MIX-5]")
{
    const std::size_t frames = 2 * window_frames + 100;
    std::vector<double> left(frames);
    std::vector<double> right(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        left[n] = std::sin(0.01 * static_cast<double>(n));
        right[n] = -0.5 * std::sin(0.013 * static_cast<double>(n));
    }
    LevelMeter whole;
    whole.configure(slot_frames);
    whole.add(left.data(), right.data(), frames);
    LevelMeter one_by_one;
    one_by_one.configure(slot_frames);
    LevelMeter scaled; // in blocks that do not fit the window's slots
    scaled.configure(slot_frames);
    for (std::size_t n = 0; n < frames; ++n) {
        one_by_one.add(left[n], right[n]);
    }
    for (std::size_t n = 0; n < frames; n += 700) {
        scaled.add_each(
            std::min<std::size_t>(700, frames - n),
            [&](std::size_t at) noexcept { return left[n + at]; },
            [&](std::size_t at) noexcept { return right[n + at]; });
    }
    const LevelReading reading = whole.take();
    CHECK(one_by_one.take() == reading);
    CHECK(scaled.take() == reading);
}

TEST_CASE("The RMS window is 300 ms: the signal before it is forgotten", "[engine][MIX-5]")
{
    LevelMeter meter;
    meter.configure(slot_frames);
    for (std::size_t n = 0; n < window_frames; ++n) {
        meter.add(1.0, 1.0);
    }
    CHECK(meter.take().rms_left == Approx(1.0).epsilon(1e-12));
    // Half a window of silence: about half the energy is left.
    meter.add_silence(window_frames / 2);
    CHECK(meter.take().rms_left == Approx(std::sqrt(0.5)).epsilon(0.05));
    // A whole window and a bit more: nothing is left.
    meter.add_silence(window_frames + slot_frames);
    CHECK(meter.take().rms_left == 0.0);
}

TEST_CASE("Silence added cheaply reads like silence added sample by sample", "[engine][MIX-5]")
{
    LevelMeter a;
    LevelMeter b;
    a.configure(slot_frames);
    b.configure(slot_frames);
    for (std::size_t n = 0; n < 5000; ++n) {
        a.add(0.3, 0.1);
        b.add(0.3, 0.1);
    }
    a.add_silence(7777);
    for (std::size_t n = 0; n < 7777; ++n) {
        b.add(0.0, 0.0);
    }
    CHECK(a.take() == b.take());
}

TEST_CASE("A published peak stays until it is read, however many blocks pass",
          "[engine][MIX-5]")
{
    PublishedLevel published;
    published.publish({.peak_left = 3.0, .peak_right = 1.0, .rms_left = 0.5, .rms_right = 0.25});
    published.publish({.peak_left = 0.1, .peak_right = 0.2, .rms_left = 0.0, .rms_right = 0.0});
    const LevelReading reading = published.read();
    CHECK(reading.peak_left == 3.0);
    CHECK(reading.peak_right == 1.0);
    CHECK(reading.rms_left == 0.0); // the latest
    const LevelReading next = published.read();
    CHECK(next.peak_left == 0.0);
    CHECK(next.peak_right == 0.0);
}

TEST_CASE("A level is read in decibels", "[engine][MIX-5][SIG-2]")
{
    CHECK(level_to_db(1.0) == 0.0);
    CHECK(level_to_db(db_to_gain(6.0)) == Approx(6.0));
    CHECK(level_to_db(2.0) == Approx(6.0206).margin(1e-4));
    CHECK(level_to_db(0.5) == Approx(-6.0206).margin(1e-4));
    CHECK(level_to_db(0.0) == -inf);
}

TEST_CASE("A +6 dBFS signal reads +6 dB on a track's meter and on Main's",
          "[engine][MIX-5][SIG-2]")
{
    const double amplitude = db_to_gain(6.0);
    Meters meters(sine(48000, amplitude));
    OfflineRenderer renderer(meters.engine, stereo);
    REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
    (void)renderer.render(window_frames + 2000);

    const LevelReading track = meters.engine.track_level(meters.track);
    CHECK(level_to_db(track.peak_left) == Approx(6.0).margin(0.001));
    CHECK(level_to_db(track.peak_right) == Approx(6.0).margin(0.001));
    CHECK(track.peak_left > 1.0);
    // A sine's RMS is 3.01 dB below its peak.
    CHECK(level_to_db(track.rms_left) == Approx(6.0 - 3.0103).margin(0.01));
    CHECK(level_to_db(track.rms_right) == Approx(6.0 - 3.0103).margin(0.01));

    const LevelReading main = meters.engine.main_level();
    CHECK(level_to_db(main.peak_left) == Approx(6.0).margin(0.001));
    CHECK(level_to_db(main.peak_right) == Approx(6.0).margin(0.001));
    CHECK(level_to_db(main.rms_left) == Approx(6.0 - 3.0103).margin(0.01));
}

TEST_CASE("A level above +6 dBFS is not clipped on the way to the meter", "[engine][MIX-5][SIG-2]")
{
    Meters meters(std::vector<float>(48000, 8.0f)); // +18 dBFS
    OfflineRenderer renderer(meters.engine, stereo);
    REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
    (void)renderer.render(window_frames + 2000);
    const LevelReading main = meters.engine.main_level();
    CHECK(level_to_db(main.peak_left) == Approx(18.0618).margin(0.001));
    CHECK(level_to_db(main.rms_left) == Approx(18.0618).margin(0.001));
}

TEST_CASE("Tracks adding up past 0 dBFS read the sum on Main, and each its own",
          "[engine][MIX-5][SIG-2][SIG-4]")
{
    Meters meters(std::vector<float>(48000, 0.75f));
    const TrackId other = evenflow::test::add_unity_track(meters.project, "Other");
    const auto file =
        meters.sources.write("other.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    const ClipId other_clip = meters.project.import_audio_clip(other, 0, file).id;
    meters.engine.update(meters.project);
    OfflineRenderer renderer(meters.engine, stereo);
    REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
    REQUIRE(meters.engine.launch_clip(other, other_clip));
    (void)renderer.render(window_frames + 2000);

    CHECK(meters.engine.track_level(meters.track).peak_left == Approx(0.75).epsilon(1e-6));
    CHECK(meters.engine.track_level(other).peak_left == Approx(0.5).epsilon(1e-6));
    const LevelReading main = meters.engine.main_level();
    CHECK(main.peak_left == Approx(1.25).epsilon(1e-6));
    CHECK(main.rms_left == Approx(1.25).epsilon(1e-6));
}

TEST_CASE("A track's meter is after its strip: volume, pan, mute and solo", "[engine][MIX-5]")
{
    Meters meters(std::vector<float>(480000, 0.5f));
    OfflineRenderer renderer(meters.engine, stereo);
    REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
    const auto settle = [&] {
        (void)renderer.render(window_frames + settled_after);
        return meters.engine.track_level(meters.track);
    };

    // Volume.
    meters.project.set_track_volume(meters.track, -6.0);
    meters.engine.update_mixer(meters.project);
    (void)settle();
    // (The unity track's +3 dB is replaced by -6 dB; the centre is 3 dB down.)
    CHECK(settle().peak_left
          == Approx(0.5 * evenflow::engine::pan_gains(0.0).left * db_to_gain(-6.0)).epsilon(1e-6));

    // Hard left: all on the left channel, none on the right.
    meters.project.set_track_volume(meters.track, 0.0);
    meters.project.set_track_pan(meters.track, -1.0);
    meters.engine.update_mixer(meters.project);
    (void)settle();
    const LevelReading left = settle();
    CHECK(left.peak_left == 0.5);
    CHECK(left.rms_left == Approx(0.5).epsilon(1e-9));
    CHECK(left.peak_right == 0.0);
    CHECK(left.rms_right == 0.0);

    // Muted: the track adds nothing to Main, so nothing shows.
    meters.project.set_track_mute(meters.track, true);
    meters.engine.update_mixer(meters.project);
    (void)settle();
    (void)meters.engine.main_level();
    const LevelReading muted = settle();
    CHECK(muted.peak_left == 0.0);
    CHECK(muted.rms_left == 0.0);
    CHECK(meters.engine.main_level().peak_left == 0.0);
}

TEST_CASE("Main's meter is after Main volume, a track's is not", "[engine][MIX-5][MIX-7]")
{
    Meters meters(std::vector<float>(480000, 0.5f));
    OfflineRenderer renderer(meters.engine, stereo);
    REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
    meters.project.set_main_volume(-12.0);
    meters.engine.update_mixer(meters.project);
    (void)renderer.render(window_frames + settled_after);
    (void)meters.engine.main_level();
    (void)renderer.render(window_frames);

    CHECK(meters.engine.track_level(meters.track).rms_left == Approx(0.5).epsilon(1e-6));
    const LevelReading main = meters.engine.main_level();
    CHECK(main.peak_left == Approx(0.5 * db_to_gain(-12.0)).epsilon(1e-6));
    CHECK(main.rms_left == Approx(0.5 * db_to_gain(-12.0)).epsilon(1e-6));
}

TEST_CASE("A peak is held until the meter is read, and a reading starts the next",
          "[engine][MIX-5]")
{
    // A short burst, then silence.
    std::vector<float> samples(200, 0.0f);
    samples[10] = 2.0f;
    Meters meters(samples);
    OfflineRenderer renderer(meters.engine, stereo);
    REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
    // Many blocks pass between the burst and the first read.
    (void)renderer.render(20000);
    const LevelReading first = meters.engine.track_level(meters.track);
    CHECK(first.peak_left == Approx(2.0).epsilon(1e-6));
    CHECK(first.peak_right == Approx(2.0).epsilon(1e-6));
    (void)renderer.render(1000);
    const LevelReading second = meters.engine.track_level(meters.track);
    CHECK(second.peak_left == 0.0);
    CHECK(second.rms_left == 0.0); // 300 ms later the burst is out of the window
}

TEST_CASE("The RMS is the same whatever the block size", "[engine][MIX-5]")
{
    const auto rms_with_block = [](std::uint32_t block) {
        Meters meters(sine(48000, 0.8));
        OfflineRenderer renderer(
            meters.engine,
            AudioFormat{.sample_rate = sample_rate, .max_block_frames = block, .output_channels = 2});
        REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
        (void)renderer.render(window_frames);
        return meters.engine.main_level().rms_left;
    };
    CHECK(rms_with_block(64) == Approx(rms_with_block(500)).epsilon(1e-9));
    CHECK(rms_with_block(64) == Approx(rms_with_block(37)).epsilon(1e-9));
}

TEST_CASE("A meter keeps reading across an edit that replaces the render graph",
          "[engine][MIX-5][RT-2]")
{
    Meters meters(std::vector<float>(480000, 0.5f));
    OfflineRenderer renderer(meters.engine, stereo);
    REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
    (void)renderer.render(window_frames);
    // An edit compiles a new graph; the meter carries over rather than
    // starting again from silence.
    (void)meters.project.add_audio_track("New");
    meters.engine.update(meters.project);
    (void)renderer.render(64);
    const LevelReading reading = meters.engine.track_level(meters.track);
    CHECK(reading.peak_left == Approx(0.5).epsilon(1e-6));
    CHECK(reading.rms_left == Approx(0.5).epsilon(1e-3));
}

TEST_CASE("A peak not read yet is held across an edit", "[engine][MIX-5][RT-2]")
{
    // A short burst, then silence.
    std::vector<float> samples(200, 0.0f);
    samples[10] = 2.0f;
    Meters meters(samples);
    OfflineRenderer renderer(meters.engine, stereo);
    REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
    (void)renderer.render(6400);
    (void)meters.project.add_audio_track("New");
    meters.engine.update(meters.project);
    (void)renderer.render(640);
    const LevelReading reading = meters.engine.track_level(meters.track);
    CHECK(reading.peak_left == Approx(2.0).epsilon(1e-6));
    CHECK(reading.peak_right == Approx(2.0).epsilon(1e-6));
}

TEST_CASE("A track with nothing playing, and one the engine does not have, read silence",
          "[engine][MIX-5][SIG-3]")
{
    Meters meters(std::vector<float>(4800, 0.5f));
    OfflineRenderer renderer(meters.engine, stereo);
    (void)renderer.render(1000);
    CHECK(meters.engine.track_level(meters.track) == LevelReading{});
    CHECK(meters.engine.main_level() == LevelReading{});
    CHECK(meters.engine.track_level(TrackId{999}) == LevelReading{});
}

TEST_CASE("The meters can be read from another thread while the engine renders",
          "[engine][MIX-5][RT-1]")
{
    Meters meters(sine(48000, 1.5));
    OfflineRenderer renderer(meters.engine, stereo);
    REQUIRE(meters.engine.launch_clip(meters.track, meters.clip));
    double highest = 0.0;
    std::thread ui([&] {
        for (int i = 0; i < 2000; ++i) {
            highest = std::max(highest, meters.engine.main_level().peak_left);
            highest = std::max(highest, meters.engine.track_level(meters.track).peak_left);
        }
    });
    for (int i = 0; i < 200; ++i) {
        (void)renderer.render(480);
    }
    ui.join();
    CHECK(highest <= 1.5 * (1.0 + 1e-6));
}
