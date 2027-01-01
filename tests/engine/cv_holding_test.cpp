// SPDX-License-Identifier: AGPL-3.0-or-later

// Noise, Hold, Slew and the Quantizer, and the random notes that they make together.

#include "cv_patches.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/tuning.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/hold.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/noise.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/quantizer.hpp>
#include <evenflow/engine/slew.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <numbers>
#include <span>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;
using evenflow::test::set_midi_outputs;

namespace {

constexpr std::array<std::size_t, 3> mixed{64, 1, 100};
constexpr std::array<std::size_t, 1> large{512};

std::vector<double> frames_of(CvGraph& graph, std::size_t of, std::size_t output,
                              std::size_t frames, std::span<const std::size_t> blocks = mixed)
{
    std::vector<double> all(frames);
    std::size_t at = 0;
    for (std::size_t n = 0; at < frames; ++n) {
        const std::size_t block = std::min(blocks[n % blocks.size()], frames - at);
        graph.run(block, static_cast<std::int64_t>(at));
        graph.read(of, output, std::span{all}.subspan(at, block));
        at += block;
    }
    return all;
}

void join_to(Built& built, std::size_t from, std::size_t to, std::size_t input,
             std::size_t output = 0)
{
    built.join(from, to);
    built.patch.cables.back().input = input;
    built.patch.cables.back().output = output;
}

// Goes to each value on its frame.
class Steps final : public CvModule {
public:
    struct Step {
        std::int64_t frame = 0;
        double volts = 0.0;
    };
    explicit Steps(std::vector<Step> steps) : steps_(std::move(steps)) {}
    [[nodiscard]] CvPorts ports() const noexcept override { return {.outputs = one_output}; }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        while (next_ < steps_.size() && steps_[next_].frame <= stretch.frame()) {
            volts_ = steps_[next_++].volts;
        }
        stretch.out(0, volts_);
        stretch.rest();
    }
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        return next_ < steps_.size() ? steps_[next_].frame : never;
    }

private:
    std::vector<Step> steps_;
    std::size_t next_ = 0;
    double volts_ = 0.0;
};

} // namespace

