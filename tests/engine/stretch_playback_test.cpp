// SPDX-License-Identifier: AGPL-3.0-or-later

// Stretched clips with Repitch follow the Project tempo, and loop (AUD-10..12,
// AUD-30, AUD-33, AUD-41), rendered offline through the engine.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr Tick beat = evenflow::engine::ticks_per_quarter_note;

using Samples = std::vector<float>;

// Frame n holds (n + 1) / 2^20: every frame tells where it came from, and a
// position between frames reads as the straight line between them.
constexpr double ramp_scale = 1048576.0;
Samples ramp(std::size_t frames)
{
    Samples samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(static_cast<double>(n + 1) / ramp_scale);
    }
    return samples;
}

// One Audio Track holding one mono clip of `source` at `file_rate`, imported
// with a fit (so stretched and looping), launched at once.
struct Stretched {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = evenflow::test::add_unity_track(project, "Audio 1");
    ClipId clip{};
    Engine engine;

    Stretched(const Samples& source, std::uint32_t file_rate, bool fit = true)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto file = sources.write("loop.wav", float_wav_file(file_rate, {source}));
        clip = project.import_audio_clip(track, 0, file, fit).id;
    }

    void edited() { engine.update(project); }
};

AudioFormat format(double rate, std::uint32_t block = 64)
{
    return AudioFormat{.sample_rate = rate, .max_block_frames = block, .output_channels = 2};
}

} // namespace

TEST_CASE("A 4-bar loop at 95 BPM plays in time at 120 BPM for 64 bars with under one "
          "sample of drift",
          "[engine][AUD-10][AUD-30][AUD-41][acceptance][scenario-1]")
{
    // 4 bars at 95 BPM last 10.105 s: 445 895 frames at 44.1 kHz, which the
    // Project's 120 BPM plays in the 352 800 frames of 4 bars.
    constexpr std::size_t file_frames = 445'895;
    constexpr std::size_t loop_frames = 352'800;
    constexpr std::size_t bars = 64;
    Stretched grid(ramp(file_frames), 44100);
    REQUIRE(grid.project.track(grid.track).slots[0].clip.audio()->anchors.size() == 2);
    grid.edited();
    OfflineRenderer renderer(grid.engine, format(44100.0, 512));
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));

    const auto played = renderer.render(bars / 4 * loop_frames);
    REQUIRE(played[0].size() == bars / 4 * loop_frames);
    double worst = 0.0;
    for (std::size_t g = 0; g < played[0].size(); ++g) {
        // Where in the file this frame must come from, and the ramp's value.
        const double position = static_cast<double>(g % loop_frames)
                                * static_cast<double>(file_frames)
                                / static_cast<double>(loop_frames);
        const double heard = static_cast<double>(played[0][g]) * ramp_scale - 1.0;
        worst = std::max(worst, std::abs(heard - position));
    }
    // The audio is read at the right frame to within a fraction of one, in
    // the first bar and in the last.
    CHECK(worst < 0.25);
    // Both channels play the mono clip.
    CHECK(played[0] == played[1]);
}

TEST_CASE("A stretched clip follows the Project tempo", "[engine][AUD-10][AUD-30][AUD-33]")
{
    // 2 bars at 120 BPM: 192 000 frames at 48 kHz, played as stored.
    constexpr std::size_t frames = 192'000;
    const Samples source = ramp(frames);
    Stretched grid(source, 48000);
    grid.project.set_clip_loop(grid.project.clip_at(grid.track, 0), false);
    grid.edited();

    SECTION("at its own tempo it plays the file exactly as stored")
    {
        OfflineRenderer renderer(grid.engine, format(48000.0));
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        const auto played = renderer.render(frames + 1000);
        for (std::size_t g = 0; g < frames; ++g) {
            if (played[0][g] != source[g]) {
                FAIL("first difference at " << g << ": " << played[0][g] << " vs " << source[g]);
            }
        }
        // Without a loop, it stops at its end.
        CHECK(std::all_of(played[0].begin() + frames, played[0].end(),
                          [](float sample) { return sample == 0.0f; }));
    }
    SECTION("at half the tempo it lasts twice as long")
    {
        grid.engine.transport().set_tempo(Tempo::from_bpm(60.0));
        OfflineRenderer renderer(grid.engine, format(48000.0));
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        const auto played = renderer.render(2 * frames + 1000);
        for (const std::size_t k : {0u, 1u, 100u, 5000u, 95'999u, 191'998u}) {
            CHECK(played[0][2 * k] == source[k]);
            CHECK(played[0][2 * k + 1] == Catch::Approx(0.5 * (static_cast<double>(source[k]) + static_cast<double>(source[k + 1])))
                                              .margin(1.0e-6));
        }
        CHECK(played[0][2 * frames + 500] == 0.0f);
    }
    SECTION("a tempo change while it plays moves on without a step, and leaves no trace")
    {
        OfflineRenderer renderer(grid.engine, format(48000.0));
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        Samples heard;
        const auto take = [&](std::size_t count) {
            const auto part = renderer.render(count);
            heard.insert(heard.end(), part[0].begin(), part[0].end());
        };
        take(1024); // at 120 BPM: one frame to a frame
        grid.engine.transport().set_tempo(Tempo::from_bpm(240.0));
        take(1024); // two frames to a frame
        grid.engine.transport().set_tempo(Tempo::from_bpm(120.0));
        take(1024); // and back
        for (std::size_t g = 0; g < heard.size(); ++g) {
            const std::size_t position = g < 1024 ? g : g < 2048 ? 1024 + 2 * (g - 1024) : g + 1024;
            CHECK(heard[g] == source[position]);
        }
    }
}

