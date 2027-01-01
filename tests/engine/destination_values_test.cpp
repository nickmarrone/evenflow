// SPDX-License-Identifier: AGPL-3.0-or-later

// One module works out every Destination's value before anything uses it
// (ADR 0010), tested without rendering any audio.

#include "../support/samples.hpp"

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/effects.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::largest_step;

namespace {

constexpr double frame_seconds = 1.0 / 48000.0;
constexpr ModulationTime playing{.seconds_per_frame = frame_seconds};
constexpr std::size_t ramp = 240; // 5 ms, as everything that glides takes
constexpr std::size_t longest = 256;

// What is worked out every 16 frames goes straight in between (TOOL-38): how far that may be
// from a curve, in the units of `ten`.
constexpr double straight = 3e-3;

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

// The strength of the Amount with this id, as a Destination.
ModulationDestination strength_of(std::uint64_t id)
{
    return AmountDestination{AmountId{id}};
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

// One Destination, with the LFOs and Amounts given, and how late the audio is there.
struct One {
    DestinationValues values;
    DestinationValues::Index index = 0;

    One(const DestinationRange& range, double base, const std::vector<Modulator>& lfos,
        const std::vector<ModulationAmount>& amounts, std::size_t lateness = 0)
    {
        for (const Modulator& modulator : lfos) {
            values.add_modulator(modulator);
        }
        index = values.add(volume, range);
        values.set_lateness(index, lateness);
        values.connect(amounts);
        values.reserve_block(longest);
        values.set_base(index, base);
    }

    // The values of the next `frames` frames, in blocks of up to `block_frames`.
    std::vector<double> run(std::size_t frames, std::size_t block_frames = longest)
    {
        std::vector<double> all;
        while (all.size() < frames) {
            const std::size_t count = std::min(block_frames, frames - all.size());
            values.run(count, playing, ramp);
            const DestinationBlock block = values.at(index);
            for (std::size_t n = 0; n < count; ++n) {
                all.push_back(block.at(n));
            }
        }
        return all;
    }
};

Modulator lfo(std::uint64_t id, double rate_hz)
{
    return {.id = ModulatorId{id}, .kind = Lfo{.rate_hz = rate_hz}};
}

// The LFO as the Modulator with id 1.
Modulator first_lfo(const Lfo& lfo)
{
    return {.id = ModulatorId{1}, .kind = lfo};
}

} // namespace

TEST_CASE("A Destination nothing modulates has exactly its Base Value", "[engine][MOD-1]")
{
    // Values that a trip through the travel and back would not leave the same.
    const double base = GENERATE_COPY(0.1, db_to_gain(-6.0), 1.0, 1.7);
    One one(DestinationRange::volume(), base, {lfo(1, 5.0)}, {});
    one.values.run(64, playing, ramp);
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
        REQUIRE(values[n] == Approx(1.0 + 2.0 * sine(50.0, n) - sine(170.0, n)).margin(1e-6));
    }
    REQUIRE(one.values.modulated(volume).has_value());
    CHECK(*one.values.modulated(volume) == values.back());
}

TEST_CASE("An LFO moves a logarithmic setting evenly in octaves",
          "[engine][MOD-2][FX-2][TOOL-38]")
{
    const EffectSetting& frequency =
        effect_type(EffectKind::parametric_eq)
            .settings[ParametricEqSetting::band(0, ParametricEqSetting::frequency)];
    One one(frequency.range(), 1000.0, {lfo(1, 50.0)}, {offset(1, 1, 0.2)});
    const std::vector<double> values = one.run(1000);
    const double base_travel =
        std::log(1000.0 / frequency.min) / std::log(frequency.max / frequency.min);
    const double span = std::log(frequency.max / frequency.min);
    for (std::size_t n = 0; n < values.size(); ++n) {
        const double travel = base_travel + 0.2 * sine(50.0, n);
        const double wanted = frequency.min * std::exp(span * travel);
        INFO("frame " << n);
        REQUIRE(values[n] == Approx(wanted).margin(1e-8));
        // An offset moves it by the same number of octaves at any frequency.
        const double octaves = std::log2(values[n]);
        const double next_travel = base_travel + 0.2 * sine(50.0, n + 1);
        const double next = frequency.min * std::exp(span * next_travel);
        CHECK(std::log2(next) - octaves
              == Approx(0.2 * span / std::log(2.0)
                        * (sine(50.0, n + 1) - sine(50.0, n)))
                     .margin(1e-8));
    }
}

TEST_CASE("By octaves a volt moves a frequency by exactly one octave, whatever its range",
          "[engine][cv][TOOL-45][TOOL-42]")
{
    const EffectSetting& cutoff = effect_type(EffectKind::filter).settings[FilterSetting::frequency];
    const EffectSetting& band =
        effect_type(EffectKind::parametric_eq)
            .settings[ParametricEqSetting::band(0, ParametricEqSetting::frequency)];
    ModulationAmount amount = offset(1, 1, 0.1);
    amount.mode = ModulationMode::octaves;
    // Neither counts by octaves.
    amount.curve = 0.5;
    amount.unipolar = true;
    // A square goes from +5 V to -5 V.
    const Modulator square = first_lfo({.waveform = LfoWaveform::square, .rate_hz = 1.0});
    for (const EffectSetting* const setting : {&cutoff, &band}) {
        INFO(setting->name);
        Modulator quiet = square;
        quiet.level = 0.4; // 2 V
        One one(setting->range(), 440.0, {quiet}, {amount});
        const std::vector<double> values = one.run(36000);
        CHECK(values[12000] == Approx(4.0 * 440.0).epsilon(1e-9));
        CHECK(values[35999] == Approx(440.0 / 4.0).epsilon(1e-9));
    }
    // A pitch too: an octave is 12 semitones.
    Modulator small = square;
    small.level = 0.1; // half a volt
    One pitch(DestinationRange::voice_pitch(), 0.0, {small}, {amount});
    CHECK(pitch.run(12000).back() == Approx(6.0).epsilon(1e-9));
}

TEST_CASE("A Macro moves a frequency by octaves with its 0 to 10 V", "[engine][cv][TOOL-45][MAC-1]")
{
    const EffectSetting& cutoff = effect_type(EffectKind::filter).settings[FilterSetting::frequency];
    DestinationValues values;
    const DestinationValues::Index macro = values.add_macro(MacroId{7}, 0.2); // 2 V
    const DestinationValues::Index at = values.add(volume, cutoff.range());
    values.connect({{.id = AmountId{1},
                     .source = MacroId{7},
                     .destination = volume,
                     .mode = ModulationMode::octaves}});
    values.reserve_block(longest);
    values.set_base(macro, 0.2);
    values.set_base(at, 200.0);
    values.run(longest, playing, ramp);
    CHECK(values.at(at).at(longest - 1) == Approx(800.0).epsilon(1e-9));
}

namespace {

ModulationAmount into_input(std::uint64_t id, const ModulationSource& source, std::uint64_t module,
                            std::size_t channel, double strength = 1.0)
{
    return {.id = AmountId{id},
            .source = source,
            .destination = ModulatorSettingDestination{
                ModulatorId{module}, Attenuverter::channel + channel * Attenuverter::Channel::count},
            .strength = strength};
}

} // namespace

TEST_CASE("Between modules volts go as they are, times the strength, and a control sees them as "
          "a part of the range",
          "[engine][cv][TOOL-1][TOOL-2][TOOL-4][TOOL-8][TOOL-44]")
{
    const Modulator turned{.id = ModulatorId{2},
                           .kind = Attenuverter{.offset = 1.0,
                                                .channels = {{.level = -0.5, .turns_over = true},
                                                             {.input = 2.0, .level = 0.25}}}};
    // -5 to +5 V in; the first channel's is -0.5 of that, the second's half of it, on the 2 V of
    // its own control, a quarter of it. Mix is 1 V up.
    const auto first = [](std::size_t n) { return -2.5 * sine(50.0, n); };
    const auto second = [](std::size_t n) { return 0.25 * (2.0 + 2.5 * sine(50.0, n)); };
    const std::size_t output = GENERATE(0U, 1U, 2U);
    CAPTURE(output);
    One one(ten, 0.0, {lfo(1, 50.0), turned},
            {into_input(1, ModulatorId{1}, 2, 0), into_input(2, ModulatorId{1}, 2, 1, 0.5),
             {.id = AmountId{3},
              .source = ModuleOutput(ModulatorId{2}, output),
              .destination = volume,
              .strength = 0.5}});
    const std::vector<double> values = one.run(2000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        const double volts = output == 1   ? first(n)
                             : output == 2 ? second(n)
                                           : first(n) + second(n) + 1.0;
        INFO("frame " << n);
        // 5 V are all of its swing, which at 50 % is 5 of the 10 either way.
        REQUIRE(values[n] == Approx(volts).margin(1e-3));
    }
}

