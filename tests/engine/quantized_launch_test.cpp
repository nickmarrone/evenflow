// SPDX-License-Identifier: AGPL-3.0-or-later

// Launch quantization: launches and stops that wait for a boundary of the
// musical grid and then take effect on its exact sample, rendered offline
// through the engine.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::QuantizationGrid;
using evenflow::engine::RenderedChannels;
using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr std::int64_t sample_rate = 48000;
// 64-frame blocks: boundaries mostly fall inside a block, not at its start.
const AudioFormat stereo{.sample_rate = static_cast<double>(sample_rate),
                         .max_block_frames = 64,
                         .output_channels = 2};
const auto fade_frames = static_cast<std::size_t>(
    std::lround(static_cast<double>(sample_rate) * Engine::fade_seconds));
constexpr std::size_t silent_after = 480; // 10 ms: every fade is over
constexpr Tick bar = 4 * ticks_per_quarter_note; // 4/4

// The first sample, counted from tick 0 with the transport running from
// there at a steady tempo, whose position is at or after tick t (TR-6),
// worked out from first principles: a sample is h * 80 640 / (6 000 * r)
// ticks at h hundredths of a BPM and rate r, so the answer is
// ceil(t * 6 000 * r / (h * 80 640)).
std::int64_t first_sample_at(Tick t, std::int32_t hundredths_of_bpm)
{
    const std::int64_t numerator = t * 6'000 * sample_rate;
    const std::int64_t denominator = std::int64_t{hundredths_of_bpm} * ticks_per_quarter_note;
    return (numerator + denominator - 1) / denominator;
}

std::vector<float> constant(std::size_t frames, float value)
{
    return std::vector<float>(frames, value);
}

// The first sample in `samples` that is not silent, or the size if none.
std::size_t first_sound(const std::vector<float>& samples)
{
    return static_cast<std::size_t>(
        std::find_if(samples.begin(), samples.end(), [](float s) { return s != 0.0f; })
        - samples.begin());
}

// A Project with one Audio Track, its global launch quantization 1 bar (the
// default), and an engine playing it at `tempo`.
struct Grid {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = evenflow::test::add_unity_track(project, "Audio 1");
    Engine engine;
    std::optional<OfflineRenderer> renderer;
    std::uint64_t played = 0; // frames rendered since the transport started

    explicit Grid(Tempo tempo = Tempo{}) { engine.transport().set_tempo(tempo); }

    ClipId import(std::size_t scene, const std::string& name, std::size_t frames, float level)
    {
        const auto file =
            sources.write(name + ".wav", float_wav_file(48000, {constant(frames, level)}));
        return project.import_audio_clip(track, scene, file).id;
    }

    // Hands the Project over and starts the transport from tick 0.
    void start()
    {
        engine.update(project);
        renderer.emplace(engine, stereo);
        REQUIRE(engine.transport().play());
    }

    // Renders up to (not including) frame `frame` since the start; returns
    // the left channel.
    std::vector<float> render_until(std::uint64_t frame)
    {
        REQUIRE(frame >= played);
        const RenderedChannels out = renderer->render(frame - played);
        played = frame;
        return out[0];
    }
};

} // namespace

