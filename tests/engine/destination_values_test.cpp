// SPDX-License-Identifier: AGPL-3.0-or-later

// One module works out every Destination's value before anything uses it
// (ADR 0010), tested without rendering any audio.

#include <evenflow/engine/destination_values.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;

namespace {

constexpr double frame_seconds = 1.0 / 48000.0;
constexpr std::size_t ramp = 100;
constexpr std::size_t longest = 256;

const ModulationDestination volume = TrackVolumeDestination{TrackId{1}};
const ModulationDestination other_volume = TrackVolumeDestination{TrackId{2}};
// A range that is easy to count in: 1 is a tenth of the travel.
constexpr DestinationRange ten{.min = -5.0, .max = 5.0};

double sine(double rate_hz, std::size_t n)
{
    return std::sin(2.0 * std::numbers::pi * rate_hz * static_cast<double>(n) * frame_seconds);
}

ModulationAmount offset(std::uint64_t id, std::uint64_t source, double strength,
                        const ModulationDestination& destination = volume)
{
    return {.id = AmountId{id},
            .source = ModulatorId{source},
            .destination = destination,
            .strength = strength};
}

ModulationAmount range(std::uint64_t id, std::uint64_t source, double minimum, double maximum)
{
    return {.id = AmountId{id},
            .source = ModulatorId{source},
            .destination = volume,
            .mode = ModulationMode::range,
            .minimum = minimum,
            .maximum = maximum};
}

// One Destination, with the LFOs and Amounts given.
struct One {
    DestinationValues values;
    DestinationValues::Index index = 0;

    One(const DestinationRange& range, double base, const std::vector<Lfo>& lfos,
        const std::vector<ModulationAmount>& amounts)
    {
        for (const Lfo& lfo : lfos) {
            values.add_lfo(lfo);
        }
        index = values.add(volume, range);
        for (const ModulationAmount& amount : amounts) {
            values.connect(amount);
        }
        values.reserve_block(longest);
        values.set_base(index, base);
    }

    // The values of the next `frames` frames, in blocks of up to `longest`.
    std::vector<double> run(std::size_t frames)
    {
        std::vector<double> all;
        while (all.size() < frames) {
            const std::size_t count = std::min(longest, frames - all.size());
            values.run(count, frame_seconds, ramp);
            const DestinationBlock block = values.at(index);
            for (std::size_t n = 0; n < count; ++n) {
                all.push_back(block.at(n));
            }
        }
        return all;
    }
};

Lfo lfo(std::uint64_t id, double rate_hz)
{
    return {.id = ModulatorId{id}, .rate_hz = rate_hz};
}

double largest_step(const std::vector<double>& values)
{
    double largest = 0.0;
    for (std::size_t n = 1; n < values.size(); ++n) {
        largest = std::max(largest, std::abs(values[n] - values[n - 1]));
    }
    return largest;
}

} // namespace

TEST_CASE("A Destination nothing modulates has exactly its Base Value", "[engine][MOD-1]")
{
    // Values that a trip through the travel and back would not leave the same.
    const double base = GENERATE_COPY(0.1, db_to_gain(-6.0), 1.0, 1.7);
    One one(DestinationRange::volume(), base, {lfo(1, 5.0)}, {});
    one.values.run(64, frame_seconds, ramp);
    const DestinationBlock block = one.values.at(one.index);
    CHECK(block.steady);
    CHECK(block.value == base);
    CHECK(one.values.modulated(volume) == std::nullopt);
}

TEST_CASE("A Base Value moves in a straight line over the ramp, in its own units",
          "[engine][MOD-1][MIX-1]")
{
    One one(DestinationRange::volume(), 1.0, {}, {});
    (void)one.run(10);
    one.values.set_base(one.index, 0.0);
    const std::vector<double> moved = one.run(ramp + 20);
    for (std::size_t n = 0; n < moved.size(); ++n) {
        INFO("frame " << n);
        const double left = n < ramp ? static_cast<double>(ramp - n - 1) / ramp : 0.0;
        REQUIRE(moved[n] == Approx(left).margin(1e-12));
    }
    CHECK(moved.back() == 0.0);
}

TEST_CASE("A Destination that is not smoothed takes a new Base Value at once",
          "[engine][MOD-1][CV-5]")
{
    DestinationRange stepped = ten;
    stepped.smoothed = false;
    One one(stepped, 1.0, {}, {});
    (void)one.run(10);
    one.values.set_base(one.index, -2.0);
    const std::vector<double> moved = one.run(10);
    CHECK(std::ranges::all_of(moved, [](double value) { return value == -2.0; }));
}

