// SPDX-License-Identifier: AGPL-3.0-or-later

// Stretched clips in High quality (AUD-30): time and pitch change
// independently, the stretcher's latency is compensated (AUD-34), and a
// playing clip changes mode without a click (AUD-48). Rendered offline
// through the engine.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::QuantizationGrid;
using evenflow::engine::StretchMode;
using evenflow::engine::Tempo;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

using Samples = std::vector<float>;

constexpr std::uint32_t rate = 48000;
// One bar of 4/4 at 120 BPM: a beat is 24 000 frames.
constexpr std::size_t bar_frames = 96'000;
constexpr std::size_t beat_frames = 24'000;
// At 100 BPM a beat lasts 28 800 frames: the clip is stretched by 1.2.
constexpr std::size_t slow_beat_frames = 28'800;

// A sine of `frequency` at half scale, sounding for the first `on` frames of
// every `period` (all of them by default).
Samples tone(double frequency, std::size_t frames, std::size_t period = 1,
             std::size_t on = 1)
{
    Samples samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        if (n % period < on) {
            samples[n] = static_cast<float>(
                0.5 * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(n)
                               / static_cast<double>(rate)));
        }
    }
    return samples;
}

// The first frame in [from, to) louder than `level`, or `to`.
std::size_t onset(const Samples& samples, std::size_t from, std::size_t to, float level = 0.1f)
{
    for (std::size_t n = from; n < to && n < samples.size(); ++n) {
        if (std::abs(samples[n]) > level) {
            return n;
        }
    }
    return to;
}

// How many times the signal crosses zero, upwards, in [from, to).
int upward_crossings(const Samples& samples, std::size_t from, std::size_t to)
{
    int crossings = 0;
    for (std::size_t n = from + 1; n < to; ++n) {
        if (samples[n - 1] < 0.0f && samples[n] >= 0.0f) {
            ++crossings;
        }
    }
    return crossings;
}

// The largest step from one frame to the next.
float largest_step(const Samples& samples)
{
    float largest = 0.0f;
    for (std::size_t n = 1; n < samples.size(); ++n) {
        largest = std::max(largest, std::abs(samples[n] - samples[n - 1]));
    }
    return largest;
}

// One Audio Track holding one bar of `source` at 120 BPM, fitted (so
// stretched and looping) and in High quality, played at 100 BPM.
struct HighQuality {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = evenflow::test::add_unity_track(project, "Audio 1");
    ClipId clip{};
    Engine engine;
    OfflineRenderer renderer;
    Samples heard;

    explicit HighQuality(const Samples& source, std::uint32_t block = 512)
        : renderer(engine, AudioFormat{.sample_rate = rate,
                                       .max_block_frames = block,
                                       .output_channels = 2})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto file = sources.write("bar.wav", float_wav_file(rate, {source}));
        clip = project.import_audio_clip(track, 0, file, true).id;
        project.set_clip_stretch_mode(project.clip_at(track, 0), StretchMode::high_quality);
        engine.transport().set_tempo(Tempo::from_bpm(100.0));
        engine.update(project);
    }

    void edited() { engine.update(project); }

    // Renders `frames` more frames, keeping the left channel.
    void take(std::size_t frames)
    {
        const auto part = renderer.render(frames);
        heard.insert(heard.end(), part[0].begin(), part[0].end());
    }
};

} // namespace

TEST_CASE("A clip in High quality starts on its launch sample", "[engine][AUD-30][AUD-34]")
{
    // A burst of tone on the first half of every beat.
    HighQuality grid(tone(440.0, bar_frames, beat_frames, beat_frames / 2));

    SECTION("launched at once")
    {
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        grid.take(4 * slow_beat_frames);
        // The first burst starts with the block, to within a millisecond: the
        // stretcher's own delay (tens of milliseconds) is taken out. The
        // others are on their beats at 100 BPM to within 2 ms, as Rubber Band
        // itself puts an onset in the middle of a sound up to 70 frames early
        // at this ratio.
        CHECK(onset(grid.heard, 0, 1000) <= 48);
        for (std::size_t beat = 1; beat < 4; ++beat) {
            const std::size_t expected = beat * slow_beat_frames;
            const std::size_t heard = onset(grid.heard, expected - 1440, expected + 1440);
            INFO("beat " << beat << ": heard at " << heard << ", expected " << expected);
            CHECK(heard + 96 >= expected);
            CHECK(heard <= expected + 96);
        }
    }
    SECTION("launched on a quantization boundary inside a block")
    {
        grid.project.set_launch_quantization(
            LaunchQuantization{.grid = QuantizationGrid::quarter_note, .triplet = false});
        grid.edited();
        REQUIRE(grid.engine.transport().play());
        grid.take(1000);
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        // The boundary is beat 1, at frame 28 800: 0.25 into a block of 512.
        grid.take(3 * slow_beat_frames);
        for (std::size_t n = 0; n < slow_beat_frames; ++n) {
            REQUIRE(grid.heard[n] == 0.0f);
        }
        CHECK(onset(grid.heard, slow_beat_frames, slow_beat_frames + 1000)
              <= slow_beat_frames + 48);
        const std::size_t second = 2 * slow_beat_frames;
        const std::size_t heard = onset(grid.heard, second - 1440, second + 1440);
        CHECK(heard + 96 >= second);
        CHECK(heard <= second + 96);
    }
}

