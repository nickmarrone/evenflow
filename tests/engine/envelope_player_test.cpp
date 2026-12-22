// SPDX-License-Identifier: AGPL-3.0-or-later

// The envelope as it runs: its stages, curves and modes, started again and let go.

#include <evenflow/engine/envelope_player.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;

namespace {

// A frame is a millisecond, so that times in milliseconds are frames.
constexpr double frame_seconds = 0.001;

// The next `frames` frames.
std::vector<double> run(EnvelopePlayer& player, std::size_t frames)
{
    player.start_block({.seconds_per_frame = frame_seconds});
    std::vector<double> all(frames);
    std::ranges::generate(all, [&] { return player.next(); });
    return all;
}

// Straight stages of whole milliseconds, which the reference values follow.
Envelope straight()
{
    Envelope envelope;
    envelope.delay_s = 0.010;
    envelope.attack_s = 0.020;
    envelope.hold_s = 0.010;
    envelope.decay_s = 0.040;
    envelope.sustain = 0.5;
    envelope.release_s = 0.050;
    envelope.attack_curve = 0.0;
    envelope.decay_curve = 0.0;
    envelope.release_curve = 0.0;
    return envelope;
}

} // namespace

TEST_CASE("An envelope waits, rises, holds, falls and sustains", "[engine][ENV-1][ENV-2]")
{
    EnvelopePlayer player(straight());
    CHECK(run(player, 5) == std::vector<double>(5, 0.0)); // not started
    player.start();
    const std::vector<double> out = run(player, 200);
    // Delay: 10 ms at 0.
    CHECK(out[0] == 0.0);
    CHECK(out[9] == 0.0);
    // Attack: from 0 to 1 in 20 ms.
    CHECK(out[10] == Approx(0.0).margin(1e-9));
    CHECK(out[15] == Approx(0.25));
    CHECK(out[20] == Approx(0.5));
    CHECK(out[29] == Approx(0.95));
    // Hold: 10 ms at 1.
    CHECK(out[30] == Approx(1.0));
    CHECK(out[39] == Approx(1.0));
    // Decay: from 1 to the sustain level, 0.5, in 40 ms.
    CHECK(out[40] == Approx(1.0));
    CHECK(out[60] == Approx(0.75));
    // Sustain: there while it is held.
    CHECK(out[81] == Approx(0.5));
    CHECK(out[199] == Approx(0.5));
    CHECK(player.stage() == EnvelopePlayer::Stage::sustain);

    // Release: from there to 0 in 50 ms, and then it waits again.
    player.let_go();
    const std::vector<double> after = run(player, 60);
    CHECK(after[0] == Approx(0.5));
    CHECK(after[25] == Approx(0.25));
    CHECK(after[55] == 0.0);
    CHECK(player.stage() == EnvelopePlayer::Stage::idle);
}

TEST_CASE("A new envelope has the default stages", "[engine][ENV-2][ENV-3]")
{
    const Envelope envelope;
    CHECK(envelope.delay_s == 0.0);
    CHECK(envelope.attack_s == 0.005);
    CHECK(envelope.hold_s == 0.0);
    CHECK(envelope.decay_s == 0.3);
    CHECK(envelope.sustain == 0.7);
    CHECK(envelope.release_s == 0.2);
    CHECK(envelope.attack_curve == 0.0);
    CHECK(envelope.decay_curve == 0.5);
    CHECK(envelope.release_curve == 0.5);
    CHECK(envelope.mode == EnvelopeMode::held);
    CHECK(envelope.velocity == 0.0);

    SECTION("Each time goes up to 60 s")
    {
        Envelope longest = envelope;
        longest.release_s = 60.0;
        CHECK_NOTHROW(check_settings(longest));
        longest.release_s = 60.5;
        CHECK_THROWS_AS(check_settings(longest), std::invalid_argument);
    }
}