TEST_CASE("Offsets add to the Base Value as fractions of the range", "[engine][MOD-1][MOD-2]")
{
    One one(ten, 1.0, {lfo(1, 50.0), lfo(2, 170.0)}, {offset(1, 1, 0.2), offset(2, 2, -0.1)});
    const std::vector<double> values = one.run(2000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n] == Approx(1.0 + 2.0 * sine(50.0, n) - sine(170.0, n)).margin(1e-9));
    }
    REQUIRE(one.values.modulated(volume).has_value());
    CHECK(*one.values.modulated(volume) == values.back());
}

TEST_CASE("A volume's Offsets add on the fader's travel", "[engine][MOD-2][MIX-8]")
{
    One one(DestinationRange::volume(), db_to_gain(-6.0), {lfo(1, 50.0)}, {offset(1, 1, 0.3)});
    const std::vector<double> values = one.run(2000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n]
                == Approx(volume_gain_at(volume_travel(-6.0) + 0.3 * sine(50.0, n))).margin(1e-9));
    }
}

TEST_CASE("The value is clamped to the range, and says so", "[engine][MOD-1]")
{
    One one(ten, 4.0, {lfo(1, 375.0)}, {offset(1, 1, 0.5)}); // a cycle is 128 frames
    const std::vector<double> values = one.run(128);
    CHECK(one.values.at(one.index).clamped);
    CHECK(*std::ranges::max_element(values) == 5.0);
    CHECK(*std::ranges::min_element(values) == Approx(-1.0).margin(1e-9));

    one.values.set_base(one.index, 0.0);
    (void)one.run(256);
    (void)one.run(128);
    CHECK_FALSE(one.values.at(one.index).clamped);
}

TEST_CASE("An Amount from or to something that is not there is left out", "[engine][MOD-12]")
{
    One one(ten, 1.0, {lfo(1, 50.0)}, {offset(1, 9, 0.5), offset(2, 1, 0.5, other_volume)});
    one.values.run(64, frame_seconds, ramp);
    CHECK(one.values.at(one.index).steady);
    CHECK(one.values.modulated(other_volume) == std::nullopt);
}

TEST_CASE("Values go on across an edit as if there had been none", "[engine][RT-2][MOD-13]")
{
    const std::vector<Lfo> lfos{lfo(1, 50.0)};
    One before(ten, 1.0, lfos, {offset(1, 1, 0.2)});
    One whole(ten, 1.0, lfos, {offset(1, 1, 0.2)});
    std::vector<double> values = before.run(300);
    before.values.set_base(before.index, 2.0);
    const std::vector<double> part = before.run(ramp / 2); // in the middle of the ramp
    values.insert(values.end(), part.begin(), part.end());

    // Another LFO ahead of it, and another Destination.
    One after(ten, 2.0, {lfo(7, 3.0), lfo(1, 50.0)}, {offset(1, 1, 0.2)});
    (void)after.values.add(other_volume, ten);
    after.values.reserve_block(longest);
    after.values.take_over_from(before.values);
    const std::vector<double> rest = after.run(300);
    values.insert(values.end(), rest.begin(), rest.end());

    std::vector<double> expected = whole.run(300);
    whole.values.set_base(whole.index, 2.0);
    const std::vector<double> others = whole.run(300 + ramp / 2);
    expected.insert(expected.end(), others.begin(), others.end());
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n] == Approx(expected[n]).margin(1e-12));
    }
}

TEST_CASE("An Offset that an edit adds comes in from nothing", "[engine][MOD-10][RT-2]")
{
    const std::vector<Lfo> lfos{lfo(1, 50.0)};
    One before(ten, 0.0, lfos, {});
    std::vector<double> values = before.run(240); // the LFO is at its peak
    One after(ten, 0.0, lfos, {offset(1, 1, 0.4)});
    after.values.take_over_from(before.values);
    const std::vector<double> rest = after.run(1000);
    values.insert(values.end(), rest.begin(), rest.end());
    CHECK(largest_step(values) < 0.06); // 4 over 100 frames, and the LFO's own pace
    CHECK(rest[500] == Approx(4.0 * sine(50.0, 740)).margin(1e-9));
}

