// SPDX-License-Identifier: AGPL-3.0-or-later

// The transport with a beat that others share (SYNC-20 to 22). What they do is made up here;
// tests/tempo_sync has real ones.

#include <evenflow/engine/shared_beat.hpp>
#include <evenflow/engine/transport.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <optional>

using namespace evenflow::engine;
using Catch::Approx;

namespace {

constexpr std::uint32_t rate = 48'000;
constexpr std::uint32_t frames = 256;
constexpr auto quarter = static_cast<double>(ticks_per_quarter_note);

// Others, whose beat goes on by itself, and a transport that hears of it.
struct Together {
    Transport transport;
    SharedBeat beat;
    double bpm = 120.0; // theirs, as exactly as it is
    std::optional<TransportBlock> block;

    explicit Together(bool alone = false)
    {
        transport.prepare(rate);
        beat.alone = alone;
    }
    void run()
    {
        beat.tempo = Tempo::from_bpm(bpm);
        transport.share(&beat);
        block = transport.process(frames);
        beat.plays.reset();
        beat.stops = false;
        beat.ticks += frames * bpm / 60.0 / rate * quarter;
    }
    void run_for(double seconds)
    {
        for (double at = 0.0; at < seconds; at += static_cast<double>(frames) / rate) {
            run();
        }
    }
    // How far it is from their beat, in seconds, before the next block.
    [[nodiscard]] double off() const
    {
        const double own = static_cast<double>(transport.state().tick);
        const double apart = std::remainder(beat.ticks - own, quarter);
        return std::abs(apart) / quarter * 60.0 / bpm;
    }
};

} // namespace

TEST_CASE("Playing starts on the shared bar", "[engine][SYNC-20]")
{
    Together all;
    all.beat.ticks = 1.5 * quarter;
    REQUIRE(all.transport.play());
    all.run();
    CHECK_FALSE(all.block->playing());
    CHECK(all.block->launches_wait());
    int blocks = 0;
    while (!all.block->playing() && blocks < 2'000) {
        const double before = all.beat.ticks;
        all.run();
        ++blocks;
        if (all.block->playing()) {
            CHECK(all.block->first_tick() == 0);
            const double at = before + all.block->lead_in() * all.block->rate().ticks_per_sample();
            CHECK(at == Approx(4.0 * quarter).margin(all.block->rate().ticks_per_sample()));
        }
    }
    REQUIRE(all.block->playing());
    all.run_for(20.0);
    CHECK(all.off() < 0.0005);

    SECTION("from within a bar it is that far into theirs")
    {
        REQUIRE(all.transport.stop());
        all.run();
        REQUIRE(all.transport.locate(5 * ticks_per_quarter_note));
        REQUIRE(all.transport.play());
        for (all.run(); !all.block->playing();) {
            all.run();
        }
        all.run();
        const double bar = 4.0 * quarter;
        CHECK(std::abs(std::remainder(all.beat.ticks - static_cast<double>(
                                                           all.transport.state().tick),
                                      bar))
              < 0.001 * quarter);
    }
    SECTION("and not after it was stopped while it waits")
    {
        REQUIRE(all.transport.stop());
        all.run();
        all.beat.ticks = 16.5 * quarter;
        REQUIRE(all.transport.play());
        all.run();
        REQUIRE(all.transport.stop());
        all.run_for(4.0);
        CHECK_FALSE(all.block->playing());
    }
}

TEST_CASE("A Quantum is waited for, and alone nothing is", "[engine][SYNC-20]")
{
    Together all;
    all.beat.bar = ticks_per_quarter_note;
    all.beat.ticks = 1.5 * quarter;
    REQUIRE(all.transport.play());
    all.run_for(0.24);
    CHECK_FALSE(all.block->playing());
    all.run_for(0.03);
    CHECK(all.block->playing());

    Together one(true);
    one.beat.ticks = 1.5 * quarter;
    REQUIRE(one.transport.locate(6 * ticks_per_quarter_note));
    REQUIRE(one.transport.play());
    one.run();
    CHECK(one.block->playing());
    CHECK(one.block->lead_in() == 0);
    REQUIRE(one.transport.gives_beat());
    CHECK(one.transport.gives_beat()->into_bar == 2 * ticks_per_quarter_note);
    one.run();
    CHECK_FALSE(one.transport.gives_beat());
}

