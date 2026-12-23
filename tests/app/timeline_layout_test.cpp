// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/timeline_layout.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::app::timeline_layout;
using Catch::Approx;
using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::TimeSignature;

namespace {

constexpr Tick bar = 4 * evenflow::engine::ticks_per_quarter_note;

std::vector<std::string> labels(const std::vector<Mark>& marks)
{
    std::vector<std::string> found;
    for (const Mark& mark : marks) {
        if (!mark.label.empty()) {
            found.push_back(mark.label);
        }
    }
    return found;
}

} // namespace

TEST_CASE("Zooming keeps what is under the pointer there", "[app][UI-125]")
{
    const Sight before{.first = static_cast<double>(100 * bar), .zoom = 6.0};
    const double factor = GENERATE(0.5, 1.25, 4.0);
    const Sight after = zoomed(before, factor, 300.0);
    CHECK(after.zoom == Approx(6.0 * factor));
    CHECK(after.tick_at(300.0) == Approx(before.tick_at(300.0)));
    // Not before tick 0, nor without end.
    CHECK(zoomed({}, 0.1, 300.0).first == 0.0);
    CHECK(zoomed(before, 1.0e9, 0.0).zoom == most_zoom);
    CHECK(zoomed(before, 1.0e-9, 0.0).zoom == least_zoom);
    CHECK(scrolled(before, -1.0e6).first == 0.0);
}

TEST_CASE("The whole of a range is shown with a little room", "[app][UI-125]")
{
    const Sight sight = showing(4 * bar, 20 * bar, 800.0);
    CHECK(sight.x_of(4 * bar) == Approx(12.0));
    CHECK(sight.x_of(20 * bar) == Approx(788.0));
    CHECK(showing(0, bar, 800.0).first == 0.0);
}

TEST_CASE("Following moves only when the position is out of sight", "[app][UI-125]")
{
    const Sight sight{.first = 0.0, .zoom = 6.0};
    CHECK(following(sight, 10 * bar, 800.0) == sight);
    const Sight moved = following(sight, 40 * bar, 800.0);
    CHECK(moved.x_of(40 * bar) == Approx(80.0));
    CHECK(following(moved, 0, 800.0).first == 0.0);
}

TEST_CASE("The ruler numbers bars and beats as there is room", "[app][UI-124]")
{
    CHECK(labels(bar_marks({.first = 0.0, .zoom = 6.0}, 300.0, {}))
          == std::vector<std::string>{"1", "5", "9", "13"});
    CHECK(labels(bar_marks({.first = 0.0, .zoom = 20.0}, 200.0, {}))
          == std::vector<std::string>{"1", "2", "3"});
    CHECK(bar_marks({.first = 0.0, .zoom = 20.0}, 159.0, {}).size() == 8); // a line on each beat
    CHECK(labels(bar_marks({.first = static_cast<double>(bar), .zoom = 80.0}, 330.0, {}))
          == std::vector<std::string>{"2", "2.2", "2.3", "2.4", "3"});
    CHECK(labels(bar_marks({.first = 0.0, .zoom = 80.0}, 250.0, TimeSignature{3, 4}))
          == std::vector<std::string>{"1", "1.2", "1.3", "2"});
}

TEST_CASE("What is dragged snaps to the finest line of the ruler", "[app][UI-124]")
{
    const Sight far{.first = 0.0, .zoom = 6.0}; // a line on each bar, and a number on every fourth
    CHECK(snapped(bar + bar / 3, far, {}) == bar);
    CHECK(snapped(2 * bar + 2 * bar / 3, far, {}) == 3 * bar);
    CHECK(finest_step({.first = 0.0, .zoom = 1.0}, {}) == 4 * bar);
    CHECK(finest_step({.first = 0.0, .zoom = 48.0}, {}) == bar / 16);
    CHECK(finest_step({.first = 0.0, .zoom = 400.0}, {}) == bar / 64);
    CHECK(snapped(-9 * bar, far, {}) == 0);
    const Sight near{.first = 0.0, .zoom = 20.0}; // on each beat
    CHECK(snapped(bar + bar / 3, near, {}) == bar + bar / 4);
}

