// SPDX-License-Identifier: AGPL-3.0-or-later

// Launching and stopping audio clips from Slots, and edits to the Project
// while they play, rendered offline through the engine.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

using evenflow::engine::AudioData;
using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::RenderedChannels;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr double sample_rate = 48000.0;
const AudioFormat stereo{.sample_rate = sample_rate, .max_block_frames = 64, .output_channels = 2};
// How long fades last at this rate.
const auto fade_frames = static_cast<std::size_t>(std::lround(sample_rate * Engine::fade_seconds));
// "A few milliseconds" (RT-2): everything faded is silent this long after.
constexpr std::size_t silent_after = 480; // 10 ms

using Channels = std::vector<std::vector<float>>;

std::vector<float> constant(std::size_t frames, float value)
{
    return std::vector<float>(frames, value);
}

std::vector<float> sine(std::size_t frames, double frequency, double amplitude)
{
    std::vector<float> samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(
            amplitude * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(n) / sample_rate));
    }
    return samples;
}

// The largest jump between neighbouring samples in [from, to): a click is a
// jump far larger than the signal's own.
float largest_step(const std::vector<float>& samples, std::size_t from, std::size_t to)
{
    float largest = 0.0f;
    for (std::size_t n = std::max<std::size_t>(from, 1); n < std::min(to, samples.size()); ++n) {
        largest = std::max(largest, std::abs(samples[n] - samples[n - 1]));
    }
    return largest;
}

bool silent(const std::vector<float>& samples, std::size_t from, std::size_t to)
{
    return std::all_of(samples.begin() + static_cast<std::ptrdiff_t>(from),
                       samples.begin() + static_cast<std::ptrdiff_t>(std::min(to, samples.size())),
                       [](float sample) { return sample == 0.0f; });
}

std::vector<float> joined(const std::vector<float>& a, const std::vector<float>& b)
{
    std::vector<float> both = a;
    both.insert(both.end(), b.begin(), b.end());
    return both;
}

// A Project with one Audio Track, and an engine playing it. Launches and
// stops take effect at once: launch quantization has tests of its own.
struct Grid {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = evenflow::test::add_unity_track(project, "Audio 1");
    Engine engine;

    Grid() { project.set_launch_quantization(LaunchQuantization::none()); }

    // Imports a 48 kHz float WAV file holding `channels` into a Slot.
    ClipId import(std::size_t scene, const std::string& name, const Channels& channels)
    {
        const auto file = sources.write(name + ".wav", float_wav_file(48000, channels));
        const auto& clip = project.import_audio_clip(track, scene, file);
        // The overview is computed in the background and briefly shares the
        // audio: let it finish, so tests that count the audio's owners are
        // not racing it.
        while (!clip.overview->complete()) {
            std::this_thread::yield();
        }
        return clip.id;
    }
};

} // namespace

TEST_CASE("Launching a clip plays its file from the start to the end", "[engine][GRID-3][AUD-1]")
{
    Grid grid;
    std::vector<float> left(1000);
    std::vector<float> right(1000);
    for (std::size_t n = 0; n < left.size(); ++n) {
        left[n] = static_cast<float>(n + 1) / 1024.0f;
        right[n] = -left[n] / 2.0f;
    }
    const ClipId clip = grid.import(0, "ramp", {left, right});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);

    const auto before = renderer.render(100);
    CHECK(silent(before[0], 0, 100));
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());

    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto first = renderer.render(500);
    CHECK(grid.engine.playback(grid.track).clip == clip);
    CHECK(grid.engine.playback(grid.track).progress == Catch::Approx(0.5));
    const auto rest = renderer.render(1000);

    // Every sample of the file, from its first, exactly as stored...
    const auto played_left = joined(first[0], rest[0]);
    const auto played_right = joined(first[1], rest[1]);
    CHECK(std::vector<float>(played_left.begin(), played_left.begin() + 1000) == left);
    CHECK(std::vector<float>(played_right.begin(), played_right.begin() + 1000) == right);
    // ...then, without a loop, the clip stops at its end.
    CHECK(silent(played_left, 1000, 1500));
    CHECK(silent(played_right, 1000, 1500));
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());
}

