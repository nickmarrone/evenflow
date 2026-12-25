// SPDX-License-Identifier: AGPL-3.0-or-later

// What the Scope's picture has in it (TOOL-63, TOOL-64), from parts such as the engine sends.

#include <evenflow/app/scope_model.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

using evenflow::app::ScopeModel;
using evenflow::app::ScopeSeconds;
using evenflow::app::ScopeTicks;
using evenflow::app::ScopeTrigger;
using evenflow::engine::ScopePart;
using evenflow::engine::ticks_per_quarter_note;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double rate = 48'000.0;
using Signal = std::function<double(std::uint64_t frame)>;

// Hands it the frames of the signal from where it was to there, in parts.
struct Feed {
    ScopeModel& scope;
    Signal signal;
    std::uint64_t now = 0;
    std::uint32_t number = 1;
    double ticks_per_frame = 0.0;
    std::uint32_t frames = 441;

    void to(std::uint64_t end)
    {
        while (now < end) {
            ScopePart part;
            part.frame = now;
            part.frames = static_cast<std::uint32_t>(std::min<std::uint64_t>(frames, end - now));
            part.number = number;
            part.tick = static_cast<double>(now) * ticks_per_frame;
            part.ticks_per_frame = ticks_per_frame;
            part.playing = ticks_per_frame > 0.0;
            for (std::uint32_t n = 0; n < part.frames; ++n) {
                part.volts[0].push_back(static_cast<float>(signal(now + n)));
            }
            scope.take(part);
            now += part.frames;
        }
    }
};

double square(std::uint64_t frame)
{
    return frame % 1'000 < 500 ? 5.0 : 0.0;
}

} // namespace

TEST_CASE("Every jump is in the Scope's picture, at every width", "[app][cv][TOOL-61][TOOL-63]")
{
    const double seconds = GENERATE(0.005, 0.25, 4.0);
    const std::size_t width = GENERATE(37U, 700U, 1'900U);
    CAPTURE(seconds, width);
    ScopeModel scope(rate);
    scope.set_span(ScopeSeconds{seconds});
    const auto span = static_cast<std::uint64_t>(std::llround(seconds * rate));
    // One sample alone, in the middle of what is shown.
    const std::uint64_t end = 3 * span + 1'234;
    const std::uint64_t spike = end - span / 2;
    Feed feed{.scope = scope, .signal = [spike](std::uint64_t frame) {
                  return frame == spike ? 7.0 : 1.0;
              }};
    feed.to(end);
    const auto columns = scope.columns(0, width);
    REQUIRE(columns.size() == width);
    std::size_t high = 0;
    for (std::size_t n = 0; n < width; ++n) {
        INFO(n);
        REQUIRE(columns[n]);
        CHECK(columns[n]->low == 1.0F);
        if (columns[n]->high == 7.0F) {
            ++high;
            const double at = (static_cast<double>(n) + 0.5) / static_cast<double>(width);
            const double wanted = 1.0 - 0.5;
            CHECK(std::abs(at - wanted)
                  < 1.5 / static_cast<double>(width) + 2.0 / static_cast<double>(span));
        }
    }
    CHECK(high >= 1);
    REQUIRE(scope.extent(0));
    CHECK(scope.extent(0)->high == 7.0F);
    CHECK(scope.extent(0)->low == 1.0F);
    CHECK(scope.columns(1, width) == std::vector<std::optional<ScopeModel::Column>>(width));
    CHECK_FALSE(scope.front());
}

TEST_CASE("A sweep starts where the signal rises, so that the picture stands still",
          "[app][cv][TOOL-64]")
{
    ScopeModel scope(rate);
    scope.set_span(ScopeSeconds{0.05});
    scope.set_trigger(ScopeTrigger{.trace = 0, .volts = 2.5});
    Feed feed{.scope = scope, .signal = square};
    feed.to(10'123);
    const auto before = scope.columns(0, 480);
    CHECK(scope.volts_at(0, 0.0) == 5.0);
    for (std::uint64_t end = 10'500; end < 20'000; end += 777) {
        feed.to(end);
        REQUIRE(scope.columns(0, 480) == before);
    }
    // With nothing to start at it runs freely.
    feed.signal = [](std::uint64_t) { return 1.0; };
    feed.to(40'000);
    CHECK(scope.volts_at(0, 0.5) == 1.0);
}

TEST_CASE("Over bars the picture goes with the song, and the new is drawn over the old",
          "[app][cv][TOOL-63]")
{
    ScopeModel scope(rate);
    scope.set_span(ScopeTicks{4 * ticks_per_quarter_note});
    // A bar takes 96 000 frames; the signal says which bar it is.
    Feed feed{.scope = scope,
              .signal = [](std::uint64_t frame) { return static_cast<double>(frame / 96'000); },
              .ticks_per_frame = static_cast<double>(ticks_per_quarter_note) / 24'000.0};
    feed.to(2 * 96'000 + 24'000);
    REQUIRE(scope.front());
    CHECK_THAT(*scope.front(), WithinAbs(0.25, 0.001));
    CHECK(scope.volts_at(0, 0.1) == 2.0);
    CHECK(scope.volts_at(0, 0.5) == 1.0);
    CHECK_THAT(scope.seconds_at(1.0), WithinAbs(2.0, 1e-9));
    const auto columns = scope.columns(0, 100);
    CHECK(columns[10] == ScopeModel::Column{2.0F, 2.0F});
    CHECK(columns[60] == ScopeModel::Column{1.0F, 1.0F});
}

TEST_CASE("Hold stops the picture, which is then read", "[app][cv][TOOL-64]")
{
    ScopeModel scope(rate);
    scope.set_span(ScopeSeconds{0.1});
    Feed feed{.scope = scope,
              .signal = [](std::uint64_t frame) { return static_cast<double>(frame) / 4'800.0; }};
    feed.to(9'600);
    scope.hold(true);
    const auto held = scope.columns(0, 200);
    feed.to(30'000);
    CHECK(scope.columns(0, 200) == held);
    REQUIRE(scope.volts_at(0, 0.25));
    CHECK_THAT(*scope.volts_at(0, 0.25), WithinAbs(1.25, 0.001));
    CHECK_THAT(*scope.volts_at(0, 0.75) - *scope.volts_at(0, 0.25), WithinAbs(0.5, 0.001));
    CHECK_THAT(scope.seconds_at(0.75) - scope.seconds_at(0.25), WithinAbs(0.05, 1e-9));
    scope.hold(false);
    feed.to(60'000);
    CHECK(scope.volts_at(0, 0.5) > 10.0);
}

TEST_CASE("What the engine left out is a gap, and other signals begin anew",
          "[app][cv][TOOL-61][TOOL-65]")
{
    ScopeModel scope(rate);
    scope.set_span(ScopeSeconds{0.1});
    Feed feed{.scope = scope, .signal = [](std::uint64_t) { return 3.0; }};
    feed.to(4'000);
    feed.now += 960; // which it did not get
    feed.to(6'960);
    const auto columns = scope.columns(0, 480); // 10 frames each, the last one ends at 6960
    const auto at = [](std::uint64_t frame) {
        return static_cast<std::size_t>((frame - (6'960 - 4'800)) / 10);
    };
    CHECK(columns[at(3'980)]);
    CHECK_FALSE(columns[at(4'100)]);
    CHECK_FALSE(columns[at(4'900)]);
    CHECK(columns[at(5'000)]);

    feed.number = 2;
    feed.to(7'920);
    const auto anew = scope.columns(0, 480);
    CHECK_FALSE(anew[100]);
    CHECK(anew[470]);
}
