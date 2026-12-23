// SPDX-License-Identifier: AGPL-3.0-or-later

// Clip region and properties (AUD-40, AUD-42, AUD-44..48), rendered offline
// through the engine.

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
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using evenflow::engine::AudioClip;
using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Colour;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::TimeSignature;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr double sample_rate = 48000.0;
const AudioFormat stereo{.sample_rate = sample_rate, .max_block_frames = 64, .output_channels = 2};
const auto fade_frames = static_cast<std::size_t>(std::lround(sample_rate * Engine::fade_seconds));

using Samples = std::vector<float>;

// Frame n holds (n + 1) / 65536: every frame tells where it came from.
Samples ramp(std::size_t frames)
{
    Samples samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(n + 1) / 65536.0f;
    }
    return samples;
}

float largest_step(const Samples& samples, std::size_t from, std::size_t to)
{
    float largest = 0.0f;
    for (std::size_t n = std::max<std::size_t>(from, 1); n < std::min(to, samples.size()); ++n) {
        largest = std::max(largest, std::abs(samples[n] - samples[n - 1]));
    }
    return largest;
}

bool silent(const Samples& samples, std::size_t from, std::size_t to)
{
    return std::all_of(samples.begin() + static_cast<std::ptrdiff_t>(from),
                       samples.begin() + static_cast<std::ptrdiff_t>(std::min(to, samples.size())),
                       [](float sample) { return sample == 0.0f; });
}

Samples joined(const Samples& a, const Samples& b)
{
    Samples both = a;
    both.insert(both.end(), b.begin(), b.end());
    return both;
}

// One Audio Track holding one 48 kHz mono clip of `samples` in Scene 0, with
// launches at once.
struct Grid {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = evenflow::test::add_unity_track(project, "Audio 1");
    ClipId clip{};
    Engine engine;

    explicit Grid(const Samples& samples, std::size_t scene = 0)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        add(scene, "clip", samples);
        clip = project.track(track).slots[0].clip->id;
    }

    ClipId add(std::size_t scene, const std::string& name, const Samples& samples)
    {
        const auto file = sources.write(name + ".wav", float_wav_file(48000, {samples}));
        return project.import_audio_clip(track, scene, file).id;
    }

    // Hands the edited Project to the engine.
    void edited() { engine.update(project); }
};

} // namespace

TEST_CASE("A clip plays only between its start and end", "[engine][AUD-40]")
{
    Grid grid(ramp(10000));
    grid.project.set_clip_declick(grid.project.clip_at(grid.track, 0), false);
    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 1000, 3000);
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);

    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto played = renderer.render(4000);

    const Samples source = ramp(10000);
    // The first frame heard is the start frame, the last the one before end...
    CHECK(std::equal(played[0].begin(), played[0].begin() + 2000, source.begin() + 1000));
    CHECK(std::equal(played[1].begin(), played[1].begin() + 2000, source.begin() + 1000));
    // ...and then the clip stops.
    CHECK(silent(played[0], 2000, 4000));
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());
}

TEST_CASE("Without an end a clip plays to the end of the file", "[engine][AUD-40]")
{
    Grid grid(ramp(4000));
    grid.project.set_clip_declick(grid.project.clip_at(grid.track, 0), false);
    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 3000, std::nullopt);
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);

    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto played = renderer.render(2000);
    const Samples source = ramp(4000);
    CHECK(std::equal(played[0].begin(), played[0].begin() + 1000, source.begin() + 3000));
    CHECK(silent(played[0], 1000, 2000));
}

TEST_CASE("A region is in frames of the file, whatever rate the engine plays at",
          "[engine][AUD-5][AUD-40]")
{
    // 24 kHz file frames 1000..2000 are 2000..4000 at the engine's 48 kHz.
    TempFolder sources;
    TempFolder folder;
    Project project(folder.path());
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = evenflow::test::add_unity_track(project, "Audio 1");
    const auto file = sources.write("slow.wav", float_wav_file(24000, {Samples(6000, 0.5f)}));
    const ClipId clip = project.import_audio_clip(track, 0, file).id;
    project.set_clip_region(project.clip_at(track, 0), 1000, 2000);
    project.set_clip_declick(project.clip_at(track, 0), false);
    Engine engine;
    OfflineRenderer renderer(engine, stereo);
    engine.update(project);

    REQUIRE(engine.launch_clip(track, clip));
    const auto played = renderer.render(6000);
    const auto loud = static_cast<std::size_t>(std::count_if(
        played[0].begin(), played[0].end(), [](float s) { return std::abs(s) > 0.1f; }));
    CHECK(loud >= 1990);
    CHECK(loud <= 2010);
}

