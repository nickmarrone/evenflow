// SPDX-License-Identifier: AGPL-3.0-or-later

// A clip in Smooth whose launch waits for its boundary gets its stretcher
// ready over the blocks before it, not all in the block it starts in (PERF-1).
// The tests count the windows the stretchers are fed, below the engine's
// surface, since the sound is the same either way.

#include "stretch_rig.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::stretch_rig;

TEST_CASE("A launch that waits gets its stretcher ready a little at a time",
          "[engine][PERF-1][AUD-34]")
{
    Rig quantized;
    quantized.play(slow_bar_blocks, [&](Tick now) { quantized.launch(0, now + 1); });
    CHECK(std::ranges::all_of(quantized.heard, [](float sample) { return sample == 0.0F; }));
    quantized.play(200);

    Rig at_once;
    at_once.play(200, [&](Tick now) { at_once.player.launch(at_once.clips[0], now, LaunchQuantization::none()); });

    // What a launch at once takes in its first block is spread over many.
    CHECK(at_once.pushed.front() > 6);
    CHECK(quantized.most_pushed() <= 2);
    // And it sounds exactly the same.
    const std::span<const float> from_the_bar =
        std::span(quantized.heard).subspan(slow_bar_frames);
    CHECK(std::ranges::equal(from_the_bar, at_once.heard));
    CHECK(std::ranges::any_of(at_once.heard, [](float sample) { return sample != 0.0F; }));
}

TEST_CASE("A launch asked for shortly before its boundary is as ready as it can be",
          "[engine][PERF-1]")
{
    Rig rig;
    rig.play(slow_bar_blocks - 12);
    rig.play(12, [&](Tick now) { rig.launch(0, now); });
    rig.play(100);
    CHECK(rig.most_pushed() <= 3);
    CHECK(rig.player.playing() == ClipId{1});
}

TEST_CASE("After a block that was cut, the step for the next whole one is left as after any other",
          "[engine][PERF-1][PERF-8][TMP-5]")
{
    // As where the tempo changes: what is left of the block is shorter than the next one.
    Rig rig;
    rig.play(200, [&](Tick now) { rig.launch(0, now); });
    rig.play(slow_bar_blocks);
    const std::array<std::uint32_t, 3> parts{block_frames - 20, 20, block_frames};
    int in_cut_blocks = 0;
    int after_them = 0;
    for (int n = 0; n < 300; ++n) {
        for (std::size_t part = 0; part < parts.size(); ++part) {
            const TransportBlock block = rig.transport.process(parts[part]);
            rig.player.follow_transport(block);
            rig.player.begin_block(block, {.grid = rig.clips});
            std::array<double, block_frames> left{};
            std::array<double, block_frames> right{};
            const int before = steps;
            rig.player.render_audio({.grid = rig.clips}, left.data(), right.data(), parts[part],
                                    fade_frames, block.rate().ticks_per_sample(), block_frames);
            (part == 2 ? after_them : in_cut_blocks) += steps - before;
            if (part == 0) {
                continue; // no time in between
            }
            std::array<Stretcher*, 8> waiting{};
            const std::size_t count = rig.player.steps_left(waiting);
            for (Stretcher* const stretcher : std::span(waiting).first(count)) {
                stretcher->do_step();
            }
        }
    }
    CHECK(after_them == 0);
    CHECK(in_cut_blocks < 100); // only those that the last few frames need
}

TEST_CASE("Launches that are replaced or taken back leave no stretcher behind",
          "[engine][PERF-1][GRID-5]")
{
    Rig rig;
    // Near the boundary, so that each begins to get ready.
    rig.play(slow_bar_blocks - 150);
    for (int round = 0; round < 6; ++round) {
        rig.play(5, [&](Tick now) { rig.launch(0, now); });
        rig.play(5, [&](Tick now) { rig.launch(1, now); });
        rig.play(5, [&](Tick now) { rig.player.stop(now, LaunchQuantization{}); });
    }
    CHECK(std::ranges::any_of(rig.pushed, [](int count) { return count > 0; }));
    std::vector<Stretcher*> taken;
    while (Stretcher* const stretcher = rig.stretchers->take()) {
        taken.push_back(stretcher);
    }
    CHECK(taken.size() == StretcherPool::size);
    for (Stretcher* const stretcher : taken) {
        StretcherPool::give_back(stretcher);
    }
    // And the next launch is ready on time.
    const std::size_t from = rig.pushed.size();
    rig.play(slow_bar_blocks + 100, [&](Tick now) { rig.launch(1, now); });
    CHECK(rig.most_pushed(from) <= 2);
    CHECK(rig.player.playing() == ClipId{2});
}