TEST_CASE("Noise has another value on every frame, each as likely, and the same each time",
          "[engine][cv][TOOL-60][TOOL-7]")
{
    const auto noise = [](std::uint64_t seed, std::span<const std::size_t> blocks,
                          int sequence = 0) {
        Built built;
        built.add_tool(Noise{.sequence = sequence}, seed);
        const auto graph = built.graph(512);
        return frames_of(*graph, 0, 0, 20'000, blocks);
    };
    const std::vector<double> all = noise(3, large);
    CHECK(noise(3, mixed) == all);
    CHECK(noise(4, large) != all);
    CHECK(noise(3, large, 1) != all);
    std::array<std::size_t, 10> parts{};
    std::size_t same = 0;
    for (std::size_t n = 0; n < all.size(); ++n) {
        REQUIRE(std::abs(all[n]) <= 5.0);
        ++parts[std::min<std::size_t>(9, static_cast<std::size_t>(all[n] + 5.0))];
        same += n > 0 && all[n] == all[n - 1] ? 1U : 0U;
    }
    CHECK(same == 0);
    for (const std::size_t part : parts) {
        CHECK(std::abs(static_cast<double>(part) / 20'000.0 - 0.1) < 0.01);
    }
}

TEST_CASE("The color of noise says how strong it is by the frequency",
          "[engine][cv][TOOL-60][TOOL-7]")
{
    constexpr std::size_t frames = 1U << 18U;
    // The power around a frequency, over many pieces.
    const auto power = [](const std::vector<double>& of, double hz) {
        constexpr std::size_t piece = 4096;
        double sum = 0.0;
        for (std::size_t from = 0; from + piece <= of.size(); from += piece) {
            double real = 0.0;
            double imaginary = 0.0;
            for (std::size_t n = 0; n < piece; ++n) {
                const double at = 2.0 * std::numbers::pi * static_cast<double>(n);
                const double window = 0.5 - 0.5 * std::cos(at / piece);
                const double turned = at * hz / 48000.0;
                real += window * of[from + n] * std::cos(turned);
                imaginary += window * of[from + n] * std::sin(turned);
            }
            sum += real * real + imaginary * imaginary;
        }
        return 10.0 * std::log10(sum);
    };
    struct Row {
        NoiseColour colour;
        double an_octave; // in decibels
    };
    constexpr std::array<Row, 4> table{{{NoiseColour::white, 0.0},
                                        {NoiseColour::pink, -3.0},
                                        {NoiseColour::brown, -6.0},
                                        {NoiseColour::blue, 3.0}}};
    for (const Row& row : table) {
        CAPTURE(static_cast<int>(row.colour));
        const auto noise = [&](std::size_t count, std::span<const std::size_t> blocks) {
            Built built;
            built.add_tool(Noise{.colour = row.colour}, 7);
            return frames_of(*built.graph(512), 0, 0, count, blocks);
        };
        const std::vector<double> all = noise(frames, large);
        // Over five octaves.
        const double slope = (power(all, 6400.0) - power(all, 200.0)) / 5.0;
        CHECK(std::abs(slope - row.an_octave) < 0.8);
        std::size_t cut_off = 0;
        double squares = 0.0;
        for (const double volts : all) {
            REQUIRE(std::abs(volts) <= 5.0);
            cut_off += std::abs(volts) == 5.0 ? 1U : 0U;
            squares += volts * volts;
        }
        CHECK(static_cast<double>(cut_off) / frames < 0.01);
        CHECK(std::sqrt(squares / frames) > 0.8); // and yet it moves things
        const std::vector<double> again = noise(5000, mixed);
        CHECK(std::ranges::equal(again, std::span{all}.first(5000)));
    }
}

TEST_CASE("Hold takes the value on the frame of the gate, whatever the buffer",
          "[engine][cv][TOOL-19][TOOL-39]")
{
    // From gates closer together than the points too: noise has a new value for each.
    const std::vector<std::int64_t> gates{5, 12, 19, 101, 333, 1000, 1003};
    const auto run = [&](std::span<const std::size_t> blocks) {
        Built built;
        built.add_tool(Noise{});
        built.add<Gates>({}, gates, 2);
        built.add_tool(Hold{});
        join_to(built, 0, 2, Hold::signal);
        join_to(built, 1, 2, Hold::gates);
        const auto graph = built.graph(512);
        return frames_of(*graph, 2, 0, 2000, blocks);
    };
    const std::vector<double> out = run(large);
    CHECK(run(mixed) == out);
    Built alone;
    alone.add_tool(Noise{});
    const std::vector<double> noise = frames_of(*alone.graph(512), 0, 0, 2000, large);
    double held = 0.0;
    std::size_t next = 0;
    for (std::size_t n = 0; n < out.size(); ++n) {
        if (next < gates.size() && static_cast<std::size_t>(gates[next]) == n) {
            held = noise[n];
            ++next;
        }
        INFO(n);
        REQUIRE(out[n] == held);
    }
}

TEST_CASE("Hold in the mode Track follows while the gate is on, and keeps the last value",
          "[engine][cv][TOOL-19]")
{
    Built built;
    built.add<Saw>({}, 5000, 0.001);
    built.add<Gates>({}, std::vector<std::int64_t>{100, 700}, 205);
    built.add_tool(Hold{.mode = HoldMode::track});
    join_to(built, 0, 2, Hold::signal);
    join_to(built, 1, 2, Hold::gates);
    const auto graph = built.graph(512);
    const std::vector<double> out = frames_of(*graph, 2, 0, 1000);
    for (std::size_t n = 0; n < out.size(); ++n) {
        const std::size_t at = n < 100 ? 0 : n < 305 ? n : n < 700 ? 305 : n < 905 ? n : 905;
        INFO(n);
        REQUIRE_THAT(out[n], WithinAbs(0.001 * static_cast<double>(at), 1e-9));
    }

    // What jumps on the frame that the gate goes off is not taken any more.
    Built sudden;
    sudden.add<Steps>({}, std::vector<Steps::Step>{{0, 1.0}, {305, 4.0}});
    sudden.add<Gates>({}, std::vector<std::int64_t>{100}, 205);
    sudden.add_tool(Hold{.mode = HoldMode::track});
    join_to(sudden, 0, 2, Hold::signal);
    join_to(sudden, 1, 2, Hold::gates);
    const std::vector<double> kept = frames_of(*sudden.graph(512), 2, 0, 400);
    CHECK(kept[304] == 1.0);
    CHECK(kept[399] == 1.0);
}

TEST_CASE("With nothing at its input Hold takes random values, and glides to them",
          "[engine][cv][TOOL-20][TOOL-7]")
{
    std::vector<std::int64_t> gates;
    for (std::int64_t n = 0; n < 100; ++n) {
        gates.push_back(10 + n * 1000);
    }
    const auto run = [&](const Hold& hold, std::uint64_t seed = 1) {
        Built built;
        built.add<Gates>({}, gates, 500);
        built.add_tool(hold, seed);
        join_to(built, 0, 1, Hold::gates);
        const auto graph = built.graph(512);
        return frames_of(*graph, 1, 0, 100'000, large);
    };
    const std::vector<double> out = run({});
    CHECK(run({}) == out);
    CHECK(run({}, 2) != out);
    CHECK(run({.sequence = 1}) != out);
    std::set<double> values;
    double sum = 0.0;
    for (std::size_t n = 0; n < 100; ++n) {
        const double value = out[10 + n * 1000];
        CHECK(std::abs(value) <= 5.0);
        CHECK(out[1009 + n * 1000 - (n == 99 ? 100 : 0)] == value);
        values.insert(value);
        sum += value;
    }
    CHECK(values.size() == 100);
    CHECK(std::abs(sum / 100.0) < 1.0);

    // Over in 10 ms, in a straight line.
    const std::vector<double> glides = run({.glide_s = 0.01});
    for (const std::size_t gate : {1U, 50U}) {
        const std::size_t frame = 10 + gate * 1000;
        const double from = out[frame - 1];
        const double to = out[frame];
        for (std::size_t n = 0; n < 1000; ++n) {
            INFO(gate << ' ' << n);
            const double part = std::min(1.0, static_cast<double>(n) / 480.0);
            REQUIRE_THAT(glides[frame + n], WithinAbs(from + (to - from) * part, 1e-3));
        }
    }
}

TEST_CASE("A Slew goes no faster than its rise and fall allow", "[engine][cv][TOOL-11]")
{
    // 10 V in 0.1 s up, which is 4,800 frames, and in 0.05 s down.
    Built built;
    built.add<Steps>({}, std::vector<Steps::Step>{{0, 0.0}, {101, 5.0}, {4000, -5.0}});
    built.add_tool(Slew{.rise_s = 0.1, .fall_s = 0.05});
    built.join(0, 1);
    const std::vector<double> out = frames_of(*built.graph(512), 1, 0, 8000);
    for (std::size_t n = 0; n < out.size(); ++n) {
        const double at = static_cast<double>(n);
        const double expected = n < 101    ? 0.0
                                : n < 4000 ? std::min(5.0, (at - 101.0) / 480.0)
                                           : std::max(-5.0, 5.0 - (at - 4000.0) / 240.0);
        INFO(n);
        REQUIRE_THAT(out[n], WithinAbs(expected, 0.005));
    }

    // What is slow enough goes through as it is, and what is too fast is followed at its rate
    // and caught up with where it turns.
    Built slopes;
    slopes.add<Saw>({}, 4800, 0.001);
    slopes.add_tool(Slew{.rise_s = 0.1, .fall_s = 0.1});
    slopes.add_tool(Slew{.rise_s = 0.4, .fall_s = 0.4});
    slopes.join(0, 1);
    slopes.join(0, 2);
    const auto graph = slopes.graph(512);
    std::vector<double> slow(4800);
    std::vector<double> fast(4800);
    for (std::size_t at = 0; at < 4800; at += 480) {
        graph->run(480, static_cast<std::int64_t>(at));
        graph->read(1, 0, std::span{slow}.subspan(at, 480));
        graph->read(2, 0, std::span{fast}.subspan(at, 480));
    }
    for (std::size_t n = 0; n < 4800; ++n) {
        INFO(n);
        REQUIRE_THAT(slow[n], WithinAbs(0.001 * static_cast<double>(n), 1e-6));
        REQUIRE_THAT(fast[n], WithinAbs(static_cast<double>(n) / 1920.0, 1e-3));
    }
}

TEST_CASE("The curve of a Slew bends the way and not the time, and at 0 s there is none",
          "[engine][cv][TOOL-11]")
{
    const auto run = [](const Slew& slew) {
        Built built;
        built.add<Steps>({}, std::vector<Steps::Step>{{0, 0.0}, {160, 10.0}, {8000, 2.0}});
        built.add_tool(slew);
        built.join(0, 1);
        return frames_of(*built.graph(512), 1, 0, 16'000);
    };
    const std::vector<double> bends = run({.rise_curve = 0.5, .fall_curve = -0.5});
    for (std::size_t n = 0; n < 4800; n += 16) {
        INFO(n);
        REQUIRE_THAT(bends[160 + n],
                     WithinAbs(10.0 * bent(static_cast<double>(n) / 4800.0, 0.5), 0.02));
    }
    CHECK_THAT(bends[160 + 4801], WithinAbs(10.0, 1e-6));
    CHECK_THAT(bends[8000 + 1920], WithinAbs(10.0 - 8.0 * bent(0.5, -0.5), 0.02));
    CHECK_THAT(bends[8000 + 3841], WithinAbs(2.0, 1e-6));

    const std::vector<double> none = run({.rise_s = 0.0, .fall_s = 0.0});
    CHECK(none[159] == 0.0);
    CHECK(none[160] == 10.0);
    CHECK(none[7999] == 10.0);
    CHECK(none[8000] == 2.0);
}

TEST_CASE("A synced Slew goes by the tempo", "[engine][cv][TOOL-11]")
{
    Built built;
    built.add<Steps>({}, std::vector<Steps::Step>{{0, 0.0}, {160, 10.0}});
    built.add_tool(Slew{.synced = true, .rise_length = {.bars = 0, .note = 4}});
    built.join(0, 1);
    const auto graph = built.graph(30'000);
    // A quarter in 24,000 frames.
    const ModulationTime time{.seconds_per_frame = 1.0 / 48'000.0,
                              .ticks_per_frame =
                                  static_cast<double>(ticks_per_quarter_note) / 24'000.0};
    graph->run(30'000, 0, time);
    CHECK_THAT(graph->at(1, 0, 160 + 12'000), WithinAbs(5.0, 0.01));
    CHECK_THAT(graph->at(1, 0, 160 + 23'000), WithinAbs(10.0 * 23.0 / 24.0, 0.01));
    CHECK_THAT(graph->at(1, 0, 160 + 24'001), WithinAbs(10.0, 1e-6));
}

TEST_CASE("The Quantizer puts out the nearest step of its scale", "[engine][cv][TOOL-12]")
{
    const auto quantized = [](Quantizer quantizer, double volts) {
        quantizer.input = volts;
        Built built;
        built.add_tool(quantizer);
        const auto graph = built.graph();
        graph->run(64, 0);
        return graph->at(0, Quantizer::pitch, 63);
    };
    constexpr double semitone = 1.0 / 12.0;
    const auto scale = [](std::initializer_list<std::size_t> notes, int root = 0) {
        Quantizer quantizer{.root = root, .chosen = {}};
        for (const std::size_t note : notes) {
            quantizer.chosen[note] = true;
        }
        return quantizer;
    };
    const Quantizer major = scale({0, 2, 4, 5, 7, 9, 11});
    struct Row {
        Quantizer quantizer;
        double in;
        double out;
    };
    const std::vector<Row> table{
        {{}, 0.0, 0.0},
        {{}, 0.04, 0.0},
        {{}, 0.045, semitone},
        {{}, -0.045, -semitone},
        {{}, 3.30, 3.0 + 4.0 * semitone},
        {major, 1.4 * semitone, 2.0 * semitone},
        {major, 11.4 * semitone, 11.0 * semitone},
        {major, 11.6 * semitone, 1.0},
        {major, -0.4 * semitone, 0.0},
        {major, -0.6 * semitone, -semitone},
        {major, -1.9 * semitone, -semitone},
        {scale({0}, 9), 0.0, 9.0 * semitone - 1.0}, // A, the only one: 3 below, 9 above
        {scale({0}, 9), 4.0 * semitone, 9.0 * semitone},
        {scale({}), 4.2 * semitone, 4.0 * semitone}, // none chosen is as all
        {{.equal_steps = true, .steps_per_octave = 5}, 0.32, 0.4},
        {{.equal_steps = true, .steps_per_octave = 5}, -0.32, -0.4},
        {{.root = 1, .equal_steps = true, .steps_per_octave = 2}, 0.5, 0.5 + semitone},
        {{.equal_steps = true, .steps_per_octave = 64}, 0.02, 1.0 / 64.0},
    };
    for (const Row& row : table) {
        CAPTURE(row.in, row.out, row.quantizer.root, row.quantizer.equal_steps);
        CHECK_THAT(quantized(row.quantizer, row.in), WithinAbs(row.out, 1e-9));
    }
}

TEST_CASE("The Quantizer can go by the degrees of a tuning", "[engine][cv][SCL-8]")
{
    // Five steps to the octave, a fifth of it each, from key 60 on.
    const Tuning tuning(read_scale_file("Five\n5\n240.\n480.\n720.\n960.\n2/1\n"), std::nullopt);
    const auto quantized = [](const Tuning* by, double volts) {
        const Quantizer quantizer{.input = volts, .by_tuning = true};
        Built built;
        built.add_tool(quantizer, 1, {}, by);
        const auto graph = built.graph();
        graph->run(64, 0);
        return graph->at(0, Quantizer::pitch, 63);
    };
    CHECK_THAT(quantized(&tuning, 0.0), WithinAbs(0.0, 1e-9));
    CHECK_THAT(quantized(&tuning, 0.11), WithinAbs(0.2, 1e-9));
    CHECK_THAT(quantized(&tuning, -0.29), WithinAbs(-0.2, 1e-9));
    CHECK_THAT(quantized(&tuning, 1.5), WithinAbs(1.4, 0.2 + 1e-9));
    // Without a tuning these are the semitones.
    CHECK_THAT(quantized(nullptr, 0.11), WithinAbs(1.0 / 12.0, 1e-9));
}

TEST_CASE("Without a gate the Quantizer strikes one for 5 ms at each new step",
          "[engine][cv][TOOL-12]")
{
    Built built;
    // The third comes before the gate of the second is over.
    built.add<Steps>({}, std::vector<Steps::Step>{
                             {0, 0.0}, {500, 0.02}, {1001, 0.1}, {1101, 0.5}, {3000, 0.49}});
    built.add_tool(Quantizer{});
    built.join(0, 1);
    const auto graph = built.graph(4000);
    graph->run(4000, 0);
    std::vector<double> gate(4000);
    graph->read(1, Quantizer::gate_out, gate);
    for (std::size_t n = 0; n < gate.size(); ++n) {
        INFO(n);
        REQUIRE(gate[n] == (n >= 1001 && n < 1341 ? cv_gate_volts : 0.0));
    }
    std::array<std::size_t, 8> jumps{};
    const std::size_t count = graph->jumps(1, Quantizer::gate_out, jumps);
    CHECK(std::count(jumps.begin(), jumps.begin() + static_cast<std::ptrdiff_t>(count), 1101U)
          >= 1);
    CHECK_THAT(graph->at(1, Quantizer::pitch, 1000), WithinAbs(0.0, 1e-12));
    CHECK_THAT(graph->at(1, Quantizer::pitch, 1001), WithinAbs(1.0 / 12.0, 1e-12));
    CHECK_THAT(graph->at(1, Quantizer::pitch, 1101), WithinAbs(0.5, 1e-12));

    // One that slides takes each on its way, and one that wavers in the middle does not chatter.
    Built slides;
    slides.add<Saw>({}, 100'000, 1.0 / 12.0 / 1000.0);
    slides.add_tool(Quantizer{});
    slides.join(0, 1);
    const std::vector<double> pitch =
        frames_of(*slides.graph(512), 1, Quantizer::pitch, 13'000);
    for (std::size_t n = 0; n < pitch.size(); ++n) {
        const double at = static_cast<double>(n) / 1000.0;
        INFO(n);
        REQUIRE(std::abs(pitch[n] * 12.0 - at) < 0.56);
        REQUIRE_THAT(pitch[n] * 12.0, WithinAbs(std::round(pitch[n] * 12.0), 1e-9));
    }
    std::vector<Steps::Step> wavers;
    for (std::int64_t n = 0; n < 100; ++n) {
        wavers.push_back({n * 20, (0.5 + (n % 2 == 0 ? 0.03 : -0.03)) / 12.0});
    }
    Built middle;
    middle.add<Steps>({}, wavers);
    middle.add_tool(Quantizer{});
    middle.join(0, 1);
    const std::vector<double> calm = frames_of(*middle.graph(512), 1, Quantizer::gate_out, 2000);
    CHECK(std::ranges::count(calm, 0.0) == 2000);
}

TEST_CASE("With a gate the Quantizer takes a new step only as that goes on",
          "[engine][cv][TOOL-12][TOOL-39]")
{
    Built built;
    built.add<Saw>({}, 100'000, 0.001);
    built.add<Gates>({}, std::vector<std::int64_t>{101, 733}, 50);
    built.add_tool(Quantizer{});
    join_to(built, 0, 2, Quantizer::signal);
    join_to(built, 1, 2, Quantizer::gates);
    const auto graph = built.graph(1000);
    graph->run(1000, 0);
    CHECK_THAT(graph->at(2, Quantizer::pitch, 100), WithinAbs(0.0, 1e-12));
    CHECK_THAT(graph->at(2, Quantizer::pitch, 101), WithinAbs(1.0 / 12.0, 1e-12));
    CHECK_THAT(graph->at(2, Quantizer::pitch, 732), WithinAbs(1.0 / 12.0, 1e-12));
    CHECK_THAT(graph->at(2, Quantizer::pitch, 733), WithinAbs(9.0 / 12.0, 1e-12));
    std::vector<double> gate(1000);
    graph->read(2, Quantizer::gate_out, gate);
    for (std::size_t n = 0; n < gate.size(); ++n) {
        INFO(n);
        REQUIRE(gate[n]
                == ((n >= 101 && n < 151) || (n >= 733 && n < 783) ? cv_gate_volts : 0.0));
    }
}

TEST_CASE("Noise, Hold and the Quantizer play random notes of the scale, the same each time",
          "[engine][TOOL-12][TOOL-19][TOOL-60][TOOL-51][TOOL-7]")
{
    const TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_midi_track("Notes");
    project.set_track_midi_output(track, MidiOutputTarget{.port = "Out", .channel = 1});
    const ModulatorId noise = project.add_module(Noise{});
    const ModulatorId hold = project.add_module(Hold{});
    // C minor, five notes of it.
    Quantizer scale{.chosen = {}};
    for (const std::size_t note : {0U, 3U, 5U, 7U, 10U}) {
        scale.chosen[note] = true;
    }
    const ModulatorId quantizer = project.add_module(scale);
    // Eight times a second.
    const ModulatorId clock = project.add_lfo();
    Modulator square = project.modulator(clock);
    square.kind = Lfo{.waveform = LfoWaveform::square, .rate_hz = 8.0};
    project.set_modulator(square);
    const auto patch = [&project](const ModulationSource& from, ModulatorId to, std::size_t input,
                                  double strength = 1.0) {
        (void)project.add_offset(from, ModulatorSettingDestination{to, input}, strength);
    };
    patch(noise, hold, Hold::signal, 0.4); // two octaves up and down
    patch(clock, hold, Hold::gates);
    patch(hold, quantizer, Quantizer::signal);
    patch(clock, quantizer, Quantizer::gates);
    const auto play = [&](NotesJack jack, std::size_t output) {
        (void)project.add_offset(ModuleOutput(quantizer, output),
                                 NotesJackDestination{.to = track, .jack = jack}, 1.0);
    };
    play(NotesJack::pitch, Quantizer::pitch);
    play(NotesJack::gate, Quantizer::gate_out);
    // The same notes by a notes cable.
    const TrackId other = project.add_midi_track("By a cable");
    project.set_track_midi_output(other, MidiOutputTarget{.port = "Other", .channel = 1});
    (void)project.add_notes_cable(quantizer, other);

    const auto heard = [&](std::uint32_t block) {
        Engine engine;
        set_midi_outputs(engine, {{"Out"}, {"Other"}});
        LoopbackDevice device(engine, AudioFormat{.sample_rate = 48'000.0,
                                                  .max_block_frames = block,
                                                  .output_channels = 2,
                                                  .midi_output_ports = 2});
        engine.update(project);
        REQUIRE(engine.transport().play());
        for (std::size_t frame = 0; frame < 480'256; frame += block) {
            device.step(block);
        }
        device.stop();
        const auto& by_cv = device.midi_events(0);
        const auto& by_cable = device.midi_events(1);
        CHECK(std::ranges::equal(by_cv, by_cable, [](const auto& a, const auto& b) {
            return a.frame == b.frame && a.message == b.message;
        }));
        std::vector<int> notes;
        for (const auto& event : by_cv) {
            if (event.message.is_note_on()) {
                notes.push_back(event.message.data1);
            }
        }
        return notes;
    };
    const std::vector<int> notes = heard(512);
    CHECK(notes.size() >= 78);
    CHECK(notes.size() <= 82);
    std::set<int> kinds;
    for (const int note : notes) {
        CAPTURE(note);
        CHECK(std::set<int>{0, 3, 5, 7, 10}.contains(note % 12));
        CHECK(std::abs(note - 60) <= 25);
        kinds.insert(note);
    }
    CHECK(kinds.size() >= 10);
    CHECK(heard(512) == notes);
    CHECK(heard(128) == notes);
}