TEST_CASE("High quality changes the timing and keeps the pitch; Repitch changes both",
          "[engine][AUD-30]")
{
    // 220 Hz, slowed down by 1.2.
    HighQuality grid(tone(220.0, bar_frames));
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    grid.take(48'000);
    // A quarter of a second: 55 cycles at 220 Hz.
    CHECK(std::abs(upward_crossings(grid.heard, 24'000, 36'000) - 55) <= 1);

    grid.project.set_clip_stretch_mode(grid.project.clip_at(grid.track, 0), StretchMode::repitch);
    grid.edited();
    grid.take(48'000);
    // Tape slowed down by 1.2: 183 Hz, 46 cycles.
    CHECK(std::abs(upward_crossings(grid.heard, 72'000, 84'000) - 46) <= 1);
}

TEST_CASE("Switching a playing clip between Stretch modes makes no click",
          "[engine][AUD-30][AUD-48]")
{
    // A low tone, whose own steps from frame to frame are small (under 0.015).
    HighQuality grid(tone(220.0, bar_frames));
    grid.project.set_clip_stretch_mode(grid.project.clip_at(grid.track, 0), StretchMode::repitch);
    grid.edited();
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    grid.take(24'000);
    grid.project.set_clip_stretch_mode(grid.project.clip_at(grid.track, 0),
        StretchMode::high_quality);
    grid.edited();
    grid.take(24'000);
    grid.project.set_clip_stretch_mode(grid.project.clip_at(grid.track, 0), StretchMode::repitch);
    grid.edited();
    grid.take(24'000);
    grid.project.set_clip_stretch_mode(grid.project.clip_at(grid.track, 0),
        StretchMode::high_quality);
    grid.edited();
    grid.take(24'000);

    CHECK(largest_step(grid.heard) < 0.03f);
    // It plays on throughout: no gap at either switch.
    for (std::size_t from = 0; from + 480 <= grid.heard.size(); from += 480) {
        float peak = 0.0f;
        for (std::size_t n = from; n < from + 480; ++n) {
            peak = std::max(peak, std::abs(grid.heard[n]));
        }
        INFO("10 ms from frame " << from);
        CHECK(peak > 0.3f);
    }
}

TEST_CASE("A clip in High quality loops in time and follows tempo changes",
          "[engine][AUD-30][AUD-33][AUD-41]")
{
    HighQuality grid(tone(440.0, bar_frames, beat_frames, beat_frames / 2));
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    // Two bars at 100 BPM, then two at 150 BPM, where a beat is 19 200 frames.
    grid.take(8 * slow_beat_frames);
    grid.engine.transport().set_tempo(Tempo::from_bpm(150.0));
    grid.take(8 * 19'200);
    std::vector<std::size_t> beats;
    for (std::size_t beat = 1; beat <= 8; ++beat) {
        beats.push_back(beat * slow_beat_frames);
    }
    for (std::size_t beat = 1; beat < 8; ++beat) {
        beats.push_back(8 * slow_beat_frames + beat * 19'200);
    }
    for (const std::size_t expected : beats) {
        const std::size_t heard = onset(grid.heard, expected - 1440, expected + 1440);
        INFO("heard at " << heard << ", expected " << expected);
        CHECK(heard + 96 >= expected);
        CHECK(heard <= expected + 96);
    }
}

TEST_CASE("A High quality clip stays in time when its loop is edited while it plays",
          "[engine][AUD-30][AUD-41][AUD-48]")
{
    HighQuality grid(tone(440.0, bar_frames, beat_frames, beat_frames / 2));
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    // In beat 3, the loop becomes beats 1 and 2 (it now lies before the
    // position, which wraps into it), and later the whole bar again.
    grid.take(2 * slow_beat_frames + 10'000);
    grid.project.set_clip_loop(grid.project.clip_at(grid.track, 0),
        true, 0, 2 * evenflow::engine::ticks_per_quarter_note);
    grid.edited();
    grid.take(3 * slow_beat_frames);
    grid.project.set_clip_loop(grid.project.clip_at(grid.track, 0), true);
    grid.edited();
    grid.take(6 * slow_beat_frames);
    // Every beat of the bar sounds the same, so whichever the loop plays, a
    // burst starts on each.
    for (std::size_t beat = 1; beat < 11; ++beat) {
        const std::size_t expected = beat * slow_beat_frames;
        const std::size_t heard = onset(grid.heard, expected - 1440, expected + 1440);
        INFO("beat " << beat << ": heard at " << heard << ", expected " << expected);
        CHECK(heard + 96 >= expected);
        CHECK(heard <= expected + 96);
    }
    CHECK(largest_step(grid.heard) < 0.06f);
}

TEST_CASE("Launching again and again never runs out of stretchers", "[engine][AUD-30]")
{
    HighQuality grid(tone(220.0, bar_frames));
    for (int n = 0; n < 12; ++n) {
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        grid.take(700); // not a whole number of blocks: launches land inside fades
    }
    const std::size_t from = grid.heard.size() + 24'000;
    grid.take(48'000);
    // Still in High quality: 55 cycles of 220 Hz in a quarter of a second, not
    // Repitch's 46.
    CHECK(std::abs(upward_crossings(grid.heard, from, from + 12'000) - 55) <= 1);
}

TEST_CASE("A 4-bar loop at 95 BPM stays in time at 120 BPM for 64 bars in High quality",
          "[engine][AUD-30][AUD-34][AUD-41][acceptance][scenario-1]")
{
    // 4 bars at 95 BPM, with a burst of tone on each of the 16 beats.
    constexpr std::size_t beats = 16;
    constexpr double file_beat = rate * 60.0 / 95.0;
    Samples loop(static_cast<std::size_t>(std::lround(beats * file_beat)));
    const Samples burst = tone(440.0, beat_frames / 2);
    for (std::size_t beat = 0; beat < beats; ++beat) {
        std::ranges::copy(burst, loop.begin() + std::lround(static_cast<double>(beat) * file_beat));
    }
    HighQuality grid(loop);
    grid.engine.transport().set_tempo(Tempo::from_bpm(120.0));
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));

    // A sanitizer finds no more in 64 bars than in 16, and takes minutes.
    constexpr std::size_t bars = EVENFLOW_SANITIZED ? 16 : 64;
    constexpr std::size_t passes = bars / 4;
    grid.take(passes * beats * beat_frames);
    // How far from its beat each burst starts.
    const auto late = [&](std::size_t pass, std::size_t beat) {
        const std::size_t at = (pass * beats + beat) * beat_frames;
        const std::size_t from = at < 200 ? 0 : at - 200;
        return static_cast<std::ptrdiff_t>(onset(grid.heard, from, at + 2'000))
               - static_cast<std::ptrdiff_t>(at);
    };
    // The stretcher moves its window on by a fixed step, so a burst lands up to
    // a step late, differently in each pass. What must not happen is that the
    // earliest and the latest place move as the passes go by.
    struct Placed {
        std::ptrdiff_t earliest = 1'000'000;
        std::ptrdiff_t latest = -1'000'000;
    };
    const auto placed = [&](std::size_t from, std::size_t to) {
        Placed found;
        for (std::size_t pass = from; pass < to; ++pass) {
            for (std::size_t beat = 0; beat < beats; ++beat) {
                found.earliest = std::min(found.earliest, late(pass, beat));
                found.latest = std::max(found.latest, late(pass, beat));
            }
        }
        return found;
    };
    const Placed first = placed(0, passes / 2);
    const Placed last = placed(passes / 2, passes);
    CAPTURE(first.earliest, first.latest, last.earliest, last.latest);
    // In time with the metronome, to within 2 ms.
    CHECK(first.earliest >= -96);
    CHECK(first.latest <= 96);
    CHECK(std::abs(last.earliest - first.earliest) <= 1);
    CHECK(std::abs(last.latest - first.latest) <= 1);
}
