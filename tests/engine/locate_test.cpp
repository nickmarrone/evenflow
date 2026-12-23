// SPDX-License-Identifier: AGPL-3.0-or-later

// Going to another place of the Timeline while it plays (TR-15, TR-17, SYNC-14), without a
// window.

#include "../support/arrange.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::copy_to_timeline;
using namespace evenflow::test::timeline;

namespace {

// Plays `sound` from the start for `before` frames, then goes to `to`, and on for `after`.
struct Jump {
    std::vector<float> heard;
    std::size_t asked = 0;  // the frame it was asked for on
    std::size_t landed = 0; // the frame that plays `to`
};
Jump jump(const Sound& sound, std::uint32_t block, std::size_t before, Tick to, std::size_t after)
{
    Engine engine;
    engine.transport().set_tempo(sound.project.tempo());
    engine.update(sound.project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = block,
                                      .output_channels = 2});
    REQUIRE(engine.transport().play());
    Jump result;
    const auto step = [&] {
        const std::vector<float> part = renderer.render(block)[0];
        result.heard.insert(result.heard.end(), part.begin(), part.end());
    };
    while (result.heard.size() < before) {
        step();
    }
    result.asked = result.heard.size();
    REQUIRE(engine.transport().locate(to));
    const Tick was = engine.transport().state().tick;
    // It lands far ahead of where it was, or behind.
    while (std::abs(engine.transport().state().tick - was) < 2 * bar) {
        result.landed = result.heard.size();
        step();
        REQUIRE(result.heard.size() < result.asked + static_cast<std::size_t>(rate));
    }
    while (result.heard.size() < result.landed + after) {
        step();
    }
    return result;
}

} // namespace

TEST_CASE("A locate while playing ends the notes of the old place and plays those of the new",
          "[engine][TR-15][TR-16]")
{
    const std::uint32_t block = GENERATE(16U, 128U, 441U, 4096U);
    CAPTURE(block);
    Notes rig(block);
    const ClipId low = rig.clip({{.pitch = 40, .start = 0, .length = bar, .velocity = 70}});
    rig.project.set_midi_clip_loop(copy_to_timeline(rig.project, low, rig.track, 0), false);
    const ClipId high = // in its Slot
        rig.clip({{.pitch = 80, .start = 0, .length = 3 * quarter, .velocity = 90},
                  {.pitch = 81, .start = 2 * quarter + 7, .length = quarter, .velocity = 91}});
    rig.project.set_midi_clip_loop(copy_to_timeline(rig.project, high, rig.track, 8 * bar), false);
    rig.play(0);
    rig.device.step(static_cast<std::size_t>(5 * block));
    REQUIRE(rig.engine.transport().locate(8 * bar + quarter + 1));
    rig.device.step(static_cast<std::size_t>(2 * rate));
    // There is nothing to get ready, so it goes there a block later.
    const std::int64_t landed = 6 * static_cast<std::int64_t>(block);
    const auto at = [&](Tick tick) {
        return landed + frame_of(8 * bar + tick, 8 * bar + quarter + 1, Tempo{});
    };
    CHECK(rig.heard()
          == std::vector<Event>{{0, true, 40, 70},
                                {landed, false, 40, 0},
                                {landed, true, 80, 90},
                                {at(2 * quarter + 7), true, 81, 91},
                                {at(3 * quarter), false, 80, 0},
                                {at(3 * quarter + 7), false, 81, 0}});
}