TEST_CASE("The ruler can count minutes and seconds", "[app][UI-124]")
{
    const Tempo tempo = Tempo::from_bpm(120.0); // two quarter notes to the second
    CHECK(labels(time_marks({.first = 0.0, .zoom = 30.0}, 200.0, tempo))
          == std::vector<std::string>{"0:00", "0:01", "0:02", "0:03"});
    CHECK(labels(time_marks({.first = static_cast<double>(30 * bar), .zoom = 1.0}, 100.0, tempo))
          == std::vector<std::string>{"1:00", "1:30"});
    CHECK(labels(time_marks({.first = 0.0, .zoom = 150.0}, 130.0, tempo))
          == std::vector<std::string>{"0:00.0", "0:00.2", "0:00.4"});
    CHECK(time_text(31 * bar + bar / 4, tempo) == "1:02.500");
}

TEST_CASE("Rows have heights of their own", "[app][UI-121]")
{
    const Rows rows({48, 100, 60});
    CHECK(rows.y(2) == 152);
    CHECK(rows.content_height() == 214);
    CHECK(rows.at(0) == 0U);
    CHECK(rows.at(49) == 0U);
    CHECK(rows.at(50) == 1U);
    CHECK(rows.at(213) == 2U);
    CHECK_FALSE(rows.at(214));
    CHECK_FALSE(rows.at(-1));
    CHECK_FALSE(Rows().at(0));
}

TEST_CASE("Rows have room under them for their lanes", "[app][UI-121][UI-126]")
{
    const Rows without({48, 100, 60});
    const Rows rows({48, 100, 60}, {0, 90, 0});
    CHECK(rows.y(1) == without.y(1));
    CHECK(rows.height(1) == 100);
    CHECK(rows.y(2) == without.y(2) + 90);
    CHECK(rows.content_height() == without.content_height() + 90);
    CHECK(rows.at(rows.y(2) - 10) == 1U); // the room belongs to the row before
    CHECK(Rows({48, 100, 60}, {0, 0, 0}) == without);
}

TEST_CASE("The ruler counts bars and seconds along a song that changes", "[app][TMP-8][UI-122]")
{
    constexpr evenflow::engine::Tick four_four = 4 * evenflow::engine::ticks_per_quarter_note;
    const evenflow::engine::TimeSignature three{.numerator = 3, .denominator = 4};
    // Bars of 4/4 up to the second beat of the third, then 3/4; from there on twice as fast.
    const evenflow::engine::Tick turn = 2 * four_four + evenflow::engine::ticks_per_quarter_note;
    const evenflow::engine::TempoMap song(
        std::vector<evenflow::engine::TempoChange>{
            {}, {.tick = turn, .tempo = evenflow::engine::Tempo::from_bpm(240)}},
        std::vector<evenflow::engine::SignatureChange>{{}, {.tick = turn, .signature = three}});
    const Sight sight{.first = 0.0, .zoom = 24.0};
    std::vector<std::pair<double, std::string>> numbers;
    for (const Mark& mark : song_marks(sight, 700.0, song)) {
        if (!mark.label.empty() && mark.label.find('.') == std::string::npos) {
            numbers.emplace_back(mark.x, mark.label);
        }
    }
    // A bar of 4/4 has 96 points. The third is too short for its number and that of the next.
    const std::vector<std::pair<double, std::string>> expected{
        {0.0, "1"}, {96.0, "2"}, {216.0, "4"}, {288.0, "5"}, {360.0, "6"},
        {432.0, "7"}, {504.0, "8"}, {576.0, "9"}, {648.0, "10"}};
    std::erase_if(numbers, [](const auto& each) { return each.second == "3"; });
    CHECK(numbers == expected);

    // The seconds are half as close before the change as after it.
    const auto times = time_marks(sight, 700.0, song);
    const auto at = [&](const std::string& label) {
        return std::ranges::find(times, label, &Mark::label)->x;
    };
    CHECK(at("0:02") - at("0:00") == Catch::Approx(96.0));
    CHECK(at("0:08") - at("0:06") == Catch::Approx(192.0));

    CHECK(to_line(turn + 10, four_four, song) == turn);
    CHECK(to_line(turn - 10, four_four, song) == turn);
    CHECK(to_line(turn + 3 * evenflow::engine::ticks_per_quarter_note + 9, three.ticks_per_bar(), song)
          == turn + three.ticks_per_bar());
    CHECK(to_line(four_four + 9, four_four, song) == four_four);
}