TEST_CASE("A mono clip plays equally on both sides", "[engine][TRK-4]")
{
    Grid grid;
    const auto samples = sine(2000, 441.0, 0.5);
    const ClipId clip = grid.import(0, "mono", {samples});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);

    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto played = renderer.render(2000);
    CHECK(played[0] == samples);
    CHECK(played[1] == samples);
}

TEST_CASE("Stopping a track silences its clip after a short fade", "[engine][GRID-3][RT-2]")
{
    Grid grid;
    const ClipId clip = grid.import(0, "level", {constant(48000, 0.5f)});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto playing = renderer.render(1000);
    REQUIRE(playing[0].back() == 0.5f);

    REQUIRE(grid.engine.stop_track(grid.track));
    const auto stopped = renderer.render(2000);

    const auto both = joined(playing[0], stopped[0]);
    // No click: a fade, not a cut from 0.5 to 0.
    CHECK(largest_step(both, 999, 3000) <= 0.5f / static_cast<float>(fade_frames) * 1.01f);
    CHECK(stopped[0][0] < 0.5f);
    CHECK(silent(stopped[0], silent_after, 2000));
    CHECK(silent(stopped[1], silent_after, 2000));
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());
}

TEST_CASE("Launching a clip replaces the one its track was playing", "[engine][GRID-2][RT-2]")
{
    Grid grid;
    const ClipId first = grid.import(0, "first", {constant(48000, 0.5f)});
    const auto second_samples = sine(9600, 300.0, 0.25);
    const ClipId second = grid.import(1, "second", {second_samples});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, first));
    (void)renderer.render(1000);

    REQUIRE(grid.engine.launch_clip(grid.track, second));
    const auto replaced = renderer.render(4800);

    // The second clip starts on the first sample from its start; the first
    // fades out over it rather than stopping dead.
    CHECK(grid.engine.playback(grid.track).clip == second);
    CHECK(replaced[0][0] > second_samples[0]);
    for (std::size_t n = silent_after; n < 4800; ++n) {
        REQUIRE(replaced[0][n] == second_samples[n]);
    }
    for (std::size_t n = 1; n < fade_frames; ++n) {
        // What the first clip still adds shrinks, sample by sample.
        REQUIRE(replaced[0][n] - second_samples[n] < replaced[0][n - 1] - second_samples[n - 1]);
    }
}

TEST_CASE("Launching the playing clip again restarts it", "[engine][GRID-2]")
{
    Grid grid;
    const ClipId clip = grid.import(0, "level", {constant(4800, 0.5f)});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    (void)renderer.render(1000);

    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    (void)renderer.render(100);
    CHECK(grid.engine.playback(grid.track).progress == Catch::Approx(100.0 / 4800));
}

TEST_CASE("Adding a clip while another plays leaves its sound untouched", "[engine][RT-2][GRID-1]")
{
    Grid grid;
    const auto samples = sine(9600, 440.0, 0.5);
    const ClipId clip = grid.import(0, "tone", {samples});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto before = renderer.render(1000);

    SECTION("in another Slot of the track")
    {
        (void)grid.import(3, "other", {constant(100, 0.25f)});
    }
    SECTION("on a new track")
    {
        const TrackId added = evenflow::test::add_unity_track(grid.project, "Audio 2");
        const auto file = grid.sources.write("other.wav", float_wav_file(48000, {constant(100, 0.25f)}));
        (void)grid.project.import_audio_clip(added, 0, file);
    }
    grid.engine.update(grid.project);
    const auto after = renderer.render(4000);

    // Bit for bit what the clip would have played with no edit at all.
    const auto played = joined(before[0], after[0]);
    CHECK(played == std::vector<float>(samples.begin(), samples.begin() + 5000));
    CHECK(grid.engine.playback(grid.track).clip == clip);
}