TEST_CASE("A clip launched mid-bar with 1-bar quantization starts exactly on the next bar line",
          "[engine][TR-10][TR-12][GRID-3]")
{
    // At 130 BPM a bar is 88 615.38 samples: the bar line falls between two.
    const Tempo tempo = Tempo::from_hundredths_of_bpm(13'000);
    Grid grid(tempo);
    const ClipId clip = grid.import(0, "level", 4800, 0.5f);
    grid.start();
    (void)grid.render_until(30'000);

    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto waiting = grid.render_until(80'000);
    CHECK(first_sound(waiting) == waiting.size());
    // Pending until it happens (GRID-5).
    CHECK(grid.engine.playback(grid.track).pending == clip);
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());

    const auto line = static_cast<std::uint64_t>(first_sample_at(bar, tempo.hundredths_of_bpm()));
    REQUIRE(line == 88'616);
    const auto played = grid.render_until(line + 1000);
    CHECK(first_sound(played) == line - 80'000);
    CHECK(played[line - 80'000] == 0.5f); // from its first frame, at full level
    CHECK(grid.engine.playback(grid.track).clip == clip);
    CHECK(grid.engine.playback(grid.track).progress == Catch::Approx(1000.0 / 4800));
    CHECK_FALSE(grid.engine.playback(grid.track).pending.has_value());
}

TEST_CASE("Launching a second clip on the same track replaces the first at the boundary",
          "[engine][GRID-2][TR-12]")
{
    Grid grid; // 120 BPM: a bar is 96 000 samples
    const ClipId first = grid.import(0, "first", 200'000, 0.25f);
    const ClipId second = grid.import(1, "second", 200'000, 0.5f);
    grid.start();

    // At tick 0 the launch is on a boundary, so it takes effect at once.
    REQUIRE(grid.engine.launch_clip(grid.track, first));
    const auto opening = grid.render_until(50'000);
    CHECK(opening[0] == 0.25f);

    REQUIRE(grid.engine.launch_clip(grid.track, second));
    const auto before = grid.render_until(95'000);
    // The first clip plays on untouched until the bar line...
    CHECK(std::all_of(before.begin(), before.end(), [](float s) { return s == 0.25f; }));
    CHECK(grid.engine.playback(grid.track).clip == first);
    CHECK(grid.engine.playback(grid.track).pending == second);

    const auto after = grid.render_until(100'000);
    const std::size_t line = 96'000 - 95'000;
    CHECK(after[line - 1] == 0.25f);
    // ...where the second starts and the first fades out over it.
    CHECK(after[line] > 0.5f);
    CHECK(after[line] < 0.75f);
    CHECK(after[line + fade_frames] == 0.5f);
    CHECK(after.back() == 0.5f);
    CHECK(grid.engine.playback(grid.track).clip == second);
    CHECK(grid.engine.playback(grid.track).progress == Catch::Approx(4000.0 / 200'000));
    CHECK_FALSE(grid.engine.playback(grid.track).pending.has_value());
}

TEST_CASE("A later launch on the same track replaces the pending one", "[engine][GRID-5]")
{
    Grid grid;
    const ClipId first = grid.import(0, "first", 200'000, 0.25f);
    const ClipId second = grid.import(1, "second", 200'000, 0.5f);
    grid.start();
    (void)grid.render_until(10'000);

    REQUIRE(grid.engine.launch_clip(grid.track, first));
    (void)grid.render_until(20'000);
    CHECK(grid.engine.playback(grid.track).pending == first);

    REQUIRE(grid.engine.launch_clip(grid.track, second));
    (void)grid.render_until(30'000);
    CHECK(grid.engine.playback(grid.track).pending == second);

    const auto after = grid.render_until(100'000);
    // Only the second clip ever plays, from the bar line.
    CHECK(first_sound(after) == 96'000 - 30'000);
    CHECK(after[96'000 - 30'000] == 0.5f);
    CHECK(grid.engine.playback(grid.track).clip == second);
}

TEST_CASE("Triplet quantization lands launches on exact ticks", "[engine][TR-10][TR-12]")
{
    // 1/16 triplets are 13 440 ticks; at 130 BPM no boundary falls on a
    // whole sample.
    const Tempo tempo = Tempo::from_hundredths_of_bpm(13'000);
    Grid grid(tempo);
    grid.project.set_launch_quantization(
        {.grid = QuantizationGrid::sixteenth_note, .triplet = true});
    const ClipId first = grid.import(0, "first", 100'000, 0.25f);
    const ClipId second = grid.import(1, "second", 100'000, 0.5f);
    grid.start();
    (void)grid.render_until(1000); // tick 3640

    REQUIRE(grid.engine.launch_clip(grid.track, first));
    const auto first_out = grid.render_until(10'000);
    const auto first_line = first_sample_at(13'440, tempo.hundredths_of_bpm());
    REQUIRE(first_line == 3693);
    CHECK(first_sound(first_out) == static_cast<std::size_t>(first_line - 1000));

    (void)grid.render_until(20'000); // tick 72 800
    REQUIRE(grid.engine.launch_clip(grid.track, second));
    const auto second_out = grid.render_until(30'000);
    const auto second_line = first_sample_at(6 * 13'440, tempo.hundredths_of_bpm());
    REQUIRE(second_line == 22'154);
    const auto at = static_cast<std::size_t>(second_line - 20'000);
    CHECK(second_out[at - 1] == 0.25f);
    CHECK(second_out[at] > 0.5f);
}

TEST_CASE("A launch requested exactly on a boundary plays from its first sample", "[engine][TR-12]")
{
    Grid grid; // 120 BPM: a quarter note is 24 000 samples, a whole number
    grid.project.set_launch_quantization({.grid = QuantizationGrid::quarter_note});
    const ClipId clip = grid.import(0, "level", 4800, 0.5f);
    grid.start();
    (void)grid.render_until(24'000);

    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    const auto played = grid.render_until(24'100);
    CHECK(played[0] == 0.5f);
}

TEST_CASE("A clip's own launch quantization overrides the global one", "[engine][TR-11]")
{
    Grid grid; // global: 1 bar
    const ClipId clip = grid.import(0, "level", 100'000, 0.5f);

    SECTION("None: at once")
    {
        grid.project.set_clip_launch_quantization(grid.project.clip_at(grid.track, 0),
            LaunchQuantization::none());
        grid.start();
        (void)grid.render_until(30'000);
        REQUIRE(grid.engine.launch_clip(grid.track, clip));
        const auto played = grid.render_until(30'100);
        CHECK(played[0] == 0.5f);
    }
    SECTION("A quarter note: on the next beat")
    {
        grid.project.set_clip_launch_quantization(grid.project.clip_at(grid.track, 0),
            LaunchQuantization{.grid = QuantizationGrid::quarter_note});
        grid.start();
        (void)grid.render_until(30'000);
        REQUIRE(grid.engine.launch_clip(grid.track, clip));
        const auto played = grid.render_until(50'000);
        CHECK(first_sound(played) == 48'000 - 30'000);
    }
}

TEST_CASE("A track's stop control stops its clip at the next global boundary", "[engine][GRID-3]")
{
    Grid grid; // global: 1 bar
    const ClipId clip = grid.import(0, "level", 200'000, 0.5f);
    // The clip's own quantization is for launching it, not for stopping.
    grid.project.set_clip_launch_quantization(grid.project.clip_at(grid.track, 0),
        LaunchQuantization::none());
    grid.start();
    (void)grid.render_until(10'000);
    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    (void)grid.render_until(50'000);

    REQUIRE(grid.engine.stop_track(grid.track));
    const auto out = grid.render_until(100'000);
    const std::size_t line = 96'000 - 50'000;
    CHECK(out[line - 1] == 0.5f);
    CHECK(out[line] < 0.5f); // fading from the bar line
    CHECK(out[line] > 0.4f);
    CHECK(out[line + silent_after] == 0.0f);
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());

    SECTION("and with None at once")
    {
        grid.project.set_launch_quantization(LaunchQuantization::none());
        grid.engine.update(grid.project);
        REQUIRE(grid.engine.launch_clip(grid.track, clip));
        (void)grid.render_until(101'000);
        REQUIRE(grid.engine.stop_track(grid.track));
        const auto stopped = grid.render_until(102'000);
        CHECK(stopped[0] < 0.5f);
        CHECK(stopped[silent_after] == 0.0f);
    }
}

TEST_CASE("A stop or launch replaces whatever is pending on the track", "[engine][GRID-5][GRID-3]")
{
    Grid grid;
    const ClipId first = grid.import(0, "first", 200'000, 0.25f);
    const ClipId second = grid.import(1, "second", 200'000, 0.5f);
    grid.start();
    REQUIRE(grid.engine.launch_clip(grid.track, first));
    (void)grid.render_until(50'000);

    SECTION("a stop cancels a pending launch")
    {
        REQUIRE(grid.engine.launch_clip(grid.track, second));
        (void)grid.render_until(60'000);
        REQUIRE(grid.engine.stop_track(grid.track));
        const auto out = grid.render_until(100'000);
        CHECK_FALSE(grid.engine.playback(grid.track).pending.has_value());
        CHECK(out[96'000 - 60'000 - 1] == 0.25f);
        CHECK(out[96'000 - 60'000 + silent_after] == 0.0f);
        CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());
    }
    SECTION("a launch cancels a pending stop")
    {
        REQUIRE(grid.engine.stop_track(grid.track));
        (void)grid.render_until(60'000);
        REQUIRE(grid.engine.launch_clip(grid.track, second));
        const auto out = grid.render_until(100'000);
        CHECK(out[96'000 - 60'000 + silent_after] == 0.5f);
        CHECK(grid.engine.playback(grid.track).clip == second);
    }
}

TEST_CASE("Transport Stop drops pending launches", "[engine][TR-2][GRID-5]")
{
    Grid grid;
    const ClipId clip = grid.import(0, "level", 200'000, 0.5f);
    grid.start();
    (void)grid.render_until(10'000);
    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    (void)grid.render_until(20'000);
    REQUIRE(grid.engine.playback(grid.track).pending == clip);

    REQUIRE(grid.engine.transport().stop());
    (void)grid.render_until(21'000);
    CHECK_FALSE(grid.engine.playback(grid.track).pending.has_value());

    REQUIRE(grid.engine.transport().play());
    const auto out = grid.render_until(200'000);
    CHECK(first_sound(out) == out.size());
}

TEST_CASE("Launching while stopped starts the transport; the clip waits for the boundary",
          "[engine][TR-3][TR-12]")
{
    Grid grid;
    const ClipId clip = grid.import(0, "level", 200'000, 0.5f);
    grid.start();

    SECTION("from tick 0 it starts at once")
    {
        REQUIRE(grid.engine.transport().stop());
        (void)grid.render_until(100);
        REQUIRE_FALSE(grid.engine.transport().state().playing);
        REQUIRE(grid.engine.launch_clip(grid.track, clip));
        const auto out = grid.render_until(200);
        CHECK(grid.engine.transport().state().playing);
        CHECK(out[0] == 0.5f);
    }
    SECTION("from mid-bar it starts on the next bar line")
    {
        (void)grid.render_until(50'000);
        REQUIRE(grid.engine.transport().stop());
        (void)grid.render_until(51'000); // stopped: the position stays at 50 000
        REQUIRE(grid.engine.launch_clip(grid.track, clip));
        const auto out = grid.render_until(100'000);
        CHECK(grid.engine.transport().state().playing);
        CHECK(first_sound(out) == 96'000 - 50'000);
    }
}

TEST_CASE("A pending launch survives edits that keep its clip, not ones that remove it",
          "[engine][GRID-5][RT-2]")
{
    Grid grid;
    const ClipId clip = grid.import(0, "level", 200'000, 0.5f);
    grid.start();
    (void)grid.render_until(10'000);
    REQUIRE(grid.engine.launch_clip(grid.track, clip));
    (void)grid.render_until(20'000);

    SECTION("kept")
    {
        (void)grid.import(3, "other", 100, 0.25f);
        grid.engine.update(grid.project);
        (void)grid.render_until(30'000);
        CHECK(grid.engine.playback(grid.track).pending == clip);
        const auto out = grid.render_until(100'000);
        CHECK(first_sound(out) == 96'000 - 30'000);
    }
    SECTION("removed")
    {
        grid.project.remove_clip(grid.track, 0);
        grid.engine.update(grid.project);
        (void)grid.render_until(30'000);
        CHECK_FALSE(grid.engine.playback(grid.track).pending.has_value());
        const auto out = grid.render_until(100'000);
        CHECK(first_sound(out) == out.size());
    }
}

TEST_CASE("Bar quantization follows the Project's time signature",
          "[engine][TR-5][TR-10][TR-12]")
{
    // At 120 BPM a quarter note is 24 000 samples: a 3/4 bar is 72 000 and a
    // 7/8 bar 84 000, not the 96 000 of 4/4.
    struct Case {
        std::int32_t numerator;
        std::int32_t denominator;
        std::uint64_t bar_line;
    };
    for (const Case c : {Case{3, 4, 72'000}, Case{7, 8, 84'000}}) {
        CAPTURE(c.numerator, c.denominator);
        Grid grid;
        grid.project.set_time_signature({.numerator = c.numerator, .denominator = c.denominator});
        const ClipId clip = grid.import(0, "level", 4800, 0.5f);
        grid.start();
        (void)grid.render_until(30'000);

        REQUIRE(grid.engine.launch_clip(grid.track, clip));
        const auto played = grid.render_until(c.bar_line + 1000);
        CHECK(first_sound(played) == c.bar_line - 30'000);
    }
}