TEST_CASE("An envelope's curves bend its attack, decay and release",
          "[engine][ENV-3][MOD-4]")
{
    // Halfway through a stage, a curve of c has it 0.5 + 0.4 c of its way.
    const double curve = GENERATE(-1.0, -0.5, 0.5, 1.0);
    const double way = 0.5 + 0.4 * curve;
    Envelope envelope = straight();
    envelope.delay_s = 0.0;
    envelope.hold_s = 0.0;
    envelope.attack_curve = curve;
    envelope.decay_curve = curve;
    envelope.release_curve = curve;
    EnvelopePlayer player(envelope);
    player.start();
    const std::vector<double> out = run(player, 100);
    CHECK(out[10] == Approx(way));               // halfway up from 0 to 1
    CHECK(out[40] == Approx(1.0 - 0.5 * way));   // halfway down from 1 to 0.5
    player.let_go();
    const std::vector<double> after = run(player, 30);
    CHECK(after[25] == Approx(0.5 * (1.0 - way))); // halfway down from 0.5 to 0

    SECTION("The default curves fall fast and then slowly")
    {
        EnvelopePlayer by_default{Envelope{}};
        by_default.start();
        const std::vector<double> fall = run(by_default, 5 + 150 + 1);
        // Halfway through the 300 ms decay, 70 % of the way from 1 to 0.7.
        CHECK(fall[5 + 150] == Approx(1.0 - 0.3 * 0.7));
    }
}

TEST_CASE("An envelope in Once plays through, however long it is held", "[engine][ENV-4]")
{
    Envelope envelope = straight();
    envelope.mode = EnvelopeMode::once;
    EnvelopePlayer player(envelope);
    player.start();
    // Let go at once: it plays every stage all the same.
    player.let_go();
    std::vector<double> out = run(player, 20);
    player.let_go();
    const std::vector<double> rest = run(player, 200);
    out.insert(out.end(), rest.begin(), rest.end());
    CHECK(out[30] == Approx(1.0));
    CHECK(out[60] == Approx(0.75));
    // No sustain: the release starts from the sustain level as the decay ends.
    CHECK(out[80] == Approx(0.5));
    CHECK(out[105] == Approx(0.25));
    CHECK(out[130] == 0.0);
    CHECK(player.stage() == EnvelopePlayer::Stage::idle);

    SECTION("Held for longer, it is the same")
    {
        EnvelopePlayer held(envelope);
        held.start();
        CHECK(run(held, 220) == out);
    }
}

TEST_CASE("An envelope in Loop goes round while it is held, then releases", "[engine][ENV-4]")
{
    Envelope envelope = straight();
    envelope.mode = EnvelopeMode::loop;
    EnvelopePlayer player(envelope);
    player.start();
    const std::vector<double> out = run(player, 150);
    // The delay once; then attack, hold and decay, 70 ms a round, the attack
    // rising from the sustain level where the decay left it.
    CHECK(out[80] == Approx(0.5));
    CHECK(out[90] == Approx(0.75));
    CHECK(out[100] == Approx(1.0));
    CHECK(out[130] == Approx(0.75));
    CHECK(out[149] == Approx(0.5125));
    player.let_go();
    const std::vector<double> after = run(player, 60);
    CHECK(after[0] == Approx(out[149]));
    CHECK(after[59] == 0.0);
}