TEST_CASE("In a Project a channel is in Mix as long as nothing is patched to its own output",
          "[engine][cv][TOOL-9]")
{
    const Modulator mixes{.id = ModulatorId{1},
                          .kind = Attenuverter{.channels = {{.input = 1.0}, {.input = 0.5}}}};
    const auto from = [](std::uint64_t id, std::size_t output, double strength) {
        return ModulationAmount{.id = AmountId{id},
                                .source = ModuleOutput(ModulatorId{1}, output),
                                .destination = volume,
                                .strength = strength};
    };
    One one(ten, 0.0, {mixes}, {from(1, Attenuverter::mix, 0.5)});
    CHECK(one.run(1000).back() == Approx(1.5));
    One other(ten, 0.0, {mixes},
              {from(1, Attenuverter::mix, 0.5), from(2, Attenuverter::output(0), -0.5)});
    CHECK(other.run(1000).back() == Approx(0.5 - 1.0));
}

TEST_CASE("A strength and a curve on the way into a module", "[engine][cv][TOOL-2][MOD-7][MOD-4]")
{
    const Modulator through{.id = ModulatorId{2}, .kind = Attenuverter{}};
    const ModulationAmount out{.id = AmountId{3},
                               .source = ModulatorId{2},
                               .destination = volume,
                               .strength = 0.5};
    {
        // The strength, 0.5, which goes from -1 to +1, moved by a tenth of that either way.
        One one(ten, 0.0, {lfo(1, 50.0), through, lfo(3, 20.0)},
                {into_input(1, ModulatorId{1}, 2, 0, 0.5),
                 {.id = AmountId{2},
                  .source = ModulatorId{3},
                  .destination = AmountDestination{AmountId{1}},
                  .strength = 0.1},
                 out});
        const std::vector<double> values = one.run(2000);
        for (std::size_t n = 0; n < values.size(); ++n) {
            INFO("frame " << n);
            REQUIRE(values[n]
                    == Approx(5.0 * sine(50.0, n) * (0.5 + 0.2 * sine(20.0, n))).margin(1e-3));
        }
    }
    {
        // One way it goes from 0 to +5 V.
        ModulationAmount one_way = into_input(1, ModulatorId{1}, 2, 0);
        one_way.unipolar = true;
        One one(ten, 0.0, {lfo(1, 50.0), through}, {one_way, out});
        const std::vector<double> values = one.run(2000);
        for (std::size_t n = 0; n < values.size(); ++n) {
            INFO("frame " << n);
            REQUIRE(values[n] == Approx(2.5 * (1.0 + sine(50.0, n))).margin(1e-3));
        }
    }
}

TEST_CASE("Through three modules a jump is on the same frame at a control that follows at once",
          "[engine][cv][TOOL-5][TOOL-39][TOOL-46]")
{
    DestinationRange volts = ten; // as a Hardware CV out's
    volts.smoothed = false;
    const Modulator square = first_lfo({.waveform = LfoWaveform::square, .rate_hz = 7.0});
    const auto through = [](std::uint64_t id) {
        return Modulator{.id = ModulatorId{id}, .kind = Attenuverter{}};
    };
    One direct(volts, 0.0, {square}, {offset(1, 1, 0.5)});
    One chained(volts, 0.0, {square, through(2), through(3), through(4)},
                {into_input(1, ModulatorId{1}, 2, 0), into_input(2, ModulatorId{2}, 3, 0),
                 into_input(3, ModulatorId{3}, 4, 0), offset(4, 4, 0.5)});
    CHECK(chained.run(20000) == direct.run(20000));
}

TEST_CASE("An output goes over all of the range that is chosen for it, and a control over all of "
          "its way",
          "[engine][cv][TOOL-43][TOOL-44][MOD-20]")
{
    // The LFO goes from the lowest to the highest volt of the range.
    Modulator modulator = lfo(1, 50.0);
    const OutputRange chosen = GENERATE(OutputRange::usual, OutputRange::up_5, OutputRange::up_8,
                                        OutputRange::up_10, OutputRange::either_10);
    modulator.outputs = {{.range = chosen}};
    const CvRange range = modulator.range();
    CAPTURE(range.low, range.high);
    const auto volts = [&](std::size_t n) {
        return range.low + 0.5 * (sine(50.0, n) + 1.0) * (range.high - range.low);
    };
    One one(ten, 0.0, {modulator}, {offset(1, 1, 0.5)});
    const std::vector<double> values = one.run(2000);
    // Into a module it goes in volts, whatever the range is: here a tenth of them.
    One other(ten, 0.0,
              {modulator,
               {.id = ModulatorId{2}, .kind = Attenuverter{.channels = {{.level = 0.1}}}}},
              {into_input(1, ModulatorId{1}, 2, 0), offset(2, 2, 0.5)});
    const std::vector<double> through = other.run(2000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n] == Approx(5.0 * volts(n) / range.high).margin(1e-3));
        REQUIRE(through[n] == Approx(0.1 * volts(n)).margin(1e-3));
    }
}

TEST_CASE("CV stops at the limit of the Project", "[engine][cv][TOOL-42]")
{
    // Two of them at full, by octaves: 10 V, but for the limit of each output, which does
    // not reach further than 5 V here, and that of what arrives.
    const EffectSetting& cutoff = effect_type(EffectKind::filter).settings[FilterSetting::frequency];
    const auto highest = [&](double limit) {
        const Modulator envelope{.id = ModulatorId{1},
                                 .kind = Envelope{.attack_s = 0.0, .sustain = 1.0}};
        ModulationAmount amount = offset(1, 1, 0.1);
        amount.mode = ModulationMode::octaves;
        DestinationValues values;
        values.add_modulator(envelope);
        values.add_source(TransportSource{});
        const DestinationValues::Index at = values.add(volume, cutoff.range());
        values.connect({amount,
                        {.id = AmountId{2},
                         .source = TransportSource{},
                         .destination =
                             ModulatorSettingDestination{ModulatorId{1}, EnvelopeSetting::gate},
                         .strength = 1.0}});
        values.set_limit(limit);
        values.reserve_block(longest);
        values.set_base(at, 20.0);
        for (int n = 0; n < 20; ++n) {
            ModulationTime time = playing;
            time.starts = n == 0;
            values.run(longest, time, ramp);
        }
        return values.at(at).at(longest - 1);
    };
    CHECK(highest(5.0) == Approx(20.0 * 32.0).epsilon(1e-9));
    CHECK(highest(8.0) == Approx(20.0 * 256.0).epsilon(1e-9));
}

TEST_CASE("A volume's Offsets add on the fader's travel", "[engine][MOD-2][MIX-8]")
{
    One one(DestinationRange::volume(), db_to_gain(-6.0), {lfo(1, 50.0)}, {offset(1, 1, 0.3)});
    const std::vector<double> values = one.run(2000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n]
                == Approx(volume_gain_at(volume_travel(-6.0) + 0.3 * sine(50.0, n))).margin(1e-6));
    }
}

TEST_CASE("The value is clamped to the range, and says so", "[engine][MOD-1]")
{
    One one(ten, 4.0, {lfo(1, 375.0)}, {offset(1, 1, 0.5)}); // a cycle is 128 frames
    const std::vector<double> values = one.run(128);
    CHECK(one.values.at(one.index).clamped);
    CHECK(*std::ranges::max_element(values) == 5.0);
    CHECK(*std::ranges::min_element(values) == Approx(-1.0).margin(1e-6));

    one.values.set_base(one.index, 0.0);
    (void)one.run(256);
    (void)one.run(128);
    CHECK_FALSE(one.values.at(one.index).clamped);
}

