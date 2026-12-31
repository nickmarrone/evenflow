// SPDX-License-Identifier: AGPL-3.0-or-later

// Clips in Slices (AUD-61..66), rendered offline through the engine.

#include "drum_loops.hpp"
#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::add_unity_track;
using evenflow::test::drummer;
using evenflow::test::DrumLoop;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

using Samples = std::vector<float>;

constexpr std::uint32_t rate = 48'000;
constexpr std::size_t bar_frames = 96'000; // of the clip, at 120 BPM
constexpr Tick bar = 4 * ticks_per_quarter_note;
constexpr std::size_t fade = 192;

// Every frame its own, so that it is known where in the file a sound comes from.
Samples noise(std::size_t frames)
{
    std::minstd_rand random(11);
    Samples samples(frames);
    for (float& sample : samples) {
        sample = static_cast<float>(random() % 100'000) / 100'000.0F - 0.5F;
    }
    return samples;
}
Samples tone(std::size_t frames)
{
    Samples samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(
            0.5 * std::sin(2.0 * std::numbers::pi * 100.0 * static_cast<double>(n) / rate));
    }
    return samples;
}

// A clip of a bar at 120 BPM, with hits where they are said to be.
struct Sliced {
    static constexpr std::array<std::size_t, 5> hits{0, 24'000, 37'003, 72'011, bar_frames};

    TempFolder folder;
    Project project{folder.path() / "Song"};
    TrackId track = add_unity_track(project, "Audio");
    ClipId clip{};
    Engine engine;

    explicit Sliced(const Samples& source, bool loop = false)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto file = folder.write("bar.wav", float_wav_file(rate, {source}));
        clip = project.import_audio_clip(track, 0, file, true).id;
        project.set_clip_loop(clip, loop);
        project.set_transient_sensitivity(clip, 0.0);
        for (const std::size_t hit : {hits[1], hits[2], hits[3]}) {
            project.add_transient(clip, hit);
        }
        project.set_clip_stretch_mode(clip, StretchMode::slices);
        engine.update(project);
    }
    void set(const SliceSettings& slices)
    {
        project.set_clip_slices(clip, slices);
        engine.update(project);
    }
    Samples play(double bpm, std::size_t frames, std::uint32_t block = 64)
    {
        engine.transport().set_tempo(Tempo::from_bpm(bpm));
        OfflineRenderer renderer(
            engine, {.sample_rate = rate, .max_block_frames = block, .output_channels = 2});
        REQUIRE(engine.launch_clip(track, clip));
        return renderer.render(frames)[0];
    }
};

// The first frame at or after a tick (TR-6).
std::size_t frame_of(double tick, double bpm)
{
    const double per_frame = bpm * static_cast<double>(ticks_per_quarter_note) / 60.0 / rate;
    return static_cast<std::size_t>(std::ceil(tick / per_frame - 1.0e-6));
}
double tick_of(std::size_t frame)
{
    return static_cast<double>(frame) * static_cast<double>(bar) / bar_frames;
}

// How many frames of `heard` from `at` on are those of `source` from `from` on, `by` apart.
std::size_t same(const Samples& heard, std::size_t at, const Samples& source, std::size_t from,
                 std::size_t by = 1)
{
    std::size_t n = 0;
    while (at + n < heard.size() && from + n * by < source.size()
           && std::abs(heard[at + n] - source[from + n * by]) < 1.0e-6F) {
        ++n;
    }
    return n;
}
float loudest(const Samples& heard, std::size_t from, std::size_t to)
{
    float most = 0.0F;
    for (std::size_t n = from; n < std::min(to, heard.size()); ++n) {
        most = std::max(most, std::abs(heard[n]));
    }
    return most;
}
float largest_step(const Samples& heard)
{
    float most = 0.0F;
    for (std::size_t n = 1; n < heard.size(); ++n) {
        most = std::max(most, std::abs(heard[n] - heard[n - 1]));
    }
    return most;
}

} // namespace

