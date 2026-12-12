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