TEST_CASE("Removing the playing clip fades it out without a click", "[engine][RT-2]")
{
    Grid grid;
    const ClipId clip = grid.import(2, "level", {constant(48000, 0.5f), constant(48000, -0.5f)});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto before = renderer.render(1000);

    SECTION("by emptying its Slot")
    {
        grid.project.remove_clip(grid.track, 2);
    }
    SECTION("by importing another clip over it")
    {
        (void)grid.import(2, "other", {constant(100, 0.25f)});
    }
    grid.engine.update(grid.project);
    const auto after = renderer.render(2000);

    const float largest_fade_step = 0.5f / static_cast<float>(fade_frames) * 1.01f;
    for (std::size_t c = 0; c < 2; ++c) {
        const auto played = joined(before[c], after[c]);
        CHECK(largest_step(played, 999, 3000) <= largest_fade_step);
        CHECK(silent(after[c], silent_after, 2000));
    }
    CHECK(std::abs(after[0][0]) > 0.4f); // it fades, rather than vanishing at once
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());
}

TEST_CASE("Removing a clip that is not playing leaves the sound untouched", "[engine][RT-2]")
{
    Grid grid;
    const auto samples = sine(9600, 440.0, 0.5);
    const ClipId clip = grid.import(0, "tone", {samples});
    (void)grid.import(1, "other", {constant(100, 0.25f)});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto before = renderer.render(1000);

    grid.project.remove_clip(grid.track, 1);
    grid.engine.update(grid.project);
    const auto after = renderer.render(1000);

    CHECK(joined(before[0], after[0]) == std::vector<float>(samples.begin(), samples.begin() + 2000));
}

TEST_CASE("Transport Stop stops every clip; they stay stopped on Play", "[engine][TR-2][GRID-3]")
{
    Grid grid;
    const ClipId clip = grid.import(0, "level", {constant(48000, 0.5f)});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto before = renderer.render(1000);

    REQUIRE(grid.engine.transport().stop());
    const auto stopped = renderer.render(1000);
    CHECK(largest_step(joined(before[0], stopped[0]), 999, 2000)
          <= 0.5f / static_cast<float>(fade_frames) * 1.01f);
    CHECK(silent(stopped[0], silent_after, 1000));
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());

    REQUIRE(grid.engine.transport().play());
    const auto resumed = renderer.render(1000);
    CHECK(silent(resumed[0], 0, 1000));
}

TEST_CASE("Launching a clip while the transport is stopped starts it", "[engine][TR-3]")
{
    Grid grid;
    const ClipId clip = grid.import(0, "level", {constant(4800, 0.5f)});
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);
    (void)renderer.render(100);
    REQUIRE_FALSE(grid.engine.transport().state().playing);

    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto played = renderer.render(100);

    CHECK(grid.engine.transport().state().playing);
    CHECK(played[0][0] == 0.5f);
}

TEST_CASE("Launching a clip that is not on the track does nothing", "[engine][GRID-3]")
{
    Grid grid;
    const ClipId clip = grid.import(0, "level", {constant(4800, 0.5f)});
    const TrackId other = evenflow::test::add_unity_track(grid.project, "Audio 2");
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);

    REQUIRE(grid.engine.launch_clip(other, clip));
    REQUIRE(grid.engine.launch_clip(grid.track, ClipId{12345}));
    REQUIRE(grid.engine.stop_track(TrackId{12345}));
    const auto played = renderer.render(500);

    CHECK(silent(played[0], 0, 500));
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());
    CHECK_FALSE(grid.engine.playback(other).clip.has_value());
    CHECK_FALSE(grid.engine.playback(TrackId{12345}).clip.has_value());
}

TEST_CASE("Clips on several tracks play together", "[engine][GRID-1]")
{
    Grid grid;
    const ClipId first = grid.import(0, "first", {constant(4800, 0.25f)});
    const TrackId second_track = evenflow::test::add_unity_track(grid.project, "Audio 2");
    const auto file = grid.sources.write("second.wav", float_wav_file(48000, {constant(4800, 0.5f)}));
    const ClipId second = grid.project.import_audio_clip(second_track, 0, file).id;
    grid.engine.update(grid.project);
    OfflineRenderer renderer(grid.engine, stereo);

    REQUIRE(grid.engine.launch_clip(grid.track, first));
    REQUIRE(grid.engine.launch_clip(second_track, second));
    const auto played = renderer.render(1000);

    CHECK(played[0][0] == 0.75f);
    CHECK(played[1][999] == 0.75f);
    CHECK(grid.engine.playback(grid.track).clip == first);
    CHECK(grid.engine.playback(second_track).clip == second);
}