TEST_CASE("It moves toward the shared beat without a jump", "[engine][SYNC-20]")
{
    Together all(true);
    REQUIRE(all.transport.play());
    all.run();
    // Others come, whose beat is a fifth of one ahead; their tempo is not quite what we have.
    all.beat.alone = false;
    all.beat.ticks = 7.2 * quarter;
    all.bpm = 120.0037;
    Tick next = all.block->end_tick();
    for (int n = 0; n < 1'500; ++n) { // 8 s
        all.run();
        REQUIRE(all.block->moved() == 0);
        REQUIRE(all.block->first_tick() == next);
        next = all.block->end_tick();
    }
    CHECK(all.off() < 0.0005);
    // So it stays, and where the loop goes round.
    all.transport.set_loop(LoopRange{.start = 0, .end = next + 7 * ticks_per_quarter_note / 3});
    for (int n = 0; n < 20'000; ++n) {
        all.run();
        if (const auto& loop = all.block->loop(); loop && all.block->contains(loop->end)) {
            (void)all.transport.end_before(*all.block, loop->end);
            const auto before = all.block->sample_offset(loop->end);
            all.transport.go_round();
            (void)all.transport.process_rest(frames - before);
            all.transport.set_loop(std::nullopt);
            break;
        }
    }
    const double apart = std::remainder(
        all.beat.ticks - static_cast<double>(all.transport.state().tick), quarter);
    all.run_for(3.0);
    const double later = std::remainder(
        all.beat.ticks - static_cast<double>(all.transport.state().tick), quarter);
    CHECK(std::abs(later - apart) / quarter * 0.5 < 0.001);
}

TEST_CASE("A tempo goes to the others, and comes from them", "[engine][SYNC-22]")
{
    Together all(true);
    all.run();
    CHECK_FALSE(all.transport.gives_tempo());
    all.transport.set_tempo(Tempo::from_bpm(97.0));
    all.run();
    REQUIRE(all.transport.gives_tempo());
    CHECK(all.transport.gives_tempo()->bpm() == 97.0);
    all.bpm = 97.0; // as they have taken it
    all.run();
    CHECK_FALSE(all.transport.gives_tempo());
    CHECK_FALSE(all.transport.took_tempo());

    all.bpm = 131.5;
    all.run();
    REQUIRE(all.transport.took_tempo());
    CHECK(all.transport.took_tempo()->bpm() == 131.5);
    CHECK(all.transport.state().tempo.bpm() == 131.5);
    CHECK_FALSE(all.transport.gives_tempo());
    all.run();
    CHECK_FALSE(all.transport.took_tempo());
    // It is the Project's now, also without them.
    all.transport.share(nullptr);
    (void)all.transport.process(frames);
    CHECK(all.transport.state().tempo.bpm() == 131.5);
}

TEST_CASE("A tempo from the others is held against the song's until it is released",
          "[engine][SYNC-22][TMP-11]")
{
    const TempoMap song({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                     {.tick = 8 * ticks_per_quarter_note, .tempo = Tempo::from_bpm(90.0)}},
                    {{.tick = 0, .signature = {}}});
    Together all(true);
    all.transport.set_song(&song);
    all.run();
    CHECK_FALSE(all.transport.took_tempo());
    all.bpm = 150.0;
    all.run();
    CHECK_FALSE(all.transport.took_tempo()); // it is not the Project's
    CHECK(all.transport.state().tempo_held);
    CHECK(all.transport.state().tempo.bpm() == 150.0);
    all.run();
    CHECK_FALSE(all.transport.gives_tempo());
    all.transport.release_tempo();
    all.run();
    REQUIRE(all.transport.gives_tempo());
    CHECK(all.transport.gives_tempo()->bpm() == 120.0);
}

TEST_CASE("The others start and stop it", "[engine][SYNC-21]")
{
    Together all;
    all.beat.ticks = 5.0 * quarter;
    all.beat.plays = 4.9 * quarter;
    all.run();
    CHECK_FALSE(all.block->playing());
    CHECK(all.transport.runs());
    all.run_for(1.51); // three beats
    CHECK(all.block->playing());
    all.beat.stops = true;
    all.run();
    CHECK_FALSE(all.block->playing());
    CHECK_FALSE(all.transport.runs());
    // Without the network it plays on, and what waits begins.
    all.beat.plays = all.beat.ticks;
    all.run();
    REQUIRE_FALSE(all.block->playing());
    all.transport.share(nullptr);
    CHECK(all.transport.process(frames).playing());
}