TEST_CASE("Region properties refuse values that make no sense", "[engine][AUD-40][AUD-42]")
{
    Grid grid(ramp(1000));
    const auto& clip = *grid.project.track(grid.track).slots[0].clip;

    CHECK_THROWS_AS(grid.project.set_clip_region(grid.project.clip_at(grid.track, 0),
        500, 500), std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_region(grid.project.clip_at(grid.track, 0),
        600, 500), std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_region(grid.project.clip_at(grid.track, 0),
        0, 1001), std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_region(grid.project.clip_at(grid.track, 0),
        1000, std::nullopt),
                    std::invalid_argument);
    CHECK(clip.start == 0);
    CHECK_FALSE(clip.end.has_value());

    CHECK_THROWS_AS(grid.project.set_clip_gain_db(grid.project.clip_at(grid.track, 0),
        24.5), std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_gain_db(grid.project.clip_at(grid.track, 0),
        std::nan("")),
                    std::invalid_argument);
    CHECK_NOTHROW(grid.project.set_clip_gain_db(grid.project.clip_at(grid.track, 0), 24.0));
    CHECK_NOTHROW(
        grid.project.set_clip_gain_db(grid.project.clip_at(grid.track, 0),
            -std::numeric_limits<double>::infinity()));

    // Nothing in an empty Slot.
    CHECK_THROWS_AS(grid.project.set_clip_active(grid.project.clip_at(grid.track, 3),
        false), std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_region(grid.project.clip_at(grid.track, 99),
        0, 1), std::out_of_range);
}

TEST_CASE("Gain scales the clip in decibels", "[engine][AUD-42]")
{
    const Samples source = ramp(2000);
    struct Case {
        double db;
        double factor;
    };
    for (const Case test : {Case{0.0, 1.0}, Case{-6.0, std::pow(10.0, -6.0 / 20.0)},
                            Case{24.0, std::pow(10.0, 24.0 / 20.0)}, Case{-20.0, 0.1}}) {
        CAPTURE(test.db);
        Grid grid(source);
        grid.project.set_clip_gain_db(grid.project.clip_at(grid.track, 0), test.db);
        grid.edited();
        OfflineRenderer renderer(grid.engine, stereo);
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        const auto played = renderer.render(2000);
        for (std::size_t n = 0; n < 2000; n += 97) {
            REQUIRE(static_cast<double>(played[0][n])
                    == Catch::Approx(test.factor * static_cast<double>(source[n])).epsilon(1e-6));
            REQUIRE(played[1][n] == played[0][n]);
        }
    }
}

TEST_CASE("Minus infinity decibels silences the clip", "[engine][AUD-42]")
{
    Grid grid(ramp(2000));
    grid.project.set_clip_gain_db(grid.project.clip_at(grid.track, 0),
        -std::numeric_limits<double>::infinity());
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto played = renderer.render(2000);
    CHECK(silent(played[0], 0, 2000));
}

TEST_CASE("Gain changes on a playing clip are smooth and take effect at once",
          "[engine][AUD-42][AUD-48]")
{
    Grid grid(Samples(48000, 0.5f));
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto before = renderer.render(1000);
    REQUIRE(before[0].back() == 0.5f);

    grid.project.set_clip_gain_db(grid.project.clip_at(grid.track, 0), -12.0);
    grid.edited();
    const auto after = renderer.render(2000);

    const auto both = joined(before[0], after[0]);
    // Within one 64-frame block it has started to move...
    CHECK(after[0][63] < 0.5f);
    // ...with no step: no sample jumps more than the ramp's slope...
    CHECK(largest_step(both, 999, 3000) <= 0.5f / static_cast<float>(fade_frames) * 1.01f);
    // ...and a fade later it has settled.
    const auto target = static_cast<float>(0.5 * std::pow(10.0, -12.0 / 20.0));
    CHECK(after[0][fade_frames + 64] == Catch::Approx(target).epsilon(1e-6));
    CHECK(after[0].back() == Catch::Approx(target).epsilon(1e-6));
    // The clip played on: its position carried over.
    CHECK(grid.engine.playback(grid.track).progress == Catch::Approx(3000.0 / 48000));
}