TEST_CASE("In Slices every hit is as it is in the file, on its position, at any tempo",
          "[engine][AUD-61][AUD-62][AUD-63]")
{
    const double bpm = GENERATE(60.0, 97.31, 119.0, 121.5, 180.0, 240.0);
    const std::uint32_t block = GENERATE(64U, 441U, 1'000U);
    CAPTURE(bpm, block);
    const Samples source = noise(bar_frames);
    Sliced rig(source);
    const std::size_t end = frame_of(static_cast<double>(bar), bpm);
    const Samples heard = rig.play(bpm, end + 1'000, block);
    for (std::size_t n = 0; n + 1 < Sliced::hits.size(); ++n) {
        const std::size_t hit = Sliced::hits[n];
        const std::size_t next = Sliced::hits[n + 1];
        const std::size_t at = frame_of(tick_of(hit), bpm);
        const std::size_t until = frame_of(tick_of(next), bpm);
        CAPTURE(hit);
        // All of it, but for the fade to the next and what is told to be before its hit.
        CHECK(same(heard, at, source, hit) >= std::min(until - at - fade, next - hit - 100));
    }
    CHECK(loudest(heard, end, heard.size()) == 0.0F);
}

TEST_CASE("At its own tempo a clip in Slices plays its file bit for bit", "[engine][AUD-64]")
{
    const Samples source = noise(bar_frames);
    Sliced rig(source, true);
    const auto cut = GENERATE(CutAt::transients, CutAt::sixteenth);
    rig.set({.cut_at = cut});
    const Samples heard = rig.play(120.0, 3 * bar_frames);
    for (std::size_t n = 0; n < heard.size(); ++n) {
        if (heard[n] != source[n % bar_frames]) {
            FAIL("first difference at " << n);
        }
    }
}

TEST_CASE("A loop in Slices is the same each time round", "[engine][AUD-65][AUD-41]")
{
    const Samples source = noise(bar_frames);
    Sliced rig(source, true);
    // From the middle of a slice to that of another.
    rig.project.set_clip_loop(rig.clip, true, bar / 8, bar / 2);
    rig.engine.update(rig.project);
    constexpr std::size_t pass = 32'000; // half a bar at 180 BPM
    const Samples heard = rig.play(180.0, 5 * pass);
    const std::size_t from = frame_of(static_cast<double>(bar) / 8.0, 180.0);
    for (std::size_t n = from + pass; n + pass < heard.size(); ++n) {
        if (std::abs(heard[n] - heard[n + pass]) > 1.0e-6F) {
            FAIL("first difference at " << n);
        }
    }
    CHECK(same(heard, from + pass, source, 12'000) >= 7'500); // up to the hit at 24 000
}

TEST_CASE("Slices are cut at every note of a length", "[engine][AUD-62]")
{
    const auto [cut, notes] = GENERATE(std::pair{CutAt::quarter, 4U}, std::pair{CutAt::eighth, 8U},
                                       std::pair{CutAt::sixteenth, 16U},
                                       std::pair{CutAt::thirty_second, 32U});
    CAPTURE(notes);
    const Samples source = noise(bar_frames);
    Sliced rig(source);
    rig.set({.cut_at = cut});
    const Samples heard = rig.play(150.0, 76'800);
    for (std::size_t n = 0; n < notes; ++n) {
        CHECK(same(heard, n * 76'800 / notes, source, n * bar_frames / notes)
              >= 76'800 / notes - fade);
    }
}

TEST_CASE("What is left after a slice is filled or silent, and slices can be shorter",
          "[engine][AUD-63]")
{
    const Samples source = noise(bar_frames);
    // Each in a rig of its own: in one of them the clip would sound still.
    const auto play = [&source](const SliceSettings& slices, double bpm, std::size_t frames) {
        Sliced rig(source);
        rig.set(slices);
        return rig.play(bpm, frames);
    };
    // At half the tempo, the slice of 24 000 frames has 48 000.
    const Samples filled = play({}, 60.0, 48'000);
    CHECK(loudest(filled, 24'000, 28'000) > 0.3F);
    CHECK(loudest(filled, 34'000, 38'000) < 0.8F * loudest(filled, 24'000, 28'000));
    CHECK(loudest(filled, 46'000, 47'000) < 0.1F);

    const Samples silent = play({.fill = false}, 60.0, 48'000);
    CHECK(same(silent, 0, source, 0) >= 24'000 - fade - 1);
    CHECK(loudest(silent, 24'000, 48'000 - fade) == 0.0F);

    const Samples dry = play({.length = 0.25}, 120.0, bar_frames);
    CHECK(same(dry, 0, source, 0) >= 6'000 - fade - 1);
    CHECK(loudest(dry, 6'000, 24'000 - fade) == 0.0F);
    CHECK(same(dry, 24'000, source, 24'000) >= 3'000);
    Sliced rig(source);
    CHECK_THROWS_AS(rig.project.set_clip_slices(rig.clip, {.length = 0.0}), std::invalid_argument);
}

TEST_CASE("Nothing clicks in Slices", "[engine][AUD-63][AUD-66]")
{
    Sliced rig(tone(bar_frames), true);
    const double bpm = GENERATE(61.7, 118.9, 164.4, 230.0);
    const bool fill = GENERATE(true, false);
    const double length = GENERATE(1.0, 0.4);
    CAPTURE(bpm, fill, length);
    rig.set({.cut_at = CutAt::eighth, .length = length, .fill = fill});
    CHECK(largest_step(rig.play(bpm, 3 * bar_frames)) < 0.02F);
}

TEST_CASE("The mode and its settings change under a playing clip without a click",
          "[engine][AUD-66]")
{
    Sliced rig(tone(bar_frames), true);
    rig.engine.transport().set_tempo(Tempo::from_bpm(133.0));
    OfflineRenderer renderer(
        rig.engine, {.sample_rate = rate, .max_block_frames = 128, .output_channels = 2});
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    Samples heard;
    const auto go_on = [&] {
        rig.engine.update(rig.project);
        const auto more = renderer.render(7'000)[0];
        heard.insert(heard.end(), more.begin(), more.end());
    };
    const SliceSettings kept{.cut_at = CutAt::sixteenth, .length = 0.7, .fill = false};
    go_on();
    rig.project.set_clip_slices(rig.clip, kept);
    go_on();
    for (const StretchMode mode : {StretchMode::repitch, StretchMode::slices,
                                   StretchMode::high_quality, StretchMode::slices}) {
        rig.project.set_clip_stretch_mode(rig.clip, mode);
        go_on();
    }
    rig.project.set_clip_transpose(rig.clip, 5);
    go_on();
    CHECK(largest_step(heard) < 0.03F);
    CHECK(loudest(heard, 0, heard.size()) > 0.3F);
    CHECK(rig.project.track(rig.track).slots[0].clip.audio()->slices == kept);
}

TEST_CASE("Transposed, slices play faster from the same positions", "[engine][AUD-65]")
{
    const Samples source = noise(bar_frames);
    Sliced rig(source);
    rig.project.set_clip_transpose(rig.clip, 12);
    rig.engine.update(rig.project);
    for (const double bpm : {120.0, 90.0}) {
        const Samples heard = rig.play(bpm, frame_of(static_cast<double>(bar), bpm));
        for (std::size_t n = 0; n + 1 < Sliced::hits.size(); ++n) {
            const std::size_t hit = Sliced::hits[n];
            CHECK(same(heard, frame_of(tick_of(hit), bpm), source, hit, 2)
                  >= (Sliced::hits[n + 1] - hit) / 2 - 100);
        }
    }
}

TEST_CASE("A tempo that moves does not bend the pitch of slices", "[engine][AUD-65]")
{
    const Samples source = noise(bar_frames);
    Sliced rig(source);
    rig.engine.transport().set_tempo(Tempo::from_bpm(100.0));
    OfflineRenderer renderer(
        rig.engine, {.sample_rate = rate, .max_block_frames = 64, .output_channels = 2});
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    Samples heard;
    for (int n = 0; n < 1'000; ++n) {
        rig.engine.transport().set_tempo(Tempo::from_bpm(100.0 + 0.05 * n));
        const auto more = renderer.render(64)[0];
        heard.insert(heard.end(), more.begin(), more.end());
    }
    std::size_t found = 0;
    for (const std::size_t hit : {Sliced::hits[1], Sliced::hits[2]}) {
        for (std::size_t at = 0; at < heard.size(); ++at) {
            if (same(heard, at, source, hit) >= 8'000) {
                ++found;
                break;
            }
        }
    }
    CHECK(found == 2);
}

TEST_CASE("How a clip is sliced is saved with the Project", "[engine][AUD-66][PRJ-4]")
{
    Sliced rig(noise(bar_frames));
    const SliceSettings slices{.cut_at = CutAt::eighth, .length = 0.35, .fill = false};
    rig.project.set_clip_slices(rig.clip, slices);
    save_project(rig.project);
    const Project opened = open_project(rig.project.folder());
    const AudioClip& clip = *opened.tracks()[0].slots[0].clip.audio();
    CHECK(clip.stretch_mode == StretchMode::slices);
    CHECK(clip.slices == slices);
}

TEST_CASE("A clip is cut as soon as its transients are found, and offline waits for them",
          "[engine][AUD-61][AUD-51]")
{
    TempFolder folder;
    const DrumLoop drums = drummer(120.0, 120.0, 16);
    {
        Project project{folder.path() / "Song"};
        project.set_launch_quantization(LaunchQuantization::none());
        const TrackId track = add_unity_track(project, "Audio");
        const auto file = folder.write("drums.wav", float_wav_file(rate, drums.channels));
        const ClipId clip = project.import_audio_clip(track, 0, file, true).id;
        project.set_clip_stretch_mode(clip, StretchMode::slices);
        save_project(project);
    }
    TempFolder cache; // which has none of them
    const Project project = open_project(
        folder.path() / "Song", {.cache = std::make_shared<DecodeCache>(cache.path())});
    const AudioClip& clip = *project.tracks()[0].slots[0].clip.audio();
    Engine live;
    live.prepare({.sample_rate = rate, .max_block_frames = 480, .output_channels = 2});
    live.update(project);
    const bool looks = !clip.found_transients->complete();
    Engine offline;
    offline.update(project);
    OfflineRenderer renderer(
        offline, {.sample_rate = rate, .max_block_frames = 480, .output_channels = 2});
    REQUIRE(clip.found_transients->complete());
    CHECK(live.poll_plugins() == looks);
    CHECK_FALSE(live.poll_plugins());
    live.release();

    // One of the hits, at another tempo.
    offline.transport().set_tempo(Tempo::from_bpm(1.5 * clip.implied_tempo().bpm()));
    REQUIRE(offline.launch_clip(project.tracks()[0].id, clip.id));
    const Samples heard = renderer.render(5 * rate)[0];
    const std::size_t hit = transients_of(clip)[9];
    const AnchorMap map(clip.anchors, 1.0, frames_per_tick(rate, clip.source_tempo));
    const std::size_t at = frame_of(map.tick_at(static_cast<double>(hit)),
                                    offline.transport().state().tempo.bpm());
    CHECK(same(heard, at, drums.channels[0], hit) > 1'000);
}

TEST_CASE("A drummer off the beat is straightened, and in Slices as sharp at another tempo",
          "[engine][AUD-54][AUD-55][AUD-60][AUD-61][acceptance][scenario-53]")
{
    TempFolder folder;
    Project project{folder.path() / "Song"};
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = add_unity_track(project, "Audio");
    const DrumLoop drums = drummer(118.0, 122.0, 16, 30.0);
    const auto file = folder.write("drums.wav", float_wav_file(rate, drums.channels));
    const ClipId id = project.import_audio_clip(track, 0, file, true).id;
    const auto clip = [&]() -> const AudioClip& {
        return *project.track(track).slots[0].clip.audio();
    };
    CHECK(std::abs(clip().implied_tempo().bpm() - 120.0) < 4.0);
    REQUIRE(project.follow_beats(id, Project::Follow::bars));
    constexpr Tick step = ticks_per_quarter_note / 4;
    REQUIRE(project.quantize_transients(id, step, 1.0, {}) > 40);
    project.set_clip_stretch_mode(id, StretchMode::slices);
    project.set_clip_loop(id, false);

    Engine engine;
    engine.update(project);
    const double bpm = 180.0;
    engine.transport().set_tempo(Tempo::from_bpm(bpm));
    OfflineRenderer renderer(
        engine, {.sample_rate = rate, .max_block_frames = 256, .output_channels = 2});
    REQUIRE(engine.launch_clip(track, id));
    const Samples heard =
        renderer.render(frame_of(static_cast<double>(clip().region_end_tick()), bpm))[0];
    const AnchorMap map(clip().anchors, 1.0, frames_per_tick(rate, clip().source_tempo));
    std::size_t sharp = 0;
    std::size_t in_time = 0;
    std::size_t all = 0;
    for (const std::size_t hit : transients_of(clip())) {
        const double tick = map.tick_at(static_cast<double>(hit));
        if (tick < static_cast<double>(clip().start_tick)
            || tick + static_cast<double>(step) > static_cast<double>(clip().region_end_tick())) {
            continue;
        }
        ++all;
        const double off = tick - std::round(tick / static_cast<double>(step))
                                      * static_cast<double>(step);
        in_time += std::abs(off) / static_cast<double>(ticks_per_quarter_note) * 60.0 / bpm
                           < 0.005
                       ? 1U
                       : 0U;
        sharp += same(heard, frame_of(tick, bpm), drums.channels[0], hit) >= rate / 100 ? 1U : 0U;
    }
    CHECK(all > 100);
    CHECK(in_time == all);
    CHECK(sharp == all);
}

TEST_CASE("In Slices a groove moves the cuts, and nothing is heard twice",
          "[engine][GRV-6][acceptance]")
{
    constexpr Tick eighth = ticks_per_quarter_note / 2;
    const std::uint32_t block = GENERATE(64U, 1'000U);
    const double amount = GENERATE(0.0, 0.5, 1.0, 1.3);
    CAPTURE(block, amount);
    const Samples source = noise(bar_frames);
    Sliced rig(source);
    rig.set({.fill = false});
    // The second eighth of each beat later, the first earlier.
    const Groove groove{.id = {},
                        .name = "Mine",
                        .step = eighth,
                        .steps = {{.move = -2'000, .velocity = 0}, {.move = 8'000, .velocity = 0}}};
    rig.project.set_clip_groove(rig.clip, GrooveUse{.groove = rig.project.add_groove(groove)});
    rig.project.set_groove_amount(amount);
    rig.engine.update(rig.project);
    const Samples heard = rig.play(120.0, bar_frames + 1'000, block);

    std::vector<std::size_t> starts;
    for (std::size_t n = 0; n + 1 < Sliced::hits.size(); ++n) {
        const double tick = tick_of(Sliced::hits[n]);
        const Groove::Place place = groove.at(static_cast<Tick>(std::llround(tick)));
        // The clip's start stays.
        starts.push_back(frame_of(
            n == 0 ? 0.0 : tick + amount * static_cast<double>(place.step.move), 120.0));
    }
    starts.push_back(bar_frames);
    for (std::size_t n = 0; n + 1 < Sliced::hits.size(); ++n) {
        CAPTURE(n);
        const std::size_t hit = Sliced::hits[n];
        const std::size_t lasts = std::min(starts[n + 1] - starts[n], Sliced::hits[n + 1] - hit);
        CHECK(same(heard, starts[n], source, hit) >= lasts - 2 * fade);
        // Where the next one is later, it is silent in between: no hit comes again.
        if (starts[n + 1] - starts[n] > Sliced::hits[n + 1] - hit + 2 * fade) {
            CHECK(loudest(heard, starts[n] + lasts + 2, starts[n + 1] - fade) == 0.0F);
        }
    }
}

TEST_CASE("A groove that would have cuts cross leaves them in their order", "[engine][GRV-6]")
{
    const Samples source = noise(bar_frames);
    Sliced rig(source, true);
    constexpr Tick quarter = ticks_per_quarter_note;
    const Groove groove{.id = {},
                        .name = "Far",
                        .step = quarter,
                        .steps = {{.move = 0, .velocity = 0},
                                  {.move = quarter / 2, .velocity = 0},
                                  {.move = -quarter / 2, .velocity = 0},
                                  {.move = quarter / 2, .velocity = 0}}};
    rig.project.set_clip_groove(
        rig.clip, GrooveUse{.groove = rig.project.add_groove(groove), .timing = 200});
    rig.project.set_groove_amount(1.3);
    rig.engine.update(rig.project);
    const Samples heard = rig.play(120.0, 3 * bar_frames);
    // Each time round the same, from the first beat on.
    CHECK(same(heard, bar_frames, source, 0) > 1'000);
    for (std::size_t n = fade; n + fade < bar_frames; n += 97) {
        REQUIRE(heard[bar_frames + n] == heard[2 * bar_frames + n]);
    }
}

TEST_CASE("Written into an audio clip, a groove is Anchors at its hits", "[engine][GRV-5][GRV-6]")
{
    constexpr Tick eighth = ticks_per_quarter_note / 2;
    Sliced rig(noise(bar_frames));
    const Groove groove{.id = {},
                        .name = "Mine",
                        .step = eighth,
                        .steps = {{.move = -2'000, .velocity = 0}, {.move = 8'000, .velocity = 0}}};
    rig.project.set_clip_groove(rig.clip, GrooveUse{.groove = rig.project.add_groove(groove)});
    rig.project.write_groove(rig.clip);
    const AudioClip& clip = *rig.project.track(rig.track).slots.at(0).clip.audio();
    CHECK_FALSE(clip.groove);
    CHECK(clip.start_tick == 0);
    CHECK(clip.region_end_tick() == bar);
    for (const std::size_t hit : {Sliced::hits[1], Sliced::hits[2], Sliced::hits[3]}) {
        const auto there = std::ranges::find(clip.anchors, hit, &Anchor::sample);
        REQUIRE(there != clip.anchors.end());
        const double tick = tick_of(hit);
        const Tick moved = groove.at(static_cast<Tick>(std::llround(tick))).step.move;
        CHECK(std::abs(static_cast<double>(there->tick) - tick - static_cast<double>(moved)) <= 1.0);
    }
    // And its hits give a groove as notes do.
    CHECK(rig.project.groove_from_clip(rig.clip, eighth, "Of it").steps.size() == 8);
}
