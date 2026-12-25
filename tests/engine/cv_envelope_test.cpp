// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_envelope.hpp>
#include <evenflow/engine/envelope.hpp>
#include <evenflow/engine/lfo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::array<std::size_t, 1> blocks{256};

// 10 ms up, 20 ms down to 60 %, 30 ms to 0: 480, 960 and 1440 frames.
constexpr Envelope plain{.attack_s = 0.01,
                         .decay_s = 0.02,
                         .release_s = 0.03,
                         .sustain = 0.6,
                         .decay_curve = 0.0,
                         .release_curve = 0.0};

std::unique_ptr<CvGraph> graph_of(const Envelope& envelope, std::vector<std::int64_t> starts,
                                  std::int64_t length, double velocity = 10.0)
{
    Built built;
    std::vector<double> settings = CvEnvelope::settings_of(envelope);
    settings[CvEnvelope::velocity] = velocity;
    built.add<CvEnvelope>(std::move(settings), cv_unipolar);
    built.add<Gates>({}, std::move(starts), length);
    built.join(1, 0);
    built.patch.cables.back().input = CvEnvelope::gate;
    return built.graph(256);
}

std::vector<double> played(const Envelope& envelope, std::vector<std::int64_t> starts,
                           std::int64_t length, std::size_t frames, double velocity = 10.0)
{
    return heard(*graph_of(envelope, std::move(starts), length, velocity), 0, frames, blocks);
}

double largest_step(const std::vector<double>& all)
{
    double most = 0.0;
    for (std::size_t n = 1; n < all.size(); ++n) {
        most = std::max(most, std::abs(all[n] - all[n - 1]));
    }
    return most;
}

} // namespace

TEST_CASE("An envelope goes through its stages from the frame of the gate",
          "[engine][cv][ENV-1][ENV-2][TOOL-47]")
{
    Envelope envelope = plain;
    envelope.mode = EnvelopeMode::dahdsr;
    envelope.delay_s = 0.001; // 48 frames
    envelope.hold_s = 0.002;  // 96
    const std::vector<double> out = played(envelope, {101}, 3000, 6000);
    const auto at = [&](std::size_t frame, double volts) {
        INFO("frame " << frame);
        CHECK_THAT(out[frame], WithinAbs(volts, 1e-6));
    };
    at(101, 0.0);
    at(149, 0.0);
    at(149 + 1, 10.0 / 480.0);
    at(149 + 240, 5.0);
    at(149 + 480, 10.0);
    at(149 + 576, 10.0);
    at(149 + 576 + 480, 8.0);
    at(149 + 576 + 960, 6.0);
    at(3100, 6.0);
    at(3101, 6.0);
    at(3101 + 720, 3.0);
    at(3101 + 1440, 0.0);
    at(5999, 0.0);
}

TEST_CASE("The stages of an envelope bend", "[engine][cv][ENV-3]")
{
    Envelope envelope = plain;
    envelope.attack_curve = -0.7;
    envelope.decay_curve = 0.5;
    envelope.release_curve = 1.0;
    const std::vector<double> out = played(envelope, {0}, 2000, 4000);
    for (std::size_t n = 0; n < 480; ++n) {
        INFO(n);
        REQUIRE_THAT(out[n], WithinAbs(10.0 * bent(static_cast<double>(n) / 480.0, -0.7), 0.03));
    }
    for (std::size_t n = 0; n < 960; ++n) {
        REQUIRE_THAT(out[480 + n],
                     WithinAbs(10.0 - 4.0 * bent(static_cast<double>(n) / 960.0, 0.5), 0.03));
    }
    for (std::size_t n = 0; n < 1440; ++n) {
        REQUIRE_THAT(out[2000 + n],
                     WithinAbs(6.0 * (1.0 - bent(static_cast<double>(n) / 1440.0, 1.0)), 0.03));
    }
}