TEST_CASE("Declick fades the clip in and out where it starts and ends inside the file",
          "[engine][AUD-44]")
{
    Grid grid(Samples(20000, 0.5f));
    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 2000, 6000);
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto played = renderer.render(7000);

    const auto length = static_cast<float>(fade_frames);
    CHECK(played[0][0] == 0.0f);
    CHECK(played[0][fade_frames / 2] == Catch::Approx(0.25f).margin(0.01));
    CHECK(played[0][fade_frames] == 0.5f);
    CHECK(played[0][3000] == 0.5f);
    CHECK(played[0][3999 - fade_frames] == 0.5f);
    CHECK(played[0][3999] == 0.0f);
    CHECK(silent(played[0], 4000, 7000));
    CHECK(largest_step(played[0], 0, 7000) <= 0.5f / length * 1.01f);
}

TEST_CASE("With declick off a clip starts and ends on its markers as stored", "[engine][AUD-44]")
{
    Grid grid(Samples(20000, 0.5f));
    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 2000, 6000);
    grid.project.set_clip_declick(grid.project.clip_at(grid.track, 0), false);
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto played = renderer.render(5000);

    CHECK(played[0][0] == 0.5f);
    CHECK(played[0][3999] == 0.5f);
    CHECK(silent(played[0], 4000, 5000));
}

TEST_CASE("A clip that plays the whole file plays it exactly as stored", "[engine][AUD-32][AUD-44]")
{
    const Samples source = ramp(3000);
    Grid grid(source);
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto played = renderer.render(3000);
    CHECK(played[0] == source);
}

TEST_CASE("An inactive clip does not play when launched", "[engine][AUD-46]")
{
    Grid grid(ramp(5000));
    grid.project.set_clip_active(grid.project.clip_at(grid.track, 0), false);
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);

    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto played = renderer.render(3000);
    CHECK(silent(played[0], 0, 3000));
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());

    // Active again, it plays.
    grid.project.set_clip_active(grid.project.clip_at(grid.track, 0), true);
    grid.edited();
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto again = renderer.render(100);
    CHECK(again[0][0] > 0.0f);
    CHECK(grid.engine.playback(grid.track).clip == grid.clip);
}

TEST_CASE("Launching an inactive clip leaves the clip playing alone", "[engine][AUD-46]")
{
    Grid grid(Samples(48000, 0.5f));
    const ClipId other = grid.add(1, "other", Samples(48000, 0.25f));
    grid.project.set_clip_active(grid.project.clip_at(grid.track, 1), false);
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    (void)renderer.render(500);

    REQUIRE(grid.engine.launch_clip(grid.track, other));
    const auto played = renderer.render(1000);
    CHECK(grid.engine.playback(grid.track).clip == grid.clip);
    CHECK(std::all_of(played[0].begin(), played[0].end(), [](float s) { return s == 0.5f; }));
}

TEST_CASE("Making a playing clip inactive fades it out", "[engine][AUD-46][AUD-48]")
{
    Grid grid(Samples(48000, 0.5f));
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto before = renderer.render(1000);

    grid.project.set_clip_active(grid.project.clip_at(grid.track, 0), false);
    grid.edited();
    const auto after = renderer.render(2000);

    const auto both = joined(before[0], after[0]);
    CHECK(largest_step(both, 999, 3000) <= 0.5f / static_cast<float>(fade_frames) * 1.01f);
    CHECK(after[0][0] < 0.5f);
    CHECK(silent(after[0], 480, 2000));
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());
}

TEST_CASE("Making a clip inactive cancels its pending launch", "[engine][AUD-46]")
{
    Grid grid(Samples(48000, 0.5f));
    grid.project.set_clip_launch_quantization(grid.project.clip_at(grid.track, 0),
        LaunchQuantization{});
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.transport().play());
    (void)renderer.render(1000);
    // The launch waits for the next bar.
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    (void)renderer.render(64);
    REQUIRE(grid.engine.playback(grid.track).pending == grid.clip);

    grid.project.set_clip_active(grid.project.clip_at(grid.track, 0), false);
    grid.edited();
    (void)renderer.render(64);
    CHECK_FALSE(grid.engine.playback(grid.track).pending.has_value());
}

TEST_CASE("Moving the end behind the play position fades the clip out", "[engine][AUD-40][AUD-48]")
{
    Grid grid(Samples(48000, 0.5f));
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto before = renderer.render(5000);

    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 0, 2000);
    grid.edited();
    const auto after = renderer.render(2000);

    const auto both = joined(before[0], after[0]);
    CHECK(largest_step(both, 4999, 7000) <= 0.5f / static_cast<float>(fade_frames) * 1.01f);
    CHECK(after[0][0] < 0.5f);
    CHECK(silent(after[0], 480, 2000));
    CHECK_FALSE(grid.engine.playback(grid.track).clip.has_value());
}