TEST_CASE("An Amount from or to something that is not there is left out", "[engine][MOD-12]")
{
    One one(ten, 1.0, {lfo(1, 50.0)}, {offset(1, 9, 0.5), offset(2, 1, 0.5, other_volume)});
    one.values.run(64, playing, ramp);
    CHECK(one.values.at(one.index).steady);
    CHECK(one.values.modulated(other_volume) == std::nullopt);
}

TEST_CASE("Values go on across an edit as if there had been none", "[engine][RT-2][MOD-13]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0)};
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
        REQUIRE(values[n] == Approx(expected[n]).margin(1e-9));
    }
}

TEST_CASE("An Offset that an edit adds comes in from nothing", "[engine][MOD-10][RT-2]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0)};
    One before(ten, 0.0, lfos, {});
    std::vector<double> values = before.run(240); // the LFO is at its peak
    One after(ten, 0.0, lfos, {offset(1, 1, 0.4)});
    after.values.take_over_from(before.values);
    const std::vector<double> rest = after.run(1000);
    values.insert(values.end(), rest.begin(), rest.end());
    CHECK(largest_step(values) < 0.06); // 4 over 100 frames, and the LFO's own pace
    CHECK(rest[500] == Approx(4.0 * sine(50.0, 740)).margin(1e-6));
}

TEST_CASE("An Offset that an edit takes away fades out, with its LFO gone or not",
          "[engine][MOD-12][RT-2]")
{
    const bool lfo_gone = GENERATE(false, true);
    const std::vector<Modulator> lfos{lfo(1, 50.0)};
    One before(ten, 1.0, lfos, {offset(1, 1, 0.4)});
    std::vector<double> values = before.run(240); // the LFO is at its peak
    CHECK(values.back() > 4.9);
    One after(ten, 1.0, lfo_gone ? std::vector<Modulator>{} : lfos, {});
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
    last.values.run(64, playing, ramp);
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
        REQUIRE(values[n] == Approx(minimum + part * (maximum - minimum)).margin(1e-6));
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
        REQUIRE(values[n] == Approx(std::clamp(asked, -5.0, 5.0)).margin(1e-6));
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

TEST_CASE("A hand takes a control over from its Range without a jump, and gives it back",
          "[engine][MOD-24][MOD-25]")
{
    const std::vector<ModulationAmount> amounts{range(1, 1, -4.0, 4.0), offset(2, 2, 0.1)};
    const std::vector<Modulator> lfos{lfo(1, 50.0), lfo(2, 1.0)};
    One one(ten, 0.0, lfos, amounts);
    One untouched(ten, 0.0, lfos, amounts);
    std::vector<double> values = one.run(240);
    (void)untouched.run(240);
    const std::optional<double> base = one.values.base_setting(volume);
    REQUIRE(base);
    CHECK(*base == Approx(4.0 * sine(50.0, 239)));

    // Taken hold of where it is, nothing moves but the Offset; then it goes where the hand
    // goes, and the Range does nothing to it.
    const auto go_on = [&](std::size_t frames) {
        const std::vector<double> part = one.run(frames);
        values.insert(values.end(), part.begin(), part.end());
    };
    one.values.take_over(volume, *base);
    go_on(200);
    CHECK(*one.values.base_setting(volume) == Approx(*base));
    CHECK(values.back() == Approx(*base + sine(1.0, 439)));
    one.values.take_over(volume, -2.0);
    go_on(ramp + 1); // there on the frame after
    CHECK(*one.values.base_setting(volume) == Approx(-2.0));
    go_on(1000);
    CHECK(values.back() == Approx(-2.0 + sine(1.0, values.size() - 1)));

    // Released, it is where it would have been.
    constexpr std::size_t glide = 480;
    one.values.release(volume, glide);
    go_on(glide + 100);
    const std::vector<double> as_ever = untouched.run(values.size() - 240);
    CHECK(values.back() == Approx(as_ever.back()));
    for (std::size_t n = 1; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(std::abs(values[n] - values[n - 1]) < 0.08); // 6 in `ramp` frames at most
    }
}

TEST_CASE("A held control stays held through an edit, and is free once its mapping is gone",
          "[engine][MOD-24][MOD-25][RT-2]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0)};
    One one(ten, 1.0, lfos, {range(1, 1, -4.0, 4.0)});
    (void)one.run(240);
    one.values.take_over(volume, 3.0);
    (void)one.run(ramp);

    // As the engine compiles it: with the hand where it is.
    One edited(ten, 1.0, lfos, {range(1, 1, -2.0, 4.0)});
    edited.values.take_over(volume, 3.0);
    edited.values.take_over_from(one.values);
    for (const double value : edited.run(500)) {
        REQUIRE(value == Approx(3.0));
    }
    // Another mapping in its place is not held.
    One other(ten, 1.0, lfos, {range(7, 1, -1.0, -0.5)});
    other.values.take_over_from(edited.values);
    const std::vector<double> after = other.run(500);
    CHECK(after.front() == Approx(3.0).margin(0.2));
    CHECK(after.back() < 0.0);
    One bare(ten, 1.0, lfos, {});
    bare.values.take_over_from(edited.values);
    CHECK(bare.run(500).back() == Approx(1.0));
}

TEST_CASE("A Range mapping comes in, changes and goes without a step",
          "[engine][MOD-3][MOD-12][RT-2]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0)};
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
    const std::vector<Modulator> lfos{lfo(1, 50.0)};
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
        REQUIRE(values[n] == Approx(expected[n]).epsilon(0.0).margin(1e-12));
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
    // A cycle is 192 frames: half of the highest output at frame 16, the highest at
    // 48, and the same below zero half a cycle on.
    ModulationAmount amount = offset(1, 1, 0.4);
    amount.curve = bend.curve;
    One one(ten, 0.0, {lfo(1, 250.0)}, {amount});
    const std::vector<double> values = one.run(192);
    CHECK(values[0] == Approx(0.0).margin(1e-6));
    CHECK(values[16] == Approx(4.0 * bend.half));
    CHECK(values[48] == Approx(4.0));
    CHECK(values[112] == Approx(-4.0 * bend.half));
    CHECK(values[144] == Approx(-4.0));

    // A Range mapping's goes from the lowest output to the highest, so a quarter
    // of the way is half of the lowest, and the middle is at zero.
    ModulationAmount mapping = range(1, 1, -4.0, 4.0);
    mapping.curve = bend.curve;
    One driven(ten, 0.0, {lfo(1, 250.0)}, {mapping});
    const std::vector<double> between = driven.run(192);
    CHECK(between[144] == Approx(-4.0));
    CHECK(between[112] == Approx(-4.0 + 8.0 * bend.quarter));
    CHECK(between[0] == Approx(-4.0 + 8.0 * bend.half).margin(1e-6));
    CHECK(between[48] == Approx(4.0));
}

TEST_CASE("A unipolar Offset moves its Destination one way only", "[engine][MOD-16][MOD-4]")
{
    const double strength = GENERATE(0.4, -0.4);
    ModulationAmount amount = offset(1, 1, strength);
    amount.unipolar = true;
    One one(ten, 1.0, {lfo(1, 250.0)}, {amount});
    const std::vector<double> values = one.run(1920);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        const double one_way = 0.5 * (sine(250.0, n) + 1.0);
        REQUIRE(values[n] == Approx(1.0 + 10.0 * strength * one_way).margin(1e-6));
    }
    CHECK(values[144] == Approx(1.0)); // the LFO's lowest

    // It is made unipolar before it is bent.
    amount.curve = 0.5;
    One bent(ten, 1.0, {lfo(1, 250.0)}, {amount});
    const std::vector<double> curved = bent.run(192);
    CHECK(curved[144] == Approx(1.0));
    CHECK(curved[112] == Approx(1.0 + 10.0 * strength * 0.4375));
    CHECK(curved[0] == Approx(1.0 + 10.0 * strength * 0.7));
    CHECK(curved[48] == Approx(1.0 + 10.0 * strength));

    // A Range mapping is as it is without the switch.
    ModulationAmount mapping = range(1, 1, -2.0, 3.0);
    mapping.unipolar = true;
    One switched(ten, 1.0, {lfo(1, 250.0)}, {mapping});
    One plain(ten, 1.0, {lfo(1, 250.0)}, {range(1, 1, -2.0, 3.0)});
    CHECK(switched.run(1920) == plain.run(1920));
}