TEST_CASE("Each mode of an envelope has its stages", "[engine][cv][TOOL-67]")
{
    // Up in 480 frames, down to 6 V in 960 and to 0 in 1440.
    Envelope envelope = plain;
    SECTION("AD goes up and down to 0, however long it is held")
    {
        envelope.mode = EnvelopeMode::ad;
        const std::vector<double> out = played(envelope, {0}, GENERATE(100, 3900), 4000);
        CHECK_THAT(out[480], WithinAbs(10.0, 1e-6));
        CHECK_THAT(out[480 + 480], WithinAbs(5.0, 1e-6));
        CHECK_THAT(out[1440], WithinAbs(0.0, 1e-6));
        CHECK(out[3000] == 0.0);
    }
    SECTION("AR goes down from the top, or as soon as it is let go")
    {
        envelope.mode = EnvelopeMode::ar;
        const std::vector<double> out = played(envelope, {0}, 3900, 4000);
        CHECK_THAT(out[480], WithinAbs(10.0, 1e-6));
        CHECK_THAT(out[480 + 720], WithinAbs(5.0, 1e-6));
        CHECK_THAT(out[1920], WithinAbs(0.0, 1e-6));
        const std::vector<double> sooner = played(envelope, {0}, 240, 4000);
        CHECK_THAT(sooner[240], WithinAbs(5.0, 1e-6));
        CHECK_THAT(sooner[240 + 720], WithinAbs(2.5, 1e-6));
    }
    SECTION("ASR stays at the top")
    {
        envelope.mode = EnvelopeMode::asr;
        const std::vector<double> out = played(envelope, {0}, 2000, 4000);
        CHECK_THAT(out[480], WithinAbs(10.0, 1e-6));
        CHECK_THAT(out[2000], WithinAbs(10.0, 1e-6));
        CHECK_THAT(out[2000 + 720], WithinAbs(5.0, 1e-6));
        CHECK_THAT(out[3500], WithinAbs(0.0, 1e-6));
    }
    SECTION("only DAHDSR has a delay and a hold")
    {
        envelope.delay_s = envelope.hold_s = 0.005; // 240 frames
        CHECK_THAT(played(envelope, {0}, 3000, 481).back(), WithinAbs(10.0, 1e-6));
        envelope.mode = EnvelopeMode::dahdsr;
        const std::vector<double> out = played(envelope, {0}, 3000, 4000);
        CHECK(out[240] == 0.0);
        CHECK_THAT(out[720], WithinAbs(10.0, 1e-6));
        CHECK_THAT(out[960], WithinAbs(10.0, 1e-6));
        CHECK_THAT(out[1920], WithinAbs(6.0, 1e-6));
    }
}

TEST_CASE("With Loop an envelope starts again instead of waiting while it is held",
          "[engine][cv][ENV-4][TOOL-67]")
{
    Envelope envelope = plain;
    envelope.loop = true;
    const std::vector<double> held = played(envelope, {0}, 3000, 5000);
    CHECK_THAT(held[1440 + 480], WithinAbs(10.0, 1e-6));
    CHECK_THAT(held[2880], WithinAbs(6.0, 1e-6));
    CHECK_THAT(held[4900], WithinAbs(0.0, 1e-6));
    // Up and down again: 480 + 960 or 480 + 1440 frames a cycle.
    envelope.mode = EnvelopeMode::ad;
    const std::vector<double> ad = played(envelope, {0}, 6000, 6000);
    CHECK_THAT(ad[1440], WithinAbs(0.0, 1e-6));
    CHECK_THAT(ad[1440 + 480], WithinAbs(10.0, 1e-6));
    envelope.mode = GENERATE(EnvelopeMode::ar, EnvelopeMode::asr);
    const std::vector<double> ar = played(envelope, {0}, 6000, 6000);
    CHECK_THAT(ar[1920], WithinAbs(0.0, 1e-6));
    CHECK_THAT(ar[1920 + 480], WithinAbs(10.0, 1e-6));
}

TEST_CASE("An envelope says while it rises, while it falls, and when it is over",
          "[engine][cv][TOOL-66]")
{
    const auto gates = [](const Envelope& envelope, std::int64_t length, std::size_t output) {
        return heard(*graph_of(envelope, {0}, length), 0, 8192, blocks, 0, {}, output);
    };
    const std::vector<double> rise = gates(plain, 3000, SlopeOutput::rise);
    CHECK(rise[0] == cv_gate_volts);
    CHECK(rise[479] == cv_gate_volts);
    CHECK(rise[480] == 0.0);
    const std::vector<double> fall = gates(plain, 3000, SlopeOutput::fall);
    CHECK(fall[479] == 0.0);
    CHECK(fall[480] == cv_gate_volts);
    CHECK(fall[1439] == cv_gate_volts);
    CHECK(fall[1440] == 0.0); // its sustain
    CHECK(fall[3000] == cv_gate_volts);
    CHECK(fall[4440] == 0.0);
    // 5 ms, once, at the end of the release.
    const std::vector<double> end = gates(plain, 3000, SlopeOutput::end);
    CHECK(ups(end) == std::vector<std::size_t>{4440});
    CHECK(end[4440 + 239] == cv_gate_volts);
    CHECK(end[4440 + 240] == 0.0);

    Envelope envelope = plain;
    envelope.loop = true;
    CHECK(ups(gates(envelope, 5000, SlopeOutput::end))
          == std::vector<std::size_t>{1440, 2880, 4320, 5000 + 1440});
}