TEST_CASE("Moving the end ahead of the position shortens the clip without a click",
          "[engine][AUD-40][AUD-48]")
{
    Grid grid(Samples(48000, 0.5f));
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto before = renderer.render(5000);

    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 0, 6000);
    grid.edited();
    const auto after = renderer.render(3000);

    const auto both = joined(before[0], after[0]);
    CHECK(largest_step(both, 4999, 8000) <= 0.5f / static_cast<float>(fade_frames) * 1.01f);
    CHECK(after[0][100] == 0.5f);
    CHECK(silent(after[0], 1000, 3000));
}

TEST_CASE("Moving the end into the final fade of a playing clip does not step",
          "[engine][AUD-40][AUD-48]")
{
    Grid grid(Samples(48000, 0.5f));
    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 0, 6000);
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    // Part way down the end fade.
    const auto before = renderer.render(6000 - fade_frames / 2);

    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 0, 20000);
    grid.edited();
    const auto after = renderer.render(2000);

    const auto both = joined(before[0], after[0]);
    CHECK(largest_step(both, 1, both.size()) <= 0.5f / static_cast<float>(fade_frames) * 1.01f);
    CHECK(after[0].back() == 0.5f);
}

TEST_CASE("Moving the start does not move a clip already playing", "[engine][AUD-48]")
{
    const Samples source = ramp(10000);
    Grid grid(source);
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    const auto before = renderer.render(1000);

    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 5000, std::nullopt);
    grid.edited();
    const auto after = renderer.render(1000);
    CHECK(std::equal(after[0].begin(), after[0].end(), source.begin() + 1000));
    CHECK(before[0].size() == 1000);
}

TEST_CASE("A pending launch plays the region it has when its boundary comes", "[engine][AUD-48]")
{
    Grid grid(Samples(96000, 0.5f));
    grid.project.set_clip_launch_quantization(grid.project.clip_at(grid.track, 0),
        LaunchQuantization{});
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.transport().play());
    (void)renderer.render(1000);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    (void)renderer.render(64);
    REQUIRE(grid.engine.playback(grid.track).pending == grid.clip);

    grid.project.set_clip_region(grid.project.clip_at(grid.track, 0), 1000, 2000);
    grid.project.set_clip_declick(grid.project.clip_at(grid.track, 0), false);
    grid.edited();
    // One bar at 120 bpm in 4/4 is two seconds.
    const auto played = renderer.render(100000);
    std::size_t first = 0;
    while (first < played[0].size() && played[0][first] == 0.0f) {
        ++first;
    }
    REQUIRE(first < played[0].size());
    std::size_t count = 0;
    while (first + count < played[0].size() && played[0][first + count] == 0.5f) {
        ++count;
    }
    CHECK(count == 1000);
}

TEST_CASE("Name, colour and time signature belong to the clip", "[engine][AUD-45][AUD-47]")
{
    Grid grid(ramp(100));
    const AudioClip& clip = *grid.project.track(grid.track).slots[0].clip;
    CHECK(clip.name == "clip");
    CHECK(clip.active);
    CHECK(clip.declick);
    CHECK(clip.gain_db == 0.0);
    CHECK_FALSE(clip.colour.has_value()); // the track's
    const auto file = clip.file;

    grid.project.set_clip_name(grid.project.clip_at(grid.track, 0), "Kick loop");
    grid.project.set_clip_colour(grid.project.clip_at(grid.track, 0),
        Colour{.red = 255, .green = 128, .blue = 0});
    grid.project.set_clip_time_signature(grid.project.clip_at(grid.track, 0),
        TimeSignature{.numerator = 7, .denominator = 8});
    CHECK(clip.name == "Kick loop");
    CHECK(clip.file == file); // never renames the file
    CHECK(clip.colour == Colour{.red = 255, .green = 128, .blue = 0});
    CHECK(clip.time_signature == TimeSignature{.numerator = 7, .denominator = 8});
    CHECK_THROWS_AS(grid.project.set_clip_time_signature(grid.project.clip_at(grid.track, 0),
        TimeSignature{.numerator = 4, .denominator = 3}),
                    std::invalid_argument);

    // Display only: it changes nothing the engine plays.
    grid.edited();
    OfflineRenderer renderer(grid.engine, stereo);
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    CHECK(renderer.render(100)[0] == ramp(100));
    grid.project.set_clip_colour(grid.project.clip_at(grid.track, 0), std::nullopt);
    CHECK_FALSE(clip.colour.has_value());
}