TEST_CASE("A curve and the unipolar switch change without a step",
          "[engine][MOD-4][MOD-16][RT-2]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0)};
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
    CHECK(values.back() == Approx(always.run(values.size()).back()).margin(1e-6));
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

TEST_CASE("An LFO modulates the strength of another's Amount", "[engine][MOD-7][MOD-13]")
{
    // Whichever of the two was made first.
    std::vector<ModulationAmount> amounts{offset(1, 1, 0.2), offset(2, 2, 0.1, strength_of(1))};
    if (GENERATE(false, true)) {
        std::swap(amounts[0], amounts[1]);
    }
    One one(ten, 1.0, {lfo(1, 50.0), lfo(2, 3.0)}, amounts);
    const std::vector<double> values = one.run(8000);
    // A tenth of the strength's range, which is 2 wide, either way.
    const auto strength = [](std::size_t n) { return 0.2 + 0.2 * sine(3.0, n); };
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n] == Approx(1.0 + 10.0 * strength(n) * sine(50.0, n)).margin(straight));
    }
    REQUIRE(one.values.modulated(strength_of(1)));
    CHECK(*one.values.modulated(strength_of(1)) == Approx(strength(7999)).margin(straight));
    CHECK(one.values.modulated(strength_of(2)) == std::nullopt); // nothing moves that one
}

TEST_CASE("A modulated strength stays from -1 to +1, and a Range mapping sets it",
          "[engine][MOD-7][MOD-3][MOD-1]")
{
    One one(ten, 0.0, {lfo(1, 50.0), lfo(2, 3.0)},
            {offset(1, 1, 0.25), offset(2, 2, 1.0, strength_of(1))});
    One set(ten, 0.0, {lfo(1, 50.0), lfo(2, 3.0)},
            {offset(1, 1, 0.25),
             {.id = AmountId{2},
              .source = ModulatorId{2},
              .destination = strength_of(1),
              .mode = ModulationMode::range,
              .minimum = -0.1,
              .maximum = 0.3}});
    const std::vector<double> clamped = one.run(4000);
    const std::vector<double> driven = set.run(4000);
    for (std::size_t n = 0; n < clamped.size(); ++n) {
        INFO("frame " << n);
        const double strength = std::clamp(0.25 + 2.0 * sine(3.0, n), -1.0, 1.0);
        const double moved = std::clamp(10.0 * strength * sine(50.0, n), -5.0, 5.0);
        REQUIRE(clamped[n] == Approx(moved).margin(straight));
        REQUIRE(driven[n] == Approx(10.0 * (0.1 + 0.2 * sine(3.0, n)) * sine(50.0,
                                                                             n)).margin(straight));
    }
}

TEST_CASE("What moves the strength of a Range mapping does nothing", "[engine][MOD-7][MOD-3]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0), lfo(2, 3.0)};
    One plain(ten, 0.0, lfos, {range(1, 1, -2.0, 2.0)});
    One moved(ten, 0.0, lfos, {range(1, 1, -2.0, 2.0), offset(2, 2, 0.5, strength_of(1))});
    CHECK(moved.run(1000) == plain.run(1000));
    CHECK(moved.values.modulated(strength_of(1)) == std::nullopt);
}

TEST_CASE("Amounts that modulate each other use the strength of 16 frames before where the loop "
          "closes",
          "[engine][MOD-15][MOD-7]")
{
    One one(ten, 1.0, {lfo(1, 50.0), lfo(2, 7.0)},
            {offset(1, 1, 0.3, strength_of(2)), offset(2, 2, 0.2, strength_of(1)),
             offset(3, 1, 0.1)});
    // The first's strength needs the second's, which is the one that is late, whatever the
    // blocks are.
    double first = 0.3;
    double second = 0.2;
    std::vector<double> seconds;
    std::size_t frame = 0;
    for (const std::size_t frames : {256U, 64U, 1U, 200U, 256U, 256U, 37U}) {
        for (std::size_t n = 0; n < frames; ++n, ++frame) {
            const double late = frame < 16 ? 0.2 : seconds[frame - 16];
            first = std::clamp(0.3 + 2.0 * late * sine(7.0, frame), -1.0, 1.0);
            second = std::clamp(0.2 + 2.0 * first * sine(50.0, frame), -1.0, 1.0);
            seconds.push_back(second);
        }
        one.values.run(frames, playing, ramp);
        INFO("at frame " << frame);
        REQUIRE(one.values.modulated(strength_of(1)));
        REQUIRE(one.values.modulated(strength_of(2)));
        CHECK(*one.values.modulated(strength_of(1)) == Approx(first).margin(straight));
        CHECK(*one.values.modulated(strength_of(2)) == Approx(second).margin(straight));
        // What is outside the loop is as it would be without.
        CHECK(one.values.at(one.index).at(frames - 1)
              == Approx(1.0 + sine(50.0, frame - 1)).margin(straight));
    }
}

TEST_CASE("An Amount that modulates itself goes by its strength of 16 frames before",
          "[engine][MOD-15][MOD-7]")
{
    One one(ten, 0.0, {lfo(1, 50.0)}, {offset(1, 1, 0.4, strength_of(1))});
    std::vector<double> strengths;
    for (std::size_t block = 0; block < 50; ++block) {
        for (std::size_t n = 0; n < 100; ++n) {
            const std::size_t frame = strengths.size();
            const double late = frame < 16 ? 0.4 : strengths[frame - 16];
            strengths.push_back(std::clamp(0.4 + 2.0 * late * sine(50.0, frame), -1.0, 1.0));
        }
        const double strength = strengths.back();
        one.values.run(100, playing, ramp);
        REQUIRE(one.values.modulated(strength_of(1)));
        CHECK(*one.values.modulated(strength_of(1)) == Approx(strength).margin(straight));
    }
}

TEST_CASE("A long chain of Amounts, and a loop as long, are worked out", "[engine][MOD-7][MOD-15]")
{
    const bool loop = GENERATE(false, true);
    constexpr std::uint64_t count = 1000;
    std::vector<ModulationAmount> amounts;
    for (std::uint64_t id = 1; id <= count; ++id) {
        const bool last = id == count;
        amounts.push_back(offset(id, 1, 0.01, last ? (loop ? strength_of(1) : volume)
                                                   : strength_of(id + 1)));
    }
    One one(ten, 0.0, {lfo(1, 50.0)}, amounts);
    const std::vector<double> values = one.run(1000);
    CHECK(std::ranges::all_of(values, [](double value) { return std::abs(value) <= 5.0; }));
    CHECK(one.values.modulated(strength_of(count)).has_value());
    CHECK(one.values.modulated(volume).has_value() == !loop);
}

TEST_CASE("Modulation of a strength comes in, goes and takes its Amount with it without a step",
          "[engine][MOD-7][MOD-12][RT-2]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0), lfo(2, 40.0)};
    const ModulationAmount moved = offset(1, 1, 0.2);
    const ModulationAmount moving = offset(2, 2, 0.1, strength_of(1));
    One plain(ten, 0.0, lfos, {moved});
    std::vector<double> values = plain.run(270); // both LFOs are near their peaks
    const auto go_on = [&values](One& next, const One& previous) {
        next.values.take_over_from(previous.values);
        const std::vector<double> more = next.run(960);
        values.insert(values.end(), more.begin(), more.end());
    };
    One with(ten, 0.0, lfos, {moved, moving});
    go_on(with, plain);
    CHECK(values.back()
          == Approx(10.0 * (0.2 + 0.2 * sine(40.0, values.size() - 1))
                    * sine(50.0, values.size() - 1)).margin(straight));
    One without(ten, 0.0, lfos, {moved});
    go_on(without, with);
    CHECK(values.back() == Approx(2.0 * sine(50.0, values.size() - 1)).margin(straight));
    One again(ten, 0.0, lfos, {moved, moving});
    go_on(again, without);
    One gone(ten, 0.0, lfos, {});
    go_on(gone, again);
    CHECK(values.back() == 0.0);
    // The LFO's own pace, and 4 over 100 frames.
    CHECK(largest_step(values) < 0.1);
}