TEST_CASE("An edit before a launch's boundary reaches the clip that starts",
          "[engine][PERF-1][RT-2]")
{
    Rig rig;
    rig.play(slow_bar_blocks - 20, [&](Tick now) { rig.launch(0, now + 1); });
    REQUIRE(std::ranges::any_of(rig.pushed, [](int count) { return count > 0; }));
    {
        // The clip is now another tone; the old graph lasts until it is followed.
        const ClipNode before = std::exchange(rig.clips[0], rig.clip(1, 550.0));
        rig.player.follow({.grid = rig.clips}, fade_frames);
    }
    rig.play(20);
    rig.play(200);

    Rig fresh;
    fresh.clips[0] = fresh.clip(1, 550.0);
    fresh.play(200, [&](Tick now) { fresh.player.launch(fresh.clips[0], now, LaunchQuantization::none()); });
    // Rubber Band's reset() leaves a trace in the first milliseconds of what a
    // used stretcher plays next, so the two are compared after those.
    double furthest = 0.0;
    for (std::size_t n = 4'800; n < fresh.heard.size(); ++n) {
        const double off = static_cast<double>(rig.heard[slow_bar_frames + n])
                           - static_cast<double>(fresh.heard[n]);
        furthest = std::max(furthest, std::abs(off));
    }
    CHECK(furthest < 0.002);
}

TEST_CASE("What is ready for another place of the Timeline is still so in the block that goes there",
          "[engine][PERF-9][TR-15]")
{
    // As the engine does it: gets the place ready until the clip is, goes there, and in the
    // block that does looks for another place, or none.
    const bool another = GENERATE(false, true);
    CAPTURE(another);
    Rig rig;
    TimelineRuns runs;
    runs.add({.clip = rig.clips[0], .start = 0, .end = 64 * bar});
    runs.finish();
    const TrackClips clips{.grid = {}, .timeline = &runs};
    const Tick there = 40 * bar + bar / 3;
    std::optional<Tick> target;
    int most_pushed = 0;
    std::optional<int> blocks_since;
    for (int b = 0; b < 1'000 && blocks_since != 100; ++b) {
        if (b == 100) {
            REQUIRE(rig.transport.locate(there));
        }
        if (target == there && rig.player.is_prepared()) {
            rig.transport.jump_now();
        }
        const TransportBlock block = rig.transport.process(block_frames);
        if (blocks_since || block.first_tick() >= there) {
            blocks_since = blocks_since.value_or(-1) + 1;
        }
        const int before = pushes;
        rig.player.follow_transport(block);
        rig.player.begin_block(block, clips);
        std::optional<Tick> next = rig.transport.jump_waits();
        if (!next && another && blocks_since) {
            next = 20 * bar;
        }
        rig.player.prepare_at(next ? std::optional(TickPosition{.tick = *next}) : std::nullopt,
                              block.along(), std::nullopt, 24'000, next != target, clips);
        target = next;
        std::array<double, block_frames> left{};
        std::array<double, block_frames> right{};
        rig.player.render_audio(clips, left.data(), right.data(), block_frames, fade_frames,
                                block.rate().ticks_per_sample());
        if (b > 0) { // where it starts, at once
            most_pushed = std::max(most_pushed, pushes - before);
        }
    }
    REQUIRE(blocks_since == 100);
    // One for the clip that plays, one for that got ready, and one that fades out.
    CHECK(most_pushed <= 3);
}

TEST_CASE("What was got ready for a launch sounds as at once, however long the blocks are",
          "[engine][PERF-1][AUD-34]")
{
    const std::uint32_t block = GENERATE(128U, 1'024U, 2'048U);
    CAPTURE(block);
    evenflow::test::timeline::Sound sound;
    sound.project.set_tempo(Tempo::from_bpm(100.0));
    sound.project.set_clip_stretch_mode(sound.source, StretchMode::high_quality);
    // Launched in the first block, for its start or for the bar after it.
    const auto launched = [&](LaunchQuantization quantization, std::size_t from) {
        sound.project.set_launch_quantization(quantization);
        Engine engine;
        engine.transport().set_tempo(sound.project.tempo());
        engine.update(sound.project);
        OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                          .max_block_frames = block,
                                          .output_channels = 2});
        REQUIRE(engine.transport().play());
        (void)renderer.render(block);
        REQUIRE(engine.launch_clip(sound.track, sound.source));
        std::vector<float> heard = renderer.render(from + rate)[0];
        heard.erase(heard.begin(), heard.begin() + static_cast<std::ptrdiff_t>(from));
        return heard;
    };
    const std::vector<float> waited = launched(LaunchQuantization{}, slow_bar_frames - block);
    const std::vector<float> at_once = launched(LaunchQuantization::none(), 0);
    double apart = 0.0;
    double whole = 0.0;
    for (std::size_t n = fade_frames; n < rate; ++n) {
        const auto expected = static_cast<double>(at_once[n]);
        const double difference = static_cast<double>(waited[n]) - expected;
        apart += difference * difference;
        whole += expected * expected;
    }
    CHECK(whole > 0.0);
    CHECK(std::sqrt(apart / whole) < 0.05); // noise a frame off is more than its size away
}