TEST_CASE("The audio of removed clips is freed on the UI thread once played out",
          "[engine][RT-1][RT-2]")
{
    Grid grid;
    const ClipId clip = grid.import(0, "level", {constant(48000, 0.5f)});
    const std::weak_ptr<const AudioData> audio = grid.project.track(grid.track).slots[0].clip->audio;
    grid.engine.update(grid.project);

    SECTION("after it fades out")
    {
        OfflineRenderer renderer(grid.engine, stereo);
        REQUIRE(grid.engine.launch_clip(grid.track, clip));
        (void)renderer.render(1000);

        grid.project.remove_clip(grid.track, 0);
        grid.engine.update(grid.project);
        (void)renderer.render(64);
        grid.engine.reclaim();
        // Still fading out: the audio thread holds on to it.
        CHECK_FALSE(audio.expired());

        (void)renderer.render(silent_after);
        grid.engine.reclaim();
        CHECK(audio.expired());
    }
    SECTION("at once if the audio thread never saw it")
    {
        grid.project.remove_clip(grid.track, 0);
        grid.engine.update(grid.project);
        CHECK(audio.expired());
    }
}

TEST_CASE("Edits, launches and stops race the audio thread safely", "[engine][RT-1][RT-2]")
{
    // The audio thread renders blocks as fast as it can while this thread
    // edits the Project, launches and stops clips and reads the playback
    // state. ThreadSanitizer checks the hand-offs, RealtimeSanitizer the audio
    // thread.
    Grid grid;
    const ClipId tone = grid.import(0, "tone", {sine(4800, 440.0, 0.5)});
    const auto other_file =
        grid.sources.write("other.wav", float_wav_file(48000, {constant(2400, 0.25f), constant(2400, 0.1f)}));
    grid.engine.update(grid.project);
    grid.engine.prepare(stereo);

    std::atomic<bool> running{true};
    std::atomic<std::uint64_t> blocks{0};
    std::thread audio([&] {
        std::vector<float> left(64);
        std::vector<float> right(64);
        const std::vector<float*> outputs{left.data(), right.data()};
        while (running.load(std::memory_order_relaxed)) {
            grid.engine.process({.inputs = {}, .outputs = outputs, .frames = 64});
            blocks.fetch_add(1, std::memory_order_relaxed);
        }
    });

    std::weak_ptr<const AudioData> other;
    for (int i = 0; i < 200; ++i) {
        const auto scene = static_cast<std::size_t>(1 + i % 4);
        const auto& clip = grid.project.import_audio_clip(grid.track, scene, other_file);
        const ClipId added = clip.id;
        other = clip.audio;
        grid.engine.update(grid.project);
        (void)grid.engine.launch_clip(grid.track, i % 2 == 0 ? tone : added);
        if (i % 7 == 0) {
            (void)grid.engine.stop_track(grid.track);
        }
        if (i % 5 == 0) {
            grid.project.remove_clip(grid.track, scene);
            grid.engine.update(grid.project);
        }
        (void)grid.engine.playback(grid.track);
        grid.engine.reclaim();
        std::this_thread::yield();
    }
    // Remove every clip of the other file, and let the audio thread take the
    // last graph and finish its fades.
    for (std::size_t scene = 1; scene < 5; ++scene) {
        grid.project.remove_clip(grid.track, scene);
    }
    grid.engine.update(grid.project);
    const std::uint64_t seen = blocks.load();
    while (blocks.load() < seen + 64) {
        std::this_thread::yield();
    }
    running = false;
    audio.join();
    grid.engine.release();
    grid.engine.reclaim();

    // No graph was leaked: nothing holds the other file's audio any more.
    CHECK(other.expired());
}