TEST_CASE("A loop goes on across an edit as if there had been none", "[engine][MOD-15][RT-2]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0), lfo(2, 7.0)};
    const std::vector<ModulationAmount> amounts{offset(1, 1, 0.3, strength_of(2)),
                                                offset(2, 2, 0.2, strength_of(1))};
    One whole(ten, 1.0, lfos, amounts);
    One before(ten, 1.0, lfos, amounts);
    One after(ten, 1.0, lfos, amounts);
    (void)whole.run(512);
    (void)before.run(512);
    after.values.take_over_from(before.values);
    (void)whole.run(700);
    (void)after.run(700);
    for (const std::uint64_t id : {1U, 2U}) {
        REQUIRE(whole.values.modulated(strength_of(id)));
        REQUIRE(after.values.modulated(strength_of(id)));
        CHECK(*after.values.modulated(strength_of(id))
              == Approx(*whole.values.modulated(strength_of(id))).margin(1e-12));
    }
}

TEST_CASE("An LFO plays its waveform, cycle after cycle", "[engine][LFO-2][LFO-4][MOD-1]")
{
    // 480 frames a cycle.
    const Lfo played{.waveform = GENERATE(LfoWaveform::triangle, LfoWaveform::square,
                                          LfoWaveform::random),
                     .rate_hz = 100.0,
                     .shape = 0.25};
    One one(ten, 0.0, {first_lfo(played)}, {offset(1, 1, 0.5)});
    (void)one.run(480); // the Amount comes in
    const std::vector<double> values = one.run(4800);
    for (std::size_t n = 0; n < values.size(); ++n) {
        const std::size_t frame = n % 480;
        if (frame == 0 || frame == 479 || frame == 300) {
            continue; // an edge can fall to either side
        }
        INFO("frame " << n);
        REQUIRE(values[n]
                == Approx(5.0 * lfo_output(played, static_cast<double>(frame) / 480.0,
                                           1 + n / 480, 1))
                       .margin(1e-6));
    }
}

TEST_CASE("A random LFO goes on across an edit as if there had been none",
          "[engine][LFO-2][RT-2]")
{
    const std::vector<Modulator> lfos{
        first_lfo({.waveform = LfoWaveform::random, .rate_hz = 1000.0})};
    One untouched(ten, 0.0, lfos, {offset(1, 1, 0.5)});
    One before(ten, 0.0, lfos, {offset(1, 1, 0.5)});
    (void)untouched.run(1000);
    (void)before.run(1000);
    One after(ten, 0.0, lfos, {offset(1, 1, 0.5)});
    after.values.take_over_from(before.values);
    // But for rounding: the first stretch after an edit is worked out in another way, and some
    // processors round a product and a sum once.
    const std::vector<double> edited = after.run(1000);
    const std::vector<double> expected = untouched.run(1000);
    REQUIRE(edited.size() == expected.size());
    for (std::size_t n = 0; n < edited.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(edited[n] == Approx(expected[n]).epsilon(0.0).margin(1e-12));
    }
}

TEST_CASE("An LFO goes over to another waveform without a step", "[engine][LFO-2][LFO-4][RT-2]")
{
    const Lfo plain{.rate_hz = 1.0};
    Lfo changed = plain;
    SECTION("to a square")
    {
        changed.waveform = LfoWaveform::square;
    }
    SECTION("to steps")
    {
        changed.steps = 2;
    }
    SECTION("to another shape")
    {
        changed.shape = -1.0;
    }
    One before(ten, 0.0, {first_lfo(plain)}, {offset(1, 1, 0.5)});
    const double last = before.run(1500).back();
    One after(ten, 0.0, {first_lfo(changed)}, {offset(1, 1, 0.5)});
    after.values.take_over_from(before.values);
    std::vector<double> moved = after.run(ramp / 2);
    // Another edit on the way, which goes back.
    One back(ten, 0.0, {first_lfo(plain)}, {offset(1, 1, 0.5)});
    back.values.take_over_from(after.values);
    const std::vector<double> returned = back.run(2 * ramp);
    moved.insert(moved.begin(), last);
    moved.insert(moved.end(), returned.begin(), returned.end());
    CHECK(largest_step(moved) < 5.0 * 2.5 / ramp);
    CHECK(returned.back() == Approx(5.0 * sine(1.0, 1500 + ramp / 2 + 2 * ramp - 1)));

    One whole(ten, 0.0, {first_lfo(changed)}, {offset(1, 1, 0.5)});
    whole.values.take_over_from(before.values);
    CHECK(whole.run(ramp + 1).back()
          == Approx(5.0 * lfo_output(changed, (1500.0 + ramp) / 48000.0, 0)).margin(1e-4));
}

TEST_CASE("A Source reaches a Destination as late as the audio does", "[engine][MOD-14]")
{
    const std::size_t late = GENERATE(std::size_t{1}, std::size_t{100}, std::size_t{1000});
    const bool ranged = GENERATE(false, true);
    CAPTURE(late, ranged);
    One one(ten, 1.0, {lfo(1, 50.0)}, {ranged ? range(1, 1, -1.0, 3.0) : offset(1, 1, 0.2)}, late);
    const std::vector<double> values = one.run(4000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        // Until then it rests where it starts.
        const double source = n < late ? 0.0 : sine(50.0, n - late);
        REQUIRE(values[n] == Approx(1.0 + 2.0 * source).margin(1e-6));
    }
}

TEST_CASE("The values are the same however long the blocks are", "[engine][MOD-13][PERF-2]")
{
    // Frames on their own, and blocks that end anywhere in what the Sources remember.
    const std::size_t block = GENERATE(std::size_t{1}, std::size_t{77}, std::size_t{128});
    const std::size_t late = GENERATE(std::size_t{0}, std::size_t{300});
    const double curve = GENERATE(0.0, 0.6);
    const bool unipolar = GENERATE(false, true);
    const bool moved = GENERATE(false, true); // the strength too
    const bool as_volume = GENERATE(false, true);
    CAPTURE(block, late, curve, unipolar, moved, as_volume);
    ModulationAmount amount = offset(1, 1, 0.7);
    amount.curve = curve;
    amount.unipolar = unipolar;
    std::vector<ModulationAmount> amounts{amount, offset(2, 2, -0.2)};
    if (moved) {
        amounts.push_back(offset(3, 2, 0.1, strength_of(1)));
    }
    const std::vector<Modulator> lfos{lfo(1, 50.0), lfo(2, 130.0)};
    const DestinationRange range = as_volume ? DestinationRange::volume() : ten;
    One whole(range, 0.8, lfos, amounts, late);
    One parts(range, 0.8, lfos, amounts, late);
    CHECK(parts.run(3000, block) == whole.run(3000));
}

TEST_CASE("One LFO reaches each Destination in its own time, and the control all at once",
          "[engine][MOD-14][MOD-13]")
{
    DestinationValues values;
    values.add_modulator(lfo(1, 50.0));
    const DestinationValues::Index first = values.add(volume, ten);
    const DestinationValues::Index second = values.add(other_volume, ten);
    values.set_lateness(second, 300);
    values.connect({offset(1, 1, 0.2), offset(2, 1, 0.2, other_volume)});
    values.reserve_block(longest);
    for (std::size_t start = 0; start < 10 * longest; start += longest) {
        const double control = start < 4 * longest ? 0.0 : 1.0;
        values.set_base(first, control);
        values.set_base(second, control);
        values.run(longest, playing, ramp);
        for (std::size_t n = 0; n < longest; ++n) {
            const std::size_t frame = start + n;
            INFO("frame " << frame);
            const double base = std::clamp(
                (static_cast<double>(frame) - 4.0 * longest) / static_cast<double>(ramp), 0.0,
                1.0);
            REQUIRE(values.at(first).at(n) == Approx(base + 2.0 * sine(50.0, frame)).margin(1e-6));
            REQUIRE(values.at(second).at(n)
                    == Approx(base + (frame < 300 ? 0.0 : 2.0 * sine(50.0, frame - 300)))
                           .margin(1e-6));
        }
    }
}