TEST_CASE("An Offset that an edit takes away fades out, with its LFO gone or not",
          "[engine][MOD-12][RT-2]")
{
    const bool lfo_gone = GENERATE(false, true);
    const std::vector<Lfo> lfos{lfo(1, 50.0)};
    One before(ten, 1.0, lfos, {offset(1, 1, 0.4)});
    std::vector<double> values = before.run(240); // the LFO is at its peak
    CHECK(values.back() > 4.9);
    One after(ten, 1.0, lfo_gone ? std::vector<Lfo>{} : lfos, {});
    after.values.take_over_from(before.values);
    const std::vector<double> fading = after.run(ramp / 2);
    CHECK(after.values.modulated(volume).has_value());
    values.insert(values.end(), fading.begin(), fading.end());

    // Another edit in the middle of it changes nothing.
    One last(ten, 1.0, {}, {});
    last.values.take_over_from(after.values);
    const std::vector<double> rest = last.run(ramp);
    values.insert(values.end(), rest.begin(), rest.end());
    CHECK(largest_step(values) < 0.06);
    CHECK(rest[ramp / 2 - 2] > 1.0);
    CHECK(rest.back() == Approx(1.0).margin(1e-12));
    // And then the Base Value is exact again.
    last.values.run(64, frame_seconds, ramp);
    CHECK(last.values.at(last.index).steady);
    CHECK(last.values.at(last.index).value == 1.0);
    CHECK(last.values.modulated(volume) == std::nullopt);
}

TEST_CASE("A Range mapping sets the Base Value between its two ends", "[engine][MOD-1][MOD-3]")
{
    // Either way up.
    const double minimum = GENERATE(-3.0, 2.0);
    const double maximum = -1.0 - minimum;
    // The control's value, 4, plays no part, and moving it changes nothing.
    One one(ten, 4.0, {lfo(1, 375.0)}, {range(1, 1, minimum, maximum)}); // a cycle is 128 frames
    std::vector<double> values = one.run(1000);
    one.values.set_base(one.index, -4.0);
    const std::vector<double> rest = one.run(1000);
    values.insert(values.end(), rest.begin(), rest.end());
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        const double part = 0.5 * (sine(375.0, n) + 1.0);
        REQUIRE(values[n] == Approx(minimum + part * (maximum - minimum)).margin(1e-9));
    }
    CHECK(*std::ranges::min_element(values) == Approx(-3.0));
    CHECK(*std::ranges::max_element(values) == Approx(2.0));
    CHECK(values[32] == Approx(maximum)); // the LFO's highest
    CHECK_FALSE(one.values.unmodulated(one.index));
    CHECK(one.values.modulated(volume) == std::optional<double>(values.back()));
}

TEST_CASE("A volume's Range mapping is in decibels and moves along the fader's travel",
          "[engine][MOD-3][MIX-8]")
{
    const double silence = -std::numeric_limits<double>::infinity();
    One one(DestinationRange::volume(), 1.0, {lfo(1, 375.0)}, {range(1, 1, silence, -6.0)});
    const std::vector<double> values = one.run(128);
    CHECK(values[32] == Approx(db_to_gain(-6.0)));
    CHECK(values[96] == Approx(0.0).margin(1e-12));
    CHECK(values[0] == Approx(volume_gain_at(0.5 * volume_travel(-6.0))));
}

TEST_CASE("Offsets add to what a Range mapping sets, and the sum is clamped",
          "[engine][MOD-1][MOD-3]")
{
    One one(ten, 0.0, {lfo(1, 50.0), lfo(2, 170.0)}, {offset(1, 2, 0.1), range(2, 1, 0.0, 4.5)});
    const std::vector<double> values = one.run(2000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        const double asked = 2.25 * (sine(50.0, n) + 1.0) + sine(170.0, n);
        REQUIRE(values[n] == Approx(std::clamp(asked, -5.0, 5.0)).margin(1e-9));
    }
}

TEST_CASE("A Range mapping with an end beyond the range is clamped there, and says so",
          "[engine][MOD-1][MOD-3]")
{
    One one(ten, 0.0, {lfo(1, 375.0)}, {range(1, 1, 0.0, 8.0)});
    const std::vector<double> values = one.run(128);
    CHECK(one.values.at(one.index).clamped);
    CHECK(*std::ranges::max_element(values) == 5.0);
    CHECK(values[0] == Approx(4.0));
}