TEST_CASE("An envelope started again goes on from where it is, or from 0",
          "[engine][cv][ENV-5][TOOL-3]")
{
    // Struck again while it is held.
    Envelope envelope = plain;
    const std::vector<double> on = played(envelope, {0, 1440 + 100}, 3000, 3000);
    CHECK(largest_step(on) < 0.03);
    CHECK_THAT(on[1540], WithinAbs(6.0, 1e-6));
    CHECK_THAT(on[1540 + 240], WithinAbs(8.0, 1e-6));

    envelope.from_zero = true;
    const std::vector<double> anew = played(envelope, {0, 1440 + 100}, 3000, 3000);
    CHECK_THAT(anew[1539], WithinAbs(6.0, 1e-6));
    CHECK_THAT(anew[1540], WithinAbs(0.0, 1e-6));
    CHECK_THAT(anew[1540 + 240], WithinAbs(5.0, 1e-6));
}

TEST_CASE("Velocity scales the peak of an envelope as much as it is let", "[engine][cv][ENV-6]")
{
    Envelope envelope = plain;
    CHECK_THAT(played(envelope, {0}, 3000, 481, 2.0).back(), WithinAbs(10.0, 1e-6));
    envelope.velocity = 1.0;
    CHECK_THAT(played(envelope, {0}, 3000, 481, 2.0).back(), WithinAbs(2.0, 1e-6));
    envelope.velocity = 0.5;
    CHECK_THAT(played(envelope, {0}, 3000, 481, 2.0).back(), WithinAbs(6.0, 1e-6));
}

TEST_CASE("With Legato, a gate struck again does not start an envelope again",
          "[engine][cv][ENV-7]")
{
    Envelope envelope = plain;
    envelope.legato = true;
    CHECK(played(envelope, {0, 700}, 3000, 5000) == played(envelope, {0}, 3700, 5000));
    // Let go in between, it does.
    const std::vector<double> twice = played(envelope, {0, 700}, 600, 1300);
    CHECK_THAT(twice[700 + 480], WithinAbs(10.0, 1e-6));
}

TEST_CASE("An envelope without times is a gate", "[engine][cv][ENV-2]")
{
    Envelope envelope = plain;
    envelope.attack_s = envelope.decay_s = envelope.release_s = 0.0;
    const std::vector<double> out = played(envelope, {33}, 100, 300);
    for (std::size_t n = 0; n < out.size(); ++n) {
        INFO(n);
        REQUIRE_THAT(out[n], WithinAbs(n >= 33 && n < 133 ? 6.0 : 0.0, 1e-9));
    }
    // One that loops through nothing waits, instead of going round for ever.
    envelope.loop = true;
    CHECK_THAT(played(envelope, {33}, 100, 100).back(), WithinAbs(6.0, 1e-9));
}

TEST_CASE("An LFO starts an envelope", "[engine][cv][TOOL-47]")
{
    Built built;
    built.add<CvEnvelope>(CvEnvelope::settings_of(plain), cv_unipolar);
    // Over 2 V 1001 frames after each start.
    built.add<Saw>({}, 5000, 2.0 / 1000.0);
    built.join(1, 0);
    built.patch.cables.back().input = CvEnvelope::gate;
    const auto graph = built.graph(256);
    const std::vector<double> out = heard(*graph, 0, 8000, blocks);
    CHECK(out[1000] == 0.0);
    CHECK_THAT(out[1001 + 480], WithinAbs(10.0, 0.05));
    CHECK_THAT(out[6001 + 480], WithinAbs(10.0, 0.05));
}

TEST_CASE("An envelope is the same in blocks of any size, and goes on through an edit",
          "[engine][cv][TOOL-39][RT-2]")
{
    const std::vector<std::int64_t> starts{7, 900, 2503, 2600, 5000};
    const std::vector<double> whole = played(plain, starts, 800, 8000);
    constexpr std::array<std::size_t, 4> other{17, 1, 200, 64};
    CHECK(heard(*graph_of(plain, starts, 800), 0, 8000, other) == whole);

    const auto graph = graph_of(plain, {7}, 800);
    (void)heard(*graph, 0, 300, blocks);
    const auto next = graph_of(plain, {}, 800);
    next->take_over_from(*graph);
    // Its gate is gone, so it is let go from there.
    const std::vector<double> after = heard(*next, 0, 2000, blocks);
    CHECK_THAT(after.front(), WithinAbs(10.0 * 293.0 / 480.0, 0.03));
    CHECK(largest_step(after) < 0.03);
    CHECK(after.back() == 0.0);
}