TEST_CASE("What moves an Amount's strength is as late as what the Amount moves",
          "[engine][MOD-14][MOD-7]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0), lfo(2, 3.0), lfo(3, 7.0)};
    // A chain of three.
    const std::vector<ModulationAmount> amounts{offset(3, 3, 0.1, strength_of(2)),
                                                offset(1, 1, 0.2),
                                                offset(2, 2, 0.1, strength_of(1))};
    One early(ten, 0.0, lfos, amounts);
    One late(ten, 0.0, lfos, amounts, 500);
    const std::vector<double> expected = early.run(8000);
    const std::vector<double> values = late.run(8500);
    for (std::size_t n = 0; n < expected.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n + 500] == Approx(expected[n]).margin(straight));
    }
}

TEST_CASE("An LFO's new rate is heard once the audio of that time is there", "[engine][MOD-14][RT-2]")
{
    const std::vector<ModulationAmount> amounts{offset(1, 1, 0.2)};
    const std::size_t late = 400;
    One early(ten, 0.0, {lfo(1, 50.0)}, amounts);
    One behind(ten, 0.0, {lfo(1, 50.0)}, amounts, late);
    std::vector<double> expected = early.run(1000);
    std::vector<double> values = behind.run(1000);
    One early_after(ten, 0.0, {lfo(1, 130.0)}, amounts);
    One behind_after(ten, 0.0, {lfo(1, 130.0)}, amounts, late);
    early_after.values.take_over_from(early.values);
    behind_after.values.take_over_from(behind.values);
    const std::vector<double> more = early_after.run(1000);
    const std::vector<double> more_late = behind_after.run(1000);
    expected.insert(expected.end(), more.begin(), more.end());
    values.insert(values.end(), more_late.begin(), more_late.end());
    for (std::size_t n = late; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n] == Approx(expected[n - late]).margin(1e-6));
    }
}

TEST_CASE("Modulation goes over to a new lateness without a step", "[engine][MOD-14][LAT-2][RT-2]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0), lfo(2, 3.0)};
    const bool ranged = GENERATE(false, true);
    // Earlier, later than what is remembered of the LFO, or not late at all.
    const std::size_t to = GENERATE(std::size_t{0}, std::size_t{100}, std::size_t{740},
                                    std::size_t{3000});
    CAPTURE(ranged, to);
    const std::vector<ModulationAmount> amounts{ranged ? range(1, 1, -2.0, 2.0)
                                                       : offset(1, 1, 0.2),
                                                offset(2, 2, 0.1, strength_of(1))};
    One before(ten, 0.0, lfos, amounts, 500);
    std::vector<double> values = before.run(1000);
    One after(ten, 0.0, lfos, amounts, to);
    after.values.take_over_from(before.values);
    const std::vector<double> rest = after.run(8000);
    values.insert(values.end(), rest.begin(), rest.end());
    CHECK(largest_step(values) < 0.08); // 4 over 100 frames, and the LFO's own pace

    One whole(ten, 0.0, lfos, amounts, to);
    const std::vector<double> expected = whole.run(values.size());
    for (std::size_t n = 1000 + ramp + to; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n] == Approx(expected[n]).margin(1e-6));
    }
}

namespace {

// One Destination, and the same one read later.
struct Twice {
    DestinationValues values;
    DestinationValues::Index first = 0;
    DestinationValues::Index again = 0;

    // Without `later`, it is read only once.
    Twice(double base, const std::vector<Modulator>& lfos, const std::vector<ModulationAmount>& amounts,
          std::size_t lateness, std::optional<std::size_t> later, std::uint64_t reading = 7)
    {
        for (const Modulator& modulator : lfos) {
            values.add_modulator(modulator);
        }
        first = again = values.add(volume, ten);
        (void)values.add(other_volume, ten);
        values.set_lateness(first, lateness);
        if (later) {
            again = values.add_reading(first, reading);
            values.set_lateness(again, *later);
        }
        values.connect(amounts);
        values.reserve_block(longest);
        values.set_base(first, base);
    }

    struct Heard {
        std::vector<double> first;
        std::vector<double> again;
    };
    Heard run(std::size_t frames)
    {
        Heard heard;
        for (std::size_t done = 0; done < frames; done += longest) {
            const std::size_t count = std::min(longest, frames - done);
            values.run(count, playing, ramp);
            for (std::size_t n = 0; n < count; ++n) {
                heard.first.push_back(values.at(first).at(n));
                heard.again.push_back(values.at(again).at(n));
            }
        }
        return heard;
    }
};

} // namespace

TEST_CASE("A Destination can be read at several latenesses, each as if it were alone",
          "[engine][MOD-14][LAT-4]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0), lfo(2, 3.0), lfo(3, 7.0)};
    // What moves it has a strength that moves, and so has that.
    const std::vector<ModulationAmount> amounts{offset(3, 3, 0.1, strength_of(2)),
                                                offset(1, 1, 0.2),
                                                range(4, 3, 2.0, 8.0),
                                                offset(2, 2, 0.1, strength_of(1)),
                                                offset(5, 2, 0.3, other_volume)};
    const std::size_t late = GENERATE(std::size_t{0}, std::size_t{300});
    const std::size_t later = GENERATE(std::size_t{0}, std::size_t{500});
    CAPTURE(late, later);
    Twice both(3.0, lfos, amounts, late, later);
    Twice one(3.0, lfos, amounts, late, std::nullopt);
    Twice other(3.0, lfos, amounts, later, std::nullopt);
    for (const double base : {3.0, 5.0}) {
        for (Twice* const values : {&both, &one, &other}) {
            values->values.set_base(values->first, base);
        }
        const Twice::Heard heard = both.run(3000);
        CHECK(heard.first == one.run(3000).first);
        CHECK(heard.again == other.run(3000).first);
        // What is shown is the Destination's own.
        CHECK(both.values.modulated(volume) == heard.first.back());
        CHECK(both.values.last(both.again) == heard.again.back());
    }
}

TEST_CASE("A further reading of a Destination goes on across an edit", "[engine][LAT-4][RT-2]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0), lfo(2, 3.0)};
    const std::vector<ModulationAmount> amounts{offset(1, 1, 0.2),
                                                offset(2, 2, 0.1, strength_of(1))};
    const std::size_t to = GENERATE(std::size_t{100}, std::size_t{500}, std::size_t{900});
    CAPTURE(to);
    Twice before(3.0, lfos, amounts, 0, 500);
    std::vector<double> heard = before.run(2000).again;
    Twice whole(3.0, lfos, amounts, 0, to);
    const std::vector<double> expected = whole.run(6000).again;

    Twice after(3.0, lfos, amounts, 0, to);
    after.values.take_over_from(before.values);
    const std::vector<double> more = after.run(4000).again;
    heard.insert(heard.end(), more.begin(), more.end());
    CHECK(largest_step(heard) < 0.08);
    for (std::size_t n = to == 500 ? 0 : 2000 + ramp + to; n < heard.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(heard[n] == Approx(expected[n]).margin(1e-6));
    }
}

TEST_CASE("A new reading of a Destination goes on from the Destination itself",
          "[engine][LAT-4][RT-2]")
{
    const std::vector<Modulator> lfos{lfo(1, 50.0)};
    const std::vector<ModulationAmount> amounts{offset(1, 1, 0.2)};
    // There was none, or another one than this.
    const bool other = GENERATE(false, true);
    Twice before(3.0, lfos, amounts, 0, other ? std::optional<std::size_t>(400) : std::nullopt, 8);
    std::vector<double> heard = before.run(2000).first;
    Twice after(3.0, lfos, amounts, 0, 500);
    after.values.take_over_from(before.values);
    const std::vector<double> more = after.run(2000).again;
    heard.insert(heard.end(), more.begin(), more.end());
    CHECK(largest_step(heard) < 0.08);
}

namespace {

const VoiceSource gate{.device = DeviceId{7}, .voice = 1, .output = VoiceOutput::gate};
const VoiceSource pitch{.device = DeviceId{7}, .voice = 1, .output = VoiceOutput::pitch};

ModulationAmount from(const VoiceSource& source, ModulationAmount amount)
{
    amount.source = source;
    return amount;
}

// One Destination and one Source that is handed its output.
struct Given {
    DestinationValues values;
    DestinationValues::SourceIndex source;
    DestinationValues::Index index;

    explicit Given(const ModulationAmount& amount, std::size_t lateness = 0)
        : source(values.add_source(amount.source)), index(values.add(volume, ten))
    {
        values.set_lateness(index, lateness);
        values.connect({amount});
        values.reserve_block(longest);
    }