TEST_CASE("An envelope started again goes on from where it is", "[engine][ENV-5]")
{
    Envelope envelope = straight();
    envelope.delay_s = 0.0;
    EnvelopePlayer player(envelope);
    player.start();
    std::vector<double> out = run(player, 50); // in the decay
    const double before = out.back();
    player.start();
    const std::vector<double> again = run(player, 30);
    // No jump: from where it was up to the peak in the attack's time.
    CHECK(again[0] == Approx(before));
    CHECK(again[10] == Approx(before + 0.5 * (1.0 - before)));
    CHECK(again[20] == Approx(1.0));
    out.insert(out.end(), again.begin(), again.end());
    for (std::size_t n = 1; n < out.size(); ++n) {
        CHECK(std::abs(out[n] - out[n - 1]) <= 0.05 + 1e-9);
    }

    SECTION("In its release too")
    {
        player.let_go();
        const double released = run(player, 10).back();
        player.start();
        CHECK(run(player, 1)[0] == Approx(released));
    }

    SECTION("From zero, it starts from 0")
    {
        Envelope from_zero = envelope;
        from_zero.from_zero = true;
        player.change(from_zero);
        player.start();
        CHECK(run(player, 11)[10] == Approx(0.5));
    }
}

TEST_CASE("A note's velocity scales an envelope's peak", "[engine][ENV-6]")
{
    Envelope envelope = straight();
    envelope.delay_s = 0.0;
    envelope.hold_s = 0.0;
    const double amount = GENERATE(0.0, 0.5, 1.0);
    envelope.velocity = amount;
    const double velocity = GENERATE(1.0 / 127.0, 64.0 / 127.0, 1.0);
    EnvelopePlayer player(envelope);
    player.start(velocity);
    const std::vector<double> out = run(player, 100);
    const double peak = 1.0 - amount * (1.0 - velocity);
    CHECK(out[20] == Approx(peak));
    CHECK(out[99] == Approx(0.5 * peak));
    if (amount == 1.0 && velocity < 0.1) {
        CHECK(out[20] < 0.01); // nearly nothing
    }
}

TEST_CASE("An envelope takes changed times from the next frame", "[engine][ENV-2][MOD-19]")
{
    Envelope envelope = straight();
    envelope.delay_s = 0.0;
    EnvelopePlayer player(envelope);
    player.start();
    CHECK(run(player, 10)[9] == Approx(0.45));
    // An attack that has already run longer than it now lasts is over.
    Envelope shorter = envelope;
    shorter.attack_s = 0.005;
    player.change(shorter);
    const std::vector<double> out = run(player, 2);
    CHECK(out[0] == Approx(1.0));
    CHECK(player.stage() == EnvelopePlayer::Stage::hold);

    SECTION("Across an edit it goes on where it was")
    {
        EnvelopePlayer next(shorter);
        next.take_over_from(player);
        CHECK(run(next, 1)[0] == Approx(1.0));
        CHECK(next.stage() == EnvelopePlayer::Stage::hold);
    }
}

TEST_CASE("An envelope gives the same outputs one by one and many at a time",
          "[engine][ENV-1][ENV-3][ENV-4]")
{
    Envelope envelope = straight();
    envelope.attack_curve = 0.5;
    envelope.decay_curve = -0.7;
    envelope.release_curve = 0.3;
    envelope.mode = GENERATE(EnvelopeMode::held, EnvelopeMode::once, EnvelopeMode::loop);
    SECTION("every stage") {}
    SECTION("no delay, no hold") { envelope.delay_s = envelope.hold_s = 0.0; }
    SECTION("no time at all") { envelope.delay_s = envelope.attack_s = envelope.hold_s = envelope.decay_s = 0.0; }
    EnvelopePlayer one(envelope);
    EnvelopePlayer many(envelope);
    bool same = true;
    const auto play = [&](std::size_t frames) {
        const ModulationTime time{.seconds_per_frame = frame_seconds / 1.7};
        one.start_block(time);
        many.start_block(time);
        std::vector<double> outputs(frames);
        many.run(outputs);
        for (const double output : outputs) {
            same = same && output == one.next();
        }
        same = same && one.stage() == many.stage();
    };
    play(5);
    one.start(0.6), many.start(0.6);
    for (const std::size_t frames : {1U, 13U, 40U, 64U, 100U, 7U}) {
        play(frames);
    }
    one.let_go(), many.let_go();
    for (const std::size_t frames : {3U, 64U, 100U}) {
        play(frames);
    }
    CHECK(same);
}
