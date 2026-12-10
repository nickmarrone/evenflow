// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/transport.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cstdint>
#include <thread>
#include <vector>

using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::TickPosition;
using evenflow::engine::TickRate;
using evenflow::engine::Transport;
using evenflow::engine::TransportBlock;
using evenflow::engine::ticks_per_quarter_note;

namespace {

// Runs `frames` frames through the transport in blocks of `block`.
void run(Transport& transport, std::int64_t frames, std::uint32_t block = 256)
{
    while (frames > 0) {
        const auto n = static_cast<std::uint32_t>(std::min<std::int64_t>(block, frames));
        (void)transport.process(n);
        frames -= n;
    }
}

} // namespace

TEST_CASE("A new transport is stopped at tick 0 at 120 BPM", "[engine][TR-1][TR-4]")
{
    Transport transport;
    transport.prepare(48'000);

    const TransportBlock block = transport.process(512);

    CHECK_FALSE(block.playing());
    CHECK(block.start() == TickPosition{});
    CHECK(block.first_tick() == block.end_tick()); // no events while stopped
    const auto state = transport.state();
    CHECK_FALSE(state.playing);
    CHECK(state.tick == 0);
    CHECK(state.tempo == Tempo{});
}

TEST_CASE("Play advances one musical position, block by block", "[engine][TR-1]")
{
    Transport transport;
    transport.prepare(48'000);
    REQUIRE(transport.play());

    const TransportBlock first = transport.process(512);
    CHECK(first.playing());
    CHECK(first.start() == TickPosition{});
    CHECK(first.first_tick() == 0);

    const TransportBlock second = transport.process(512);
    CHECK(second.start() == TickRate(48'000, Tempo{}).advance(TickPosition{}, 512));
    CHECK(second.first_tick() == first.end_tick());

    // One second at 120 BPM is exactly two quarter notes.
    run(transport, 48'000 - 1'024);
    CHECK(transport.state().playing);
    CHECK(transport.state().tick == 2 * ticks_per_quarter_note);
    CHECK(transport.process(1).start() == TickPosition{2 * ticks_per_quarter_note, 0});
}

TEST_CASE("Stop halts the position where it is", "[engine][TR-2]")
{
    Transport transport;
    transport.prepare(44'100);
    REQUIRE(transport.play());
    run(transport, 10'000);
    const Tick stopped_at = transport.state().tick;
    REQUIRE(stopped_at > 0);

    REQUIRE(transport.stop());
    const TransportBlock block = transport.process(256);
    CHECK_FALSE(block.playing());
    CHECK(block.first_tick() == block.end_tick());
    run(transport, 10'000);
    CHECK_FALSE(transport.state().playing);
    CHECK(transport.state().tick == stopped_at);

    // Play resumes from there, skipping nothing.
    const Tick next_event = block.end_tick();
    REQUIRE(transport.play());
    const TransportBlock resumed = transport.process(256);
    CHECK(resumed.playing());
    CHECK(resumed.start().tick == stopped_at);
    CHECK(resumed.first_tick() == next_event);
}

TEST_CASE("Stop while stopped returns to tick 0", "[engine][TR-2]")
{
    Transport transport;
    transport.prepare(48'000);
    REQUIRE(transport.play());
    run(transport, 30'001);

    SECTION("in separate blocks")
    {
        REQUIRE(transport.stop());
        run(transport, 256);
        REQUIRE(transport.state().tick > 0);
        REQUIRE(transport.stop());
    }
    SECTION("within one block")
    {
        // Two stops are two commands, never merged into one.
        REQUIRE(transport.stop());
        REQUIRE(transport.stop());
    }

    const TransportBlock block = transport.process(256);
    CHECK_FALSE(block.playing());
    CHECK(block.start() == TickPosition{});
    CHECK(transport.state().tick == 0);

    // Playing again starts from the very start: an event at tick 0 sounds on
    // the first sample.
    REQUIRE(transport.play());
    const TransportBlock restarted = transport.process(256);
    CHECK(restarted.start() == TickPosition{});
    CHECK(restarted.first_tick() == 0);
    REQUIRE(restarted.contains(0));
    CHECK(restarted.sample_offset(0) == 0);
}

TEST_CASE("Stop while stopped at the start stays at the start", "[engine][TR-2]")
{
    Transport transport;
    transport.prepare(48'000);
    REQUIRE(transport.stop());
    REQUIRE(transport.stop());
    CHECK(transport.process(64).start() == TickPosition{});
}

TEST_CASE("A tempo change takes effect from the next block", "[engine][TR-4]")
{
    Transport transport;
    transport.prepare(48'000);
    REQUIRE(transport.play());
    run(transport, 24'000, 480); // half a second at 120 BPM: one quarter note
    REQUIRE(transport.state().tick == ticks_per_quarter_note);

    transport.set_tempo(Tempo::from_bpm(240.0));
    const TransportBlock block = transport.process(480);
    CHECK(block.rate().tempo() == Tempo::from_bpm(240.0));
    CHECK(transport.state().tempo == Tempo::from_bpm(240.0));
    run(transport, 12'000 - 480, 480); // a quarter second at 240 BPM: one more
    CHECK(transport.state().tick == 2 * ticks_per_quarter_note);

    // A tempo set while stopped applies too.
    transport.set_tempo(Tempo::from_bpm(20.0));
    REQUIRE(transport.stop());
    (void)transport.process(16);
    CHECK(transport.state().tempo == Tempo::from_bpm(20.0));
}

TEST_CASE("Every tick sounds once, on the first sample at or after it", "[engine][TR-6]")
{
    // Blocks of varying length, a tempo change between two blocks, and a stop
    // and a restart; the reference works sample by sample from first
    // principles: a sample at h hundredths of a BPM and rate r adds h * 80 640
    // to a position counted in 1 / (6 000 * r) ticks.
    const std::uint32_t sample_rate = GENERATE(44'100u, 48'000u, 96'000u);
    const std::int32_t first_tempo = GENERATE(2'000, 99'900, 13'333);
    const std::int32_t second_tempo = GENERATE(2'000, 99'900, 9'713);
    CAPTURE(sample_rate, first_tempo, second_tempo);
    const std::int64_t units_per_tick = std::int64_t{6'000} * sample_rate;
    constexpr std::array<std::uint32_t, 6> block_sizes{1, 17, 256, 333, 4'096, 64};

    Transport transport;
    transport.prepare(sample_rate);
    transport.set_tempo(Tempo::from_hundredths_of_bpm(first_tempo));
    REQUIRE(transport.play());

    // For every tick, the played sample on which it sounded.
    constexpr Tick ticks = 600'000;
    std::vector<std::int64_t> sounded_at(ticks, -1);
    std::int64_t played = 0;   // samples played so far
    std::int64_t units = 0;    // reference position of the next sample to play
    std::int32_t hundredths = first_tempo;
    Tick expected_first = 0;
    std::int64_t gaps = 0;
    std::int64_t repeats = 0;

    // At least 80 blocks, so the tempo change and the restart always happen.
    for (std::size_t i = 0; expected_first < ticks || i < 80; ++i) {
        if (i == 40) {
            transport.set_tempo(Tempo::from_hundredths_of_bpm(second_tempo));
            hundredths = second_tempo;
        }
        if (i == 60) {
            REQUIRE(transport.stop());
            run(transport, 1'000);
            REQUIRE(transport.play());
        }
        const std::uint32_t frames = block_sizes[i % block_sizes.size()];
        const TransportBlock block = transport.process(frames);
        REQUIRE(block.playing());
        if (block.first_tick() != expected_first) {
            ++gaps;
        }
        for (Tick t = block.first_tick(); t < block.end_tick() && t < ticks; ++t) {
            if (sounded_at[static_cast<std::size_t>(t)] != -1) {
                ++repeats;
            }
            sounded_at[static_cast<std::size_t>(t)] = played + block.sample_offset(t);
        }
        expected_first = block.end_tick();
        played += frames;
    }
    CHECK(gaps == 0);
    CHECK(repeats == 0);

    // Replay the same samples in the reference and find each tick's first
    // sample at or after it.
    std::int64_t wrong = 0;
    units = 0;
    hundredths = first_tempo;
    std::int64_t sample = 0;
    std::size_t block_index = 0;
    std::int64_t block_end = block_sizes[0];
    for (Tick t = 0; t < ticks; ++t) {
        while (units < t * units_per_tick) {
            units += std::int64_t{hundredths} * ticks_per_quarter_note;
            ++sample;
            while (sample >= block_end) {
                ++block_index;
                if (block_index == 40) {
                    hundredths = second_tempo;
                }
                block_end += block_sizes[block_index % block_sizes.size()];
            }
        }
        if (sounded_at[static_cast<std::size_t>(t)] != sample) {
            ++wrong;
        }
    }
    CHECK(wrong == 0);
}

TEST_CASE("Commands sent from another thread reach the audio thread", "[engine][TR-1][RT-1]")
{
    Transport transport;
    transport.prepare(48'000);

    std::thread ui([&transport] {
        (void)transport.play();
        transport.set_tempo(Tempo::from_bpm(150.0));
    });
    ui.join();

    const TransportBlock block = transport.process(128);
    CHECK(block.playing());
    CHECK(block.rate().tempo() == Tempo::from_bpm(150.0));
}

TEST_CASE("Commands are refused, not lost, when too many are waiting", "[engine][TR-1][RT-1]")
{
    Transport transport;
    transport.prepare(48'000);

    std::size_t accepted = 0;
    for (int i = 0; i < 1'000; ++i) {
        if (transport.stop()) {
            ++accepted;
        }
    }
    CHECK(accepted > 0);
    CHECK(accepted < 1'000);

    (void)transport.process(64); // the audio thread takes them all
    CHECK(transport.play());
    CHECK(transport.process(64).playing());
}

TEST_CASE("A new sample rate keeps the musical position", "[engine][TR-6][IO-5]")
{
    Transport transport;
    transport.prepare(44'100);
    REQUIRE(transport.play());
    run(transport, 100'001);
    REQUIRE(transport.stop());
    (void)transport.process(1);
    const Tick tick = transport.state().tick;

    transport.prepare(96'000);
    const TransportBlock block = transport.process(1);
    CHECK(block.start().tick == tick);
    CHECK(block.start().fraction < block.rate().fraction_denominator());
    CHECK(block.rate().sample_rate() == 96'000);
}