TEST_CASE("A Range mapping comes in, changes and goes without a step",
          "[engine][MOD-3][MOD-12][RT-2]")
{
    const std::vector<Lfo> lfos{lfo(1, 50.0)};
    One plain(ten, -4.0, lfos, {});
    std::vector<double> values = plain.run(240); // the LFO is at its peak
    const auto go_on = [&values](One& next, const One& previous) {
        next.values.take_over_from(previous.values);
        // The edit after this one comes in the middle of the ramp.
        const std::vector<double> part = next.run(ramp / 2);
        values.insert(values.end(), part.begin(), part.end());
    };
    One mapped(ten, -4.0, lfos, {range(1, 1, -4.0, 4.0)});
    go_on(mapped, plain);
    One moved(ten, -4.0, lfos, {range(1, 1, 3.0, -2.0)}); // its ends swap over
    go_on(moved, mapped);
    One switched(ten, -4.0, lfos, {offset(1, 1, 0.3)}); // the same Amount, now an Offset
    go_on(switched, moved);
    One back(ten, -4.0, lfos, {range(1, 1, -4.0, 4.0)});
    go_on(back, switched);
    One other(ten, -4.0, lfos, {range(2, 1, 4.0, -4.0)}); // another in its place
    go_on(other, back);
    One last(ten, -4.0, {}, {});
    go_on(last, other);
    const std::vector<double> rest = last.run(ramp);
    values.insert(values.end(), rest.begin(), rest.end());
    // Ten either way over 100 frames is the most that any two ramps make.
    CHECK(largest_step(values) < 0.2);
    CHECK(rest.back() == Approx(-4.0));
    CHECK(last.values.unmodulated(last.index));
}

TEST_CASE("A Range mapping goes on across an edit as if there had been none",
          "[engine][MOD-3][RT-2][MOD-13]")
{
    const std::vector<Lfo> lfos{lfo(1, 50.0)};
    One before(ten, 1.0, lfos, {range(1, 1, -2.0, 4.0)});
    One whole(ten, 1.0, lfos, {range(1, 1, -2.0, 4.0)});
    std::vector<double> values = before.run(300);
    One after(ten, 1.0, {lfo(7, 3.0), lfo(1, 50.0)}, {range(1, 1, -2.0, 4.0)});
    after.values.take_over_from(before.values);
    const std::vector<double> rest = after.run(300);
    values.insert(values.end(), rest.begin(), rest.end());
    const std::vector<double> expected = whole.run(600);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n] == Approx(expected[n]).margin(1e-12));
    }
}

TEST_CASE("An Amount's curve bends its Source's output", "[engine][MOD-4]")
{
    // What half of the output becomes, and a quarter of it.
    struct Reference {
        double curve;
        double half;
        double quarter;
    };
    const Reference bend = GENERATE(Reference{0.0, 0.5, 0.25}, Reference{1.0, 0.9, 0.75},
                                    Reference{-1.0, 0.1, 0.0357142857142857},
                                    Reference{0.5, 0.7, 0.4375});
    // A cycle is 48 frames: half of the highest output at frame 4, the highest at
    // 12, and the same below zero half a cycle on.
    ModulationAmount amount = offset(1, 1, 0.4);
    amount.curve = bend.curve;
    One one(ten, 0.0, {lfo(1, 1000.0)}, {amount});
    const std::vector<double> values = one.run(48);
    CHECK(values[0] == Approx(0.0).margin(1e-9));
    CHECK(values[4] == Approx(4.0 * bend.half));
    CHECK(values[12] == Approx(4.0));
    CHECK(values[28] == Approx(-4.0 * bend.half));
    CHECK(values[36] == Approx(-4.0));

    // A Range mapping's goes from the lowest output to the highest, so a quarter
    // of the way is half of the lowest, and the middle is at zero.
    ModulationAmount mapping = range(1, 1, -4.0, 4.0);
    mapping.curve = bend.curve;
    One driven(ten, 0.0, {lfo(1, 1000.0)}, {mapping});
    const std::vector<double> between = driven.run(48);
    CHECK(between[36] == Approx(-4.0));
    CHECK(between[28] == Approx(-4.0 + 8.0 * bend.quarter));
    CHECK(between[0] == Approx(-4.0 + 8.0 * bend.half));
    CHECK(between[12] == Approx(4.0));
}