TEST_CASE("The old place sounds until the new one is ready, which then sounds from its sample",
          "[engine][TR-15][TR-16]")
{
    const std::uint32_t block = GENERATE(64U, 441U, 2048U);
    const int kind = GENERATE(0, 1, 2);
    CAPTURE(block, kind);
    Sound sound;
    sound.project.set_tempo(Tempo::from_bpm(101.0));
    const ClipId near = copy_to_timeline(sound.project, sound.source, sound.track, 0);
    const ClipId far = copy_to_timeline(sound.project, sound.source, sound.track, 8 * bar + 1'000);
    for (const ClipId clip : {near, far}) {
        if (kind == 0) {
            sound.project.set_clip_stretch(clip, false);
        } else {
            sound.project.set_clip_stretch_mode(clip, kind == 1 ? StretchMode::repitch
                                                                : StretchMode::high_quality);
        }
    }
    const Tick to = 8 * bar + 1'000 + quarter;
    constexpr auto second = static_cast<std::size_t>(rate);
    const Jump jumped = jump(sound, block, second / 2, to, second);
    CHECK(jumped.landed - jumped.asked <= second / 2 + block);

    const std::vector<float> stayed = sound.render(jumped.landed + second, block);
    CHECK(first_difference(jumped.heard, stayed) >= jumped.landed);
    const std::vector<float> there = sound.render(second, block, to);
    // In High quality, what is got ready beforehand is stretched in other steps than what is
    // not, so it is a little different. A frame off, noise would be more than its own size
    // away.
    double apart = 0.0;
    double whole = 0.0;
    for (std::size_t n = fade; n < second; ++n) {
        const auto expected = static_cast<double>(there[n]);
        const double difference = static_cast<double>(jumped.heard[jumped.landed + n]) - expected;
        apart += difference * difference;
        whole += expected * expected;
    }
    CHECK(whole > 0.0);
    CHECK(std::sqrt(apart / whole) < (kind == 2 ? 0.05 : 1.0e-4));
}

TEST_CASE("The more there is to get ready, the longer a locate takes, up to half a second",
          "[engine][TR-15]")
{
    const auto taken = [](int tracks) {
        Sound sound;
        sound.project.set_tempo(Tempo::from_bpm(101.0));
        for (int n = 0; n < tracks; ++n) {
            const TrackId track = n == 0 ? sound.track : sound.project.add_audio_track("More");
            sound.project.set_clip_stretch_mode(
                copy_to_timeline(sound.project, sound.source, track, 8 * bar),
                StretchMode::high_quality);
        }
        const Jump jumped = jump(sound, 128, 1'000, 8 * bar + quarter, 128);
        return jumped.landed - jumped.asked;
    };
    const std::size_t one = taken(1);
    const std::size_t many = taken(40);
    CHECK(one < many);
    CHECK(many <= static_cast<std::size_t>(rate / 2 + 2 * 128));
}

TEST_CASE("A later locate takes the place of one that waits, and a stop goes there at once",
          "[engine][TR-15][TR-21]")
{
    Transport transport;
    transport.prepare(static_cast<std::uint32_t>(rate));
    REQUIRE(transport.play());
    (void)transport.process(4'800);
    REQUIRE(transport.locate(5 * bar));
    (void)transport.process(64);
    CHECK(transport.jump_waits() == std::optional<Tick>(5 * bar));
    REQUIRE(transport.locate(7 * bar));
    transport.jump_now(); // for the one before, which is not where to go any more
    const TransportBlock still = transport.process(64);
    CHECK(still.first_tick() < bar);
    CHECK(transport.jump_waits() == std::optional<Tick>(7 * bar));
    transport.jump_now();
    const TransportBlock there = transport.process(64);
    CHECK(there.first_tick() == 7 * bar);
    CHECK(there.sample_offset(7 * bar) == 0);
    CHECK_FALSE(transport.jump_waits());

    REQUIRE(transport.locate(2 * bar));
    REQUIRE(transport.stop());
    (void)transport.process(64);
    CHECK_FALSE(transport.state().playing);
    CHECK(transport.state().tick == 2 * bar);
    CHECK_FALSE(transport.jump_waits());
}

TEST_CASE("A locate leaves the clips of the Grid playing on where they are", "[engine][TR-17]")
{
    const auto heard = [](bool goes) {
        Notes rig(128);
        rig.project.set_launch_quantization(LaunchQuantization::none());
        const ClipId clip =
            rig.clip({{.pitch = 60, .start = 0, .length = quarter + 11, .velocity = 90},
                      {.pitch = 62, .start = 2 * quarter + 5, .length = quarter, .velocity = 80}});
        rig.play(0);
        REQUIRE(rig.engine.launch_clip(rig.track, clip));
        // In the middle of the first note.
        rig.device.step(static_cast<std::size_t>(128 * 50));
        if (goes) {
            REQUIRE(rig.engine.transport().locate(9 * bar + 1'234));
        }
        rig.device.step(static_cast<std::size_t>(5 * rate));
        return rig.heard();
    };
    const std::vector<Event> stayed = heard(false);
    const std::vector<Event> went = heard(true);
    REQUIRE(went.size() == stayed.size());
    for (std::size_t n = 0; n < went.size(); ++n) {
        CAPTURE(n, went[n], stayed[n]);
        CHECK(went[n].on == stayed[n].on);
        CHECK(went[n].pitch == stayed[n].pitch);
        // The part of a tick that a locate leaves out can put it a sample off.
        CHECK(std::abs(went[n].frame - stayed[n].frame) <= 1);
    }
}

TEST_CASE("A launch that waits starts at a boundary of the place gone to", "[engine][TR-17]")
{
    Notes rig(128);
    rig.project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::one_bar});
    const ClipId clip =
        rig.clip({{.pitch = 60, .start = 0, .length = quarter, .velocity = 90}});
    rig.project.set_midi_clip_loop(clip, false);
    rig.play(0);
    rig.device.step(1'280);
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.device.step(1'280);
    REQUIRE(rig.engine.transport().locate(6 * bar + 3 * quarter));
    rig.device.step(static_cast<std::size_t>(3 * rate));
    const std::int64_t landed = 2 * 1'280 + 128;
    CHECK(rig.heard()
          == std::vector<Event>{{landed + rate / 2, true, 60, 90}, {landed + rate, false, 60, 0}});
}