    // The values of as many frames as `output` has; or of `frames` with none given.
    std::vector<double> run(const std::vector<double>& output)
    {
        values.set_output(source, output.data());
        return run(output.size());
    }
    std::vector<double> run(std::size_t frames)
    {
        values.run(frames, playing, ramp);
        std::vector<double> all;
        for (std::size_t n = 0; n < frames; ++n) {
            all.push_back(values.at(index).at(n));
        }
        return all;
    }
};

} // namespace

TEST_CASE("A Source can be handed its output, and stays where it was without any",
          "[engine][CV-17][MOD-13]")
{
    Given one(from(pitch, offset(1, 0, 0.5)));
    (void)one.run(std::vector<double>(longest, 0.0)); // the Amount comes in
    const std::vector<double> moved = one.run({0.0, 1.0, -1.0, 0.25});
    CHECK(moved[0] == Approx(0.0).margin(1e-12));
    CHECK(moved[1] == Approx(5.0));
    CHECK(moved[2] == Approx(-5.0));
    CHECK(moved[3] == Approx(1.25));
    for (const double value : one.run(std::size_t{10})) {
        CHECK(value == Approx(1.25));
    }

    // Also when an edit came in between, even two with no block run.
    Given once(from(pitch, offset(1, 0, 0.5)));
    once.values.take_over_from(one.values);
    Given twice(from(pitch, offset(1, 0, 0.5)));
    twice.values.take_over_from(once.values);
    for (const double value : twice.run(std::size_t{10})) {
        CHECK(value == Approx(1.25));
    }
}

TEST_CASE("A unipolar Source goes one way as it is", "[engine][CV-17][MOD-2][MOD-3][MOD-16]")
{
    // The switch does nothing to it, and a Range mapping takes it from end to end.
    ModulationAmount amount = from(gate, offset(1, 0, 0.5));
    double low = 0.0;
    double high = 5.0;
    SECTION("an Offset") {}
    SECTION("an Offset with the switch on")
    {
        amount.unipolar = true;
    }
    SECTION("a Range mapping")
    {
        amount = from(gate, range(1, 0, -4.0, 3.0));
        low = -4.0;
        high = 3.0;
    }
    Given one(amount);
    (void)one.run(std::vector<double>(longest, 0.0));
    const std::vector<double> moved = one.run({0.0, 1.0, 0.5, 0.0});
    CHECK(moved[0] == Approx(low).margin(1e-12));
    CHECK(moved[1] == Approx(high));
    CHECK(moved[2] == Approx(0.5 * (low + high)));
    CHECK(moved[3] == Approx(low).margin(1e-12));
}

TEST_CASE("A Source that is handed its output reaches a Destination as late as the audio",
          "[engine][CV-17][MOD-14][RT-2]")
{
    constexpr std::size_t late = 30;
    Given one(from(gate, offset(1, 0, 0.5)), late);
    (void)one.run(std::vector<double>(longest, 0.0));
    std::vector<double> step(20, 1.0);
    step[0] = 0.0; // it goes up on the second frame
    for (const double value : one.run(step)) {
        CHECK(value == Approx(0.0).margin(1e-12));
    }
    // Across an edit too.
    Given next(from(gate, offset(1, 0, 0.5)), late);
    next.values.take_over_from(one.values);
    const std::vector<double> after = next.run(std::vector<double>(20, 1.0));
    for (std::size_t n = 0; n < after.size(); ++n) {
        INFO("frame " << n);
        CHECK(after[n] == Approx(n < 11 ? 0.0 : 5.0).margin(1e-12));
    }
}

TEST_CASE("A logarithmic Destination runs evenly in octaves",
          "[engine][FX-2][MOD-2][MOD-13]")
{
    const DestinationRange octaves{.min = 50.0,
                                   .max = 1000.0,
                                   .curve = DestinationRange::Curve::logarithmic};
    CHECK(octaves.travel_of(50.0) == 0.0);
    CHECK(octaves.travel_of(1000.0) == 1.0);
    CHECK(octaves.travel_of(100.0) == Approx(std::log(2.0) / std::log(20.0)));
    CHECK(octaves.value_at(0.0) == 50.0);
    CHECK(octaves.value_at(1.0) == 1000.0);
    CHECK(octaves.value_at(0.5) == Approx(std::sqrt(50.0 * 1000.0)));
    CHECK(octaves.travel_of(octaves.value_at(0.3)) == Approx(0.3));
    CHECK(octaves.travel_of_setting(250.0) == Approx(std::log(5.0) / std::log(20.0)));
    CHECK(octaves.setting_at(octaves.travel_of_setting(250.0)) == Approx(250.0));
    CHECK(octaves.travel_of_setting(octaves.setting_at(0.4)) == Approx(0.4));

    // An LFO offsets it on the travel, so equal LFO steps make equal ratios.
    One one(octaves, 250.0, {lfo(1, 50.0)}, {offset(1, 1, 0.3)});
    const double base = octaves.travel_of_setting(250.0);
    const std::vector<double> values = one.run(2000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n] == Approx(50.0 * std::pow(20.0, base + 0.3 * sine(50.0, n)))
                                   .margin(1e-6));
    }
}

TEST_CASE("A setting of the document is found on the travel and back",
          "[engine][MOD-3][MIX-8][SEND-3]")
{
    const DestinationRange fader = DestinationRange::volume();
    CHECK(fader.travel_of_setting(-6.0) == Approx(volume_travel(-6.0)));
    CHECK(fader.setting_at(fader.travel_of_setting(-6.0)) == Approx(-6.0));
    CHECK(fader.setting_at(0.0) == -std::numeric_limits<double>::infinity());
    CHECK(fader.setting_at(1.0) == Approx(6.0));
    const DestinationRange send = DestinationRange::send_level();
    CHECK(send.setting_at(1.0) == 0.0);
    CHECK(send.setting_at(0.0) == -std::numeric_limits<double>::infinity());
    CHECK(send.travel_of_setting(0.0) == 1.0);
    CHECK(send.setting_at(0.5) == Approx(gain_to_db(0.125)));
    CHECK(send.travel_of_setting(gain_to_db(0.125)) == Approx(0.5));
    const DestinationRange level = DestinationRange::cv_level(10.0);
    CHECK(level.travel_of_setting(5.0) == Approx(0.75));
    CHECK(level.setting_at(0.25) == Approx(-5.0));
}

TEST_CASE("A logarithmic range moves evenly in ratio", "[engine][FX-2][DLY-1][DLY-5]")
{
    constexpr DestinationRange range{
        .min = 20.0, .max = 20000.0, .curve = DestinationRange::Curve::logarithmic};
    CHECK(range.value_at(0.0) == 20.0);
    CHECK(range.value_at(0.25) == Approx(20.0 * std::pow(1000.0, 0.25)).margin(1e-6));
    CHECK(range.value_at(0.5) == Approx(std::sqrt(20.0 * 20000.0)).margin(1e-6));
    CHECK(range.value_at(1.0) == 20000.0);
    CHECK(range.travel_of(200.0) == Approx(1.0 / 3.0).margin(1e-12));
    CHECK(range.travel_of(range.value_at(0.37)) == Approx(0.37).margin(1e-12));
    CHECK(range.setting_at(range.travel_of_setting(440.0)) == Approx(440.0).margin(1e-6));

    // An LFO's offset moves it evenly in octaves.
    DestinationValues values;
    const ModulationDestination destination = volume;
    const Lfo lfo_ramp{.waveform = LfoWaveform::ramp_up,
                       .rate_hz = 1.0};
    values.add_modulator(first_lfo(lfo_ramp));
    const DestinationValues::Index index = values.add(destination, range);
    const ModulationTime time{.seconds_per_frame = 1.0 / 4000.0};
    values.connect({{.id = AmountId{1},
                     .source = ModulatorId{1},
                     .destination = destination,
                     .strength = 0.5}});
    values.reserve_block(3601, 4000.0);
    values.set_base(index, std::sqrt(20.0 * 20000.0));
    values.run(3601, time, 100);
    const DestinationBlock block = values.at(index);
    const double quarter = block.at(1000);
    const double half = block.at(2000);
    const double three_quarter = block.at(3000);
    CHECK(half / quarter == Approx(three_quarter / half).margin(1e-6));
    CHECK(quarter == Approx(20.0 * std::pow(1000.0, 0.25)).margin(1e-6));
    CHECK(half == Approx(std::sqrt(20.0 * 20000.0)).margin(1e-6));

    // The delay's logarithmic settings ask for that curve.
    const EffectType& delay = effect_type(EffectKind::delay);
    CHECK(delay.settings[DelaySetting::left_time].range().curve
          == DestinationRange::Curve::logarithmic);
    CHECK(delay.settings[DelaySetting::low_cut_frequency].range().curve
          == DestinationRange::Curve::logarithmic);
    CHECK(delay.settings[DelaySetting::offset].range().curve
          == DestinationRange::Curve::linear);
}