TEST_CASE("A unipolar Offset moves its Destination one way only", "[engine][MOD-16][MOD-4]")
{
    const double strength = GENERATE(0.4, -0.4);
    ModulationAmount amount = offset(1, 1, strength);
    amount.unipolar = true;
    One one(ten, 1.0, {lfo(1, 1000.0)}, {amount});
    const std::vector<double> values = one.run(480);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        const double one_way = 0.5 * (sine(1000.0, n) + 1.0);
        REQUIRE(values[n] == Approx(1.0 + 10.0 * strength * one_way).margin(1e-9));
    }
    CHECK(values[36] == Approx(1.0)); // the LFO's lowest

    // It is made unipolar before it is bent.
    amount.curve = 0.5;
    One bent(ten, 1.0, {lfo(1, 1000.0)}, {amount});
    const std::vector<double> curved = bent.run(48);
    CHECK(curved[36] == Approx(1.0));
    CHECK(curved[28] == Approx(1.0 + 10.0 * strength * 0.4375));
    CHECK(curved[0] == Approx(1.0 + 10.0 * strength * 0.7));
    CHECK(curved[12] == Approx(1.0 + 10.0 * strength));

    // A Range mapping is as it is without the switch.
    ModulationAmount mapping = range(1, 1, -2.0, 3.0);
    mapping.unipolar = true;
    One switched(ten, 1.0, {lfo(1, 1000.0)}, {mapping});
    One plain(ten, 1.0, {lfo(1, 1000.0)}, {range(1, 1, -2.0, 3.0)});
    CHECK(switched.run(480) == plain.run(480));
}

TEST_CASE("A curve and the unipolar switch change without a step",
          "[engine][MOD-4][MOD-16][RT-2]")
{
    const std::vector<Lfo> lfos{lfo(1, 50.0)};
    ModulationAmount amount = offset(1, 1, 0.4);
    One before(ten, 0.0, lfos, {amount});
    std::vector<double> values = before.run(720); // the LFO is at its lowest
    amount.unipolar = true;
    One one_way(ten, 0.0, lfos, {amount});
    one_way.values.take_over_from(before.values);
    std::vector<double> part = one_way.run(400);
    values.insert(values.end(), part.begin(), part.end());
    amount.curve = -1.0;
    One bent(ten, 0.0, lfos, {amount});
    bent.values.take_over_from(one_way.values);
    part = bent.run(400);
    values.insert(values.end(), part.begin(), part.end());
    CHECK(largest_step(values) < 0.1); // 4 over 100 frames, and the LFO's own pace

    // And it is where it would be had it always been so.
    One always(ten, 0.0, lfos, {amount});
    CHECK(values.back() == Approx(always.run(values.size()).back()).margin(1e-9));
}

TEST_CASE("A Destination with steps is at the nearest one", "[engine][MOD-8]")
{
    // A list of five: 0 to 4.
    One list(DestinationRange::stepped(0.0, 4.0, 5), 2.0, {lfo(1, 50.0)}, {offset(1, 1, 0.4)});
    std::vector<double> values = list.run(2000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        const double asked = 2.0 + 1.6 * sine(50.0, n);
        INFO("frame " << n << ", asked for " << asked);
        REQUIRE(values[n] == std::round(values[n]));
        REQUIRE(std::abs(values[n] - asked) <= 0.5 + 1e-9);
    }
    CHECK(*std::ranges::min_element(values) == 0.0);
    CHECK(*std::ranges::max_element(values) == 4.0);

    // A switch, driven.
    One other(DestinationRange::stepped(0.0, 1.0, 2), 0.0, {lfo(1, 375.0)},
              {range(1, 1, 0.0, 1.0)});
    values = other.run(128);
    for (std::size_t n = 1; n < values.size(); ++n) {
        INFO("frame " << n);
        if (n != 64) { // the LFO crosses zero there
            REQUIRE(values[n] == (n < 64 ? 1.0 : 0.0));
        }
    }

    // What an edit took away goes in steps as well.
    One without(DestinationRange::stepped(0.0, 4.0, 5), 2.0, {}, {});
    without.values.take_over_from(list.values);
    values = without.run(ramp + 10);
    CHECK(std::ranges::all_of(values, [](double value) { return value == std::round(value); }));
    CHECK(values.back() == 2.0);
}

TEST_CASE("A setting of the document is found on the travel and back", "[engine][MOD-3][MIX-8]")
{
    const DestinationRange fader = DestinationRange::volume();
    CHECK(fader.travel_of_setting(-6.0) == Approx(volume_travel(-6.0)));
    CHECK(fader.setting_at(fader.travel_of_setting(-6.0)) == Approx(-6.0));
    CHECK(fader.setting_at(0.0) == -std::numeric_limits<double>::infinity());
    CHECK(fader.setting_at(1.0) == Approx(6.0));
    const DestinationRange level = DestinationRange::cv_level(10.0);
    CHECK(level.travel_of_setting(5.0) == Approx(0.75));
    CHECK(level.setting_at(0.25) == Approx(-5.0));
}
