// SPDX-License-Identifier: AGPL-3.0-or-later

// What a groove is, and taking one from notes (GRV-1 to GRV-3).

#include <evenflow/engine/groove.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <set>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;

namespace {

constexpr Tick sixteenth = ticks_per_quarter_note / 4;
constexpr Tick bar = 16 * sixteenth;

} // namespace

TEST_CASE("A groove taken from a clip and put on the straight one gives the first back",
          "[engine][GRV-1][GRV-2][GRV-3][acceptance]")
{
    std::mt19937 random(7);
    for (const int bars : {1, 2, 3, 4}) {
        std::vector<MidiNote> played;
        for (Tick n = 0; n < 16 * bars; ++n) {
            const auto off = static_cast<Tick>(random() % (sixteenth - 2)) - sixteenth / 2 + 1;
            played.push_back({.pitch = 60,
                              .start = std::max<Tick>(n * sixteenth + off, 0),
                              .length = 10,
                              .velocity = static_cast<std::uint8_t>(40 + random() % 80)});
        }
        const Groove groove = groove_of(played, sixteenth, bar, bars * bar, "Mine");
        CHECK(groove.valid());
        CHECK(groove.steps.size() == static_cast<std::size_t>(16 * bars));
        for (std::size_t n = 0; n < played.size(); ++n) {
            const Tick straight = static_cast<Tick>(n) * sixteenth;
            const GrooveMove move = groove_move(groove, {}, straight, 0.0);
            CHECK(std::abs(static_cast<double>(straight) + move.ticks
                           - static_cast<double>(played[n].start))
                  <= 1.0);
        }
    }
    CHECK_THROWS_AS(groove_of(std::vector<MidiNote>{}, 7, bar, bar, ""), std::invalid_argument);
    CHECK(groove_of(std::vector<MidiNote>{}, sixteenth, bar, 9 * bar, "").steps.size() == 64);
}

TEST_CASE("A groove goes round, and its amounts scale what it does", "[engine][GRV-1][GRV-3]")
{
    const Groove groove{.id = {},
                        .name = "Two",
                        .step = sixteenth,
                        .steps = {{.move = -100, .velocity = 10}, {.move = 400, .velocity = -20}}};
    const auto move = [&](Tick tick, const GrooveUse& use, double drawn = 0.0) {
        return groove_move(groove, use, tick, drawn);
    };
    CHECK(move(0, {}).ticks == -100.0);
    CHECK(move(sixteenth, {}).ticks == 400.0);
    CHECK(move(5 * sixteenth + 30, {}).ticks == 400.0);
    CHECK(move(-sixteenth, {}).ticks == 400.0);
    CHECK(move(sixteenth, {.timing = -100}).ticks == -400.0);
    CHECK(move(sixteenth, {.timing = 200, .velocity = 50}).ticks == 800.0);
    CHECK(move(sixteenth, {.velocity = 50}).velocity == -10);
    // Quantized first: what is left of its own way goes along.
    CHECK(move(sixteenth + 200, {.quantize = 100}).ticks == 200.0);
    CHECK(move(sixteenth + 200, {.quantize = 50}).ticks == 300.0);
    CHECK(move(0, {.timing = 0, .random = 100}, -1.0).ticks == -sixteenth / 4.0);
    CHECK_FALSE(GrooveUse{.timing = 201}.valid());
    CHECK_FALSE(GrooveUse{.random = -1}.valid());
}

TEST_CASE("Evenflow comes with swings at 1/8 and 1/16", "[engine][GRV-2]")
{
    std::set<std::string> names;
    for (const Groove& groove : factory_grooves()) {
        CHECK(groove.valid());
        CHECK(groove.steps.front().move == 0);
        CHECK(groove.steps.back().move > 0);
        names.insert(groove.name);
    }
    CHECK(names.size() == 10);
}