TEST_CASE("A clip with a loop start and length plays its lead-in once, then loops",
          "[engine][AUD-41]")
{
    // 2 bars at 120 BPM at 48 kHz: a beat is 24 000 frames, played as stored.
    constexpr std::size_t frames = 192'000;
    constexpr std::size_t beat_frames = 24'000;
    const Samples source = ramp(frames);
    Stretched grid(source, 48000);
    OfflineRenderer renderer(grid.engine, format(48000.0));

    SECTION("the loop defaults to the whole clip")
    {
        grid.edited();
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        const auto played = renderer.render(frames + 5000);
        for (std::size_t g = 0; g < played[0].size(); ++g) {
            REQUIRE(played[0][g] == source[g % frames]);
        }
    }
    SECTION("a lead-in of one beat, then a loop of two")
    {
        grid.project.set_clip_loop(grid.project.clip_at(grid.track, 0), true, beat, 2 * beat);
        grid.edited();
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        const auto played = renderer.render(10 * beat_frames);
        for (std::size_t g = 0; g < played[0].size(); ++g) {
            const std::size_t position =
                g < beat_frames ? g : beat_frames + (g - beat_frames) % (2 * beat_frames);
            REQUIRE(played[0][g] == source[position]);
        }
    }
    SECTION("playback begins at the start marker, before the loop")
    {
        grid.project.set_clip_tick_region(grid.project.clip_at(grid.track, 0),
            2 * beat, std::nullopt);
        grid.project.set_clip_loop(grid.project.clip_at(grid.track, 0), true, 4 * beat, beat);
        grid.edited();
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        const auto played = renderer.render(6 * beat_frames);
        for (std::size_t g = 0; g < played[0].size(); ++g) {
            // From the start marker (2 beats) to the loop at beat 4, which
            // plays beat 4 over and over.
            const std::size_t position =
                g < 2 * beat_frames ? 2 * beat_frames + g
                                    : 4 * beat_frames + (g - 2 * beat_frames) % beat_frames;
            REQUIRE(played[0][g] == source[position]);
        }
    }
    SECTION("without a loop it plays from the start marker to the end marker and stops")
    {
        grid.project.set_clip_loop(grid.project.clip_at(grid.track, 0), false);
        grid.project.set_clip_tick_region(grid.project.clip_at(grid.track, 0), beat, 3 * beat);
        grid.edited();
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        const auto played = renderer.render(4 * beat_frames);
        for (std::size_t g = 0; g < 2 * beat_frames; ++g) {
            REQUIRE(played[0][g] == source[beat_frames + g]);
        }
        for (std::size_t g = 2 * beat_frames; g < played[0].size(); ++g) {
            REQUIRE(played[0][g] == 0.0f);
        }
    }
}

TEST_CASE("A stretched clip of a file at another sample rate lasts as long in musical time",
          "[engine][AUD-5][AUD-10]")
{
    // 4 bars at 120 BPM at 44.1 kHz, played by a 48 kHz device: 384 000 frames.
    const Samples source = ramp(352'800);
    Stretched grid(source, 44100);
    grid.edited();
    OfflineRenderer renderer(grid.engine, format(48000.0, 256));
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto played = renderer.render(2 * 384'000);
    // The middle of the ramp falls in the middle of the loop, on both passes.
    const double middle = 176'400.0 / ramp_scale;
    CHECK(played[0][192'000] == Catch::Approx(middle).margin(2.0e-6));
    CHECK(played[0][384'000 + 192'000] == Catch::Approx(middle).margin(2.0e-6));
    // And the loop comes round to the start at the same frame.
    CHECK(played[0][383'000] > 0.3f);
    CHECK(played[0][384'000 + 1000] < 0.01f);
}

TEST_CASE("A clip without Stretch plays at its own speed whatever the tempo", "[engine][AUD-10]")
{
    constexpr std::size_t frames = 20'000;
    const Samples source = ramp(frames);
    Stretched grid(source, 48000, false);
    grid.edited();
    grid.engine.transport().set_tempo(Tempo::from_bpm(60.0));
    OfflineRenderer renderer(grid.engine, format(48000.0));
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto played = renderer.render(frames + 100);
    CHECK(Samples(played[0].begin(), played[0].begin() + frames) == source);

    // Nor does it loop, even when asked to in the document it came from.
    CHECK(std::all_of(played[0].begin() + frames, played[0].end(),
                      [](float sample) { return sample == 0.0f; }));
}

TEST_CASE("Stretch can be turned on and off while a clip plays", "[engine][AUD-10][AUD-48]")
{
    constexpr std::size_t frames = 192'000;
    Stretched grid(ramp(frames), 48000, false);
    grid.edited();
    OfflineRenderer renderer(grid.engine, format(48000.0));
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    (void)renderer.render(1000);
    // Stretch on: the clip that played stops, fading out, with no step.
    grid.project.set_clip_stretch(grid.project.clip_at(grid.track, 0), true);
    grid.edited();
    const auto after = renderer.render(2000);
    CHECK(after[0][1500] == 0.0f);
    float largest = 0.0f;
    for (std::size_t n = 1; n < after[0].size(); ++n) {
        largest = std::max(largest, std::abs(after[0][n] - after[0][n - 1]));
    }
    CHECK(largest < 0.01f);
    // Launched again, it plays stretched.
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto again = renderer.render(100);
    CHECK(again[0][50] > 0.0f);
}