TEST_CASE("A cubic range starts at 0 and reaches its maximum at the top",
          "[engine][MOD-1][FX-2]")
{
    const DestinationRange range{.min = 0.0,
                                 .max = 5000.0,
                                 .curve = DestinationRange::Curve::cubic};
    CHECK(range.value_at(0.0) == 0.0);
    CHECK(range.value_at(1.0) == Approx(5000.0));
    CHECK(range.value_at(0.5) == Approx(625.0));
    for (const double travel : {0.0, 0.1, 0.25, 0.5, 0.9, 1.0}) {
        INFO("travel " << travel);
        CHECK(range.travel_of(range.value_at(travel)) == Approx(travel).margin(1e-12));
    }
    CHECK(range.travel_of_setting(0.0) == 0.0);
    CHECK(range.travel_of_setting(5000.0) == Approx(1.0));
    CHECK(range.setting_at(0.5) == Approx(625.0));
}

TEST_CASE("A Modulator's Level scales its output and Bias shifts it, within its range",
          "[engine][LFO-6][MOD-20][TOOL-1]")
{
    const double level = GENERATE(0.0, 0.5, 1.0);
    const double bias = GENERATE(0.0, 0.25, -1.0);
    CAPTURE(level, bias);
    Modulator modulator = lfo(1, 50.0);
    modulator.level = level;
    modulator.bias = bias;
    One one(ten, 0.0, {modulator}, {offset(1, 1, 0.5)});
    const std::vector<double> values = one.run(2000);
    for (std::size_t n = 0; n < values.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(values[n]
                == Approx(5.0 * std::clamp(level * sine(50.0, n) + bias, -1.0, 1.0))
                       .margin(1e-6));
    }
}

TEST_CASE("A Modulator switched off fades its Amounts away without a step",
          "[engine][MOD-17][RT-2]")
{
    const bool ranged = GENERATE(false, true);
    CAPTURE(ranged);
    const ModulationAmount amount = ranged ? range(1, 1, -4.0, 4.0) : offset(1, 1, 0.5);
    Modulator on = lfo(1, 50.0);
    Modulator off = on;
    off.on = false;
    One before(ten, 1.0, {on}, {amount});
    std::vector<double> values{before.run(1100).back()};
    CHECK(values.front() != Approx(1.0).margin(0.01)); // it moves
    One after(ten, 1.0, {off}, {amount});
    after.values.take_over_from(before.values);
    const std::vector<double> fading = after.run(ramp);
    values.insert(values.end(), fading.begin(), fading.end());
    // No more of a step than the LFO makes by itself, at its fastest.
    CHECK(largest_step(values) < 2.0 * 5.0 * 2.0 * std::numbers::pi * 50.0 * frame_seconds);
    // Then it adds nothing: a Range mapping leaves the control's value.
    const std::vector<double> rest = after.run(500);
    CHECK(std::ranges::all_of(rest, [](double value) { return value == Approx(1.0).margin(1e-12); }));

    // Switched on again, it comes back where it would have been.
    One again(ten, 1.0, {on}, {amount});
    again.values.take_over_from(after.values);
    (void)again.run(ramp);
    One untouched(ten, 1.0, {on}, {amount});
    const std::vector<double> expected = untouched.run(1100 + 2 * ramp + 500 + 200);
    const std::vector<double> back = again.run(200);
    CHECK(back.back() == Approx(expected.back()).margin(1e-6));
}

TEST_CASE("One LFO moves another's rate", "[engine][MOD-19][LFO-3]")
{
    // The first puts out +1 throughout, which takes the second's rate up.
    Modulator steady = lfo(1, 50.0);
    steady.level = 0.0;
    steady.bias = 1.0;
    const Modulator moved = lfo(2, 1.0);
    const ModulationDestination rate =
        ModulatorSettingDestination{.modulator = ModulatorId{2}, .setting = LfoSetting::rate};
    One one(ten, 0.0, {steady, moved},
            {offset(1, 1, 0.25, rate), offset(2, 2, 1.0)});
    (void)one.run(4800);
    const std::optional<double> hertz = one.values.modulated_setting(rate);
    REQUIRE(hertz);
    CHECK(*hertz > 2.0);
    CHECK(*hertz < Lfo::max_rate_hz);

    // Its output goes round at that rate: count its rises through 0 in a second.
    const std::vector<double> values = one.run(48000);
    int rises = 0;
    for (std::size_t n = 1; n < values.size(); ++n) {
        rises += values[n - 1] < 0.0 && values[n] >= 0.0 ? 1 : 0;
    }
    CHECK(std::abs(rises - *hertz) <= 1.0);

    // Without the Amount it is back at its own.
    One alone(ten, 0.0, {steady, moved}, {offset(2, 2, 1.0)});
    CHECK_FALSE(alone.values.modulated_setting(rate));
}

TEST_CASE("What only a hand moves rests while none does, and is there at once when one comes",
          "[engine][MOD-24][MAP-10][PERF-21]")
{
    const auto by_hand = [](double base) {
        auto one = std::make_unique<One>(ten, base, std::vector<Modulator>{},
                                         std::vector<ModulationAmount>{});
        one->values.set_by_hand(volume);
        one->values.connect({});
        one->values.reserve_block(longest);
        one->values.set_base(one->index, base);
        return one;
    };
    const auto one = by_hand(0.0);
    (void)one->run(10 * longest);
    REQUIRE(one->values.rests(one->index));
    CHECK(one->values.at(one->index).steady);

    SECTION("a hand, on its frame")
    {
        one->values.take_over_at(one->index, 0.8, 100);
        CHECK_FALSE(one->values.rests(one->index));
        const std::vector<double> moved = one->run(2 * longest);
        CHECK(std::ranges::all_of(std::span(moved).first(101),
                                  [](double value) { return std::abs(value) < 1e-9; }));
        CHECK(moved[100 + ramp / 2] == Approx(1.5).margin(0.05));
        CHECK(moved.back() == Approx(3.0));
        (void)one->run(10 * longest);
        CHECK_FALSE(one->values.rests(one->index)); // it is held there
        CHECK(one->values.at(one->index).at(0) == Approx(3.0));

        one->values.release(volume, ramp);
        const std::vector<double> back = one->run(4 * longest);
        CHECK(largest_step(back) < 0.05);
        CHECK(back.back() == 0.0);
        CHECK(one->values.rests(one->index));
    }
    SECTION("its control")
    {
        one->values.set_base(one->index, 2.0);
        const std::vector<double> turned = one->run(4 * longest);
        CHECK(largest_step(turned) < 0.05);
        CHECK(turned.back() == 2.0);
        CHECK(one->values.rests(one->index));
        // A hand comes in from there.
        one->values.take_over_at(one->index, 0.8, 0);
        const std::vector<double> moved = one->run(2 * longest);
        CHECK(moved.front() == Approx(2.0).margin(0.05));
        CHECK(moved.back() == Approx(3.0));
    }
    SECTION("a hand after an edit")
    {
        const auto next = by_hand(0.0);
        next->values.take_over_from(one->values);
        next->values.take_over_at(next->index, 0.8, 0);
        const std::vector<double> moved = next->run(2 * longest);
        CHECK(largest_step(moved) < 0.05);
        CHECK(moved.back() == Approx(3.0));
    }
    SECTION("an LFO after an edit")
    {
        One next(ten, 0.0, {lfo(1, 5.0)}, {offset(1, 1, 0.5)});
        next.values.take_over_from(one->values);
        const std::vector<double> moved = next.run(48000);
        CHECK(*std::ranges::max_element(moved) == Approx(5.0).margin(0.1));
    }
}
