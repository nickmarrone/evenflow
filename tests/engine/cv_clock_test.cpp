// SPDX-License-Identifier: AGPL-3.0-or-later

// The transport follows a clock of the modular, and its reset and run (SYNC-17, SYNC-18).

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/hardware_cv_in.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/segments.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
using evenflow::test::set_hardware_inputs;
using evenflow::test::set_midi_inputs;

namespace {

constexpr double rate = 48'000.0;
constexpr std::uint32_t block_frames = 64;
constexpr Tick beat = ticks_per_quarter_note;

// An engine with a clock, a reset and a run of a modular at its inputs.
struct Rig {
    explicit Rig(CvClockSource source, bool loops = false)
    {
        if (loops) {
            project.set_loop_range({.start = 8 * beat, .end = 16 * beat});
            project.set_loops(true);
        }
        set_hardware_inputs(engine, {},
                                   {{.name = "Clock", .channel = 0},
                                    {.name = "Reset", .channel = 1},
                                    {.name = "Run", .channel = 2},
                                    {.name = "Volts", .channel = 3},
                                    {.name = "Gate", .channel = 4}},
                                   std::move(source));
        engine.prepare({.sample_rate = rate,
                        .max_block_frames = block_frames,
                        .input_channels = 5,
                        .output_channels = 2});
        engine.update(project);
    }

    // The gate of an input is on from frame `at`, for 5 ms or so long.
    void gate(std::size_t input, double at, double frames = 240.0)
    {
        gates.push_back({input, std::llround(at), std::llround(at + frames)});
    }
    void run_to(double frame)
    {
        while (static_cast<double>(now) < frame) {
            std::array<std::vector<float>, 5> in;
            in.fill(std::vector<float>(block_frames, 0.0f));
            for (const Gate& each : gates) {
                for (std::int64_t n = std::max(each.from, now);
                     n < std::min(each.to, now + block_frames); ++n) {
                    in[each.input][static_cast<std::size_t>(n - now)] = 0.5f; // 5 V
                }
            }
            std::ranges::fill(in[3], static_cast<float>(volts / 10.0));
            const std::array<const float*, 5> inputs{in[0].data(), in[1].data(), in[2].data(),
                                                     in[3].data(), in[4].data()};
            std::array<std::vector<float>, 2> out;
            out.fill(std::vector<float>(block_frames));
            const std::array<float*, 2> outputs{out[0].data(), out[1].data()};
            engine.process({.inputs = inputs, .outputs = outputs, .frames = block_frames});
            now += block_frames;
            while (const auto problem = engine.pop_problem()) {
                lost += problem->kind == ProblemKind::lost_sync ? 1 : 0;
            }
        }
    }
    [[nodiscard]] bool playing() { return engine.transport().state().playing; }
    // Where the song is, in quarter notes.
    [[nodiscard]] double beats()
    {
        return static_cast<double>(engine.transport().state().tick) / static_cast<double>(beat);
    }

    struct Gate {
        std::size_t input;
        std::int64_t from;
        std::int64_t to;
    };
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    std::vector<Gate> gates;
    double volts = 0.0; // at the fourth input
    std::int64_t now = 0;
    int lost = 0;
};

// Its pulses, one after the other.
struct Clock {
    Rig& rig;
    double at; // the frame of the next one
    int pulses = 4;
    double bpm = 120.0;
    double jitter_ms = 0.0;
    std::mt19937 random{1}; // NOLINT: the same each time

    [[nodiscard]] double period() const { return rate * 60.0 / (bpm * pulses); }
    void send(int count)
    {
        std::uniform_real_distribution<double> off(-jitter_ms, jitter_ms);
        for (int n = 0; n < count; ++n) {
            rig.gate(0, at + off(random) * rate / 1000.0, std::min(240.0, period() / 2.0));
            at += period();
        }
    }
    void send_beats(int count) { send(count * pulses); }
    // To just before the next one.
    void run() const { rig.run_to(at - 100.0); }
    // How far the song is from where it is to be as the next pulse comes, in milliseconds.
    [[nodiscard]] double off_ms(double beats) const
    {
        const double left = (at - static_cast<double>(rig.now)) / rate * bpm / 60.0;
        return (rig.beats() + left - beats) * 60'000.0 / bpm;
    }
};

} // namespace

TEST_CASE("The transport follows a clock of the modular, whatever its pulses", "[engine][SYNC-17]")
{
    const int pulses = GENERATE(1, 2, 4, 8, 12, 24, 48);
    const double bpm = GENERATE(47.0, 120.0, 211.3);
    CAPTURE(pulses, bpm);
    Rig rig({.clock = "Clock", .pulses = pulses, .run = "Run"});
    CHECK(rig.engine.follows_clock());
    Clock clock{.rig = rig, .at = 1000.0, .pulses = pulses, .bpm = bpm};
    clock.send_beats(8);
    clock.run();
    CHECK_FALSE(rig.playing()); // pulses alone start nothing

    // As run goes on it starts with the next pulse, on that.
    rig.gate(2, clock.at - 50.0, 1.0e9);
    clock.send_beats(16);
    clock.run();
    CHECK(rig.playing());
    CHECK(std::abs(clock.off_ms(16.0)) < 0.2);
    CHECK(std::abs(rig.engine.transport().state().tempo.bpm() - bpm) < 0.011);
}

TEST_CASE("A clock of the modular with 1 ms of jitter is followed as steadily as MIDI clock",
          "[engine][SYNC-17][SYNC-11]")
{
    const int pulses = GENERATE(1, 2, 4, 8, 12, 24, 48);
    CAPTURE(pulses);
    Rig rig({.clock = "Clock", .pulses = pulses});
    Clock clock{.rig = rig, .at = 1000.0, .pulses = pulses, .jitter_ms = 1.0};
    clock.send_beats(32);
    clock.run();
    REQUIRE(rig.engine.transport().play());
    double least = 1.0e9;
    double most = 0.0;
    double farthest = 0.0;
    for (int n = 1; n <= 64; ++n) {
        clock.send_beats(1);
        clock.run();
        const double tempo = rig.engine.transport().state().tempo.bpm();
        least = std::min(least, tempo);
        most = std::max(most, tempo);
        farthest = std::max(farthest, std::abs(clock.off_ms(n)));
    }
    CHECK(least > 119.7);
    CHECK(most < 120.3);
    CHECK(farthest < 2.0);
    CHECK(rig.lost == 0);
}

TEST_CASE("A change of the modular's tempo is followed, with few pulses by a jump",
          "[engine][SYNC-17][SYNC-11]")
{
    const int pulses = GENERATE(1, 4, 24);
    const double to = GENERATE(60.0, 70.0, 170.0, 280.0);
    CAPTURE(pulses, to);
    Rig rig({.clock = "Clock", .pulses = pulses});
    Clock clock{.rig = rig, .at = 1000.0, .pulses = pulses};
    clock.send_beats(16);
    clock.run();
    REQUIRE(rig.engine.transport().play());
    clock.send_beats(8);
    clock.run();
    clock.bpm = to;
    clock.send_beats(16);
    clock.run();
    CHECK(std::abs(rig.engine.transport().state().tempo.bpm() - to) < 0.02);
    CHECK(std::abs(clock.off_ms(24.0)) < 1.1);
    CHECK(rig.lost == 0);
}

TEST_CASE("Play waits for the modular's next pulse, and does without if none come",
          "[engine][SYNC-17][SYNC-18]")
{
    Rig rig({.clock = "Clock"});
    REQUIRE(rig.engine.transport().play());
    rig.run_to(200.0);
    CHECK(rig.playing());
    REQUIRE(rig.engine.transport().stop());
    REQUIRE(rig.engine.transport().stop());
    rig.run_to(1000.0);
    CHECK_FALSE(rig.playing());

    Clock clock{.rig = rig, .at = 2000.0};
    clock.send_beats(4);
    clock.run();
    CHECK_FALSE(rig.playing());
    REQUIRE(rig.engine.transport().locate(2 * beat));
    REQUIRE(rig.engine.transport().play());
    const double next = clock.at;
    clock.send(1);
    rig.run_to(next - 70.0);
    CHECK_FALSE(rig.playing());
    clock.run();
    CHECK(rig.playing());
    CHECK(std::abs(clock.off_ms(2.25)) < 0.2);

    // A stop before the pulse takes it back.
    REQUIRE(rig.engine.transport().stop());
    clock.send(1);
    clock.run();
    REQUIRE(rig.engine.transport().play());
    rig.run_to(clock.at - 40.0);
    REQUIRE(rig.engine.transport().stop());
    clock.send(2);
    clock.run();
    CHECK_FALSE(rig.playing());
}

TEST_CASE("The first pulse after a silence starts the transport, if the user allows that",
          "[engine][SYNC-18]")
{
    const int pulses = GENERATE(1, 4, 24);
    const bool allowed = GENERATE(true, false);
    CAPTURE(pulses, allowed);
    Rig rig({.clock = "Clock", .pulses = pulses, .starts = allowed});
    rig.run_to(5000.0);
    CHECK_FALSE(rig.playing());
    Clock clock{.rig = rig, .at = 6000.0, .pulses = pulses, .bpm = 90.0};
    clock.send_beats(8);
    clock.run();
    CHECK(rig.playing() == allowed);
    if (allowed) {
        CHECK(std::abs(clock.off_ms(8.0)) < 1.1);
        // Stopped by the user it stays so while they come.
        REQUIRE(rig.engine.transport().stop());
        clock.send_beats(4);
        clock.run();
        CHECK_FALSE(rig.playing());
        clock.at += 8.0 * rate;
        clock.send_beats(2);
        clock.run();
        CHECK(rig.playing());
    }
}

TEST_CASE("Run starts and stops the transport where it is", "[engine][SYNC-18]")
{
    Rig rig({.clock = "Clock", .run = "Run", .starts = true}); // which run does instead
    Clock clock{.rig = rig, .at = 1000.0};
    clock.send_beats(4);
    clock.run();
    CHECK_FALSE(rig.playing());
    const double on = clock.at + 100.0;
    clock.send(1);
    clock.run();
    rig.gate(2, on, 2.0 * rate); // four beats, from just after a pulse
    clock.send_beats(5);
    clock.run();
    CHECK_FALSE(rig.playing());
    CHECK(std::abs(rig.beats() - (4.0 - 0.25 + 100.0 / 24'000.0)) < 0.01);

    rig.gate(2, clock.at - 50.0, 1.0e9);
    const double before = rig.beats();
    clock.send(4);
    clock.run();
    CHECK(rig.playing());
    CHECK(std::abs(clock.off_ms(before + 1.0)) < 0.2);
}

TEST_CASE("Reset makes the modular's next pulse the start of the song, or of the loop",
          "[engine][SYNC-18]")
{
    const bool loops = GENERATE(false, true);
    CAPTURE(loops);
    const double start = loops ? 8.0 : 0.0;
    Rig rig({.clock = "Clock", .reset = "Reset"}, loops);
    Clock clock{.rig = rig, .at = 1000.0};
    clock.send_beats(4);
    clock.run();
    REQUIRE(rig.engine.transport().play());
    clock.send(7);
    clock.run();
    CHECK(std::abs(clock.off_ms(1.75)) < 0.2);

    // Before the pulse, with it, and just after it.
    for (const double off : {-2000.0, 0.0, 60.0}) {
        CAPTURE(off);
        if (off < 0.0) {
            clock.send(1); // so that there is time before the next
        }
        rig.gate(1, clock.at + off);
        const double before = rig.beats();
        if (off < 0.0) {
            rig.run_to(clock.at - 200.0);
            CHECK(rig.beats() > before); // it goes on until there
        }
        clock.send(5);
        clock.run();
        CHECK(rig.playing());
        CHECK(std::abs(clock.off_ms(start + 1.25)) < 0.2);
    }

    // While it stands, at once.
    REQUIRE(rig.engine.transport().stop());
    clock.send(1);
    clock.run();
    CHECK(rig.beats() > start);
    rig.gate(1, clock.at);
    clock.send(1);
    clock.run();
    CHECK_FALSE(rig.playing());
    CHECK(rig.beats() == start);
}

TEST_CASE("The modular's clock is lost and found as MIDI clock is", "[engine][SYNC-17][SYNC-13]")
{
    Rig rig({.clock = "Clock"});
    Clock clock{.rig = rig, .at = 1000.0};
    clock.send_beats(8);
    clock.run();
    REQUIRE(rig.engine.transport().play());
    clock.send_beats(4);
    clock.run();
    CHECK(rig.lost == 0);
    clock.at += 6.0 * clock.period() * 4.0; // six beats without one, on which it plays
    clock.run();
    CHECK(rig.lost == 1);
    CHECK(rig.playing());
    CHECK(rig.engine.transport().state().clock_lost);
    CHECK(std::abs(clock.off_ms(10.0)) < 1.0);
    clock.send_beats(4);
    clock.run();
    CHECK_FALSE(rig.engine.transport().state().clock_lost);
    CHECK(std::abs(clock.off_ms(14.0)) < 0.2);
}

TEST_CASE("A clock of the modular needs an input that is there, and comes before MIDI clock",
          "[engine][SYNC-17][SYNC-10][SYNC-3]")
{
    Engine engine;
    const std::vector<CvInput> inputs{{.name = "Clock", .channel = 0}};
    set_hardware_inputs(engine, {}, inputs, CvClockSource{.clock = "Another"});
    CHECK_FALSE(engine.follows_clock());
    set_hardware_inputs(engine, {}, inputs, CvClockSource{.clock = "Clock"});
    CHECK(engine.follows_clock());
    CHECK_THROWS_AS(set_hardware_inputs(engine, {}, inputs, CvClockSource{.clock = "Clock",
                                                                         .pulses = 3}),
                    std::invalid_argument);
    CHECK_THROWS_AS(set_hardware_inputs(engine, {}, inputs, CvClockSource{.clock = "Clock",
                                                                         .offset_ms = 1.0e6}),
                    std::invalid_argument);

    // The song is as much behind the pulses as the offset says, or ahead of them.
    const double offset = GENERATE(-10.0, 10.0);
    Rig rig({.clock = "Clock", .offset_ms = offset});
    set_midi_inputs(rig.engine, {{.name = "Port", .sync = true}});
    Clock clock{.rig = rig, .at = 1000.0};
    clock.send_beats(8);
    clock.run();
    REQUIRE(rig.engine.transport().play());
    clock.send_beats(16);
    clock.run();
    CHECK(std::abs(clock.off_ms(16.0) + offset) < 1.1);
}

TEST_CASE("Acceptance scenario 63: the modular leads, opens a filter and starts an envelope",
          "[engine][cv][SYNC-17][SYNC-18][SYNC-13][CV-37][acceptance][scenario-63]")
{
    Rig rig({.clock = "Clock", .reset = "Reset", .run = "Run"});
    const TrackId track = rig.project.add_audio_track("Pad");
    EffectDevice closed_filter = EffectDevice::of(EffectKind::filter);
    closed_filter.values[FilterSetting::frequency] = 200.0;
    const DeviceId filter = rig.project.add_device(track, closed_filter);
    const EffectSettingDestination cutoff{.device = filter, .setting = FilterSetting::frequency};
    const TrackVolumeDestination volume{track};
    const ModulatorId in = rig.project.add_module(HardwareCvIn{.input = "Volts"});
    const ModulatorId strike = rig.project.add_module(HardwareCvIn{.input = "Gate"});
    const ModulatorId envelope = rig.project.add_module(Segments::usual());
    (void)rig.project.add_offset(ModuleOutput(in, HardwareCvIn::signal), cutoff, 0.5);
    rig.project.set_gate(envelope, ModuleOutput(strike, HardwareCvIn::gate));
    rig.project.set_track_volume(track, -30.0);
    (void)rig.project.add_offset(ModuleOutput(envelope, Segments::curve), volume, 0.3);
    rig.engine.update(rig.project);

    Clock clock{.rig = rig, .at = 1000.0};
    clock.send_beats(4);
    clock.run();
    rig.gate(2, clock.at - 50.0, 1.0e9);
    clock.send_beats(8);
    clock.run();
    CHECK(rig.playing());
    CHECK(std::abs(clock.off_ms(8.0)) < 0.5);

    // Another tempo.
    clock.bpm = 90.0;
    clock.send_beats(16);
    clock.run();
    CHECK(std::abs(rig.engine.transport().state().tempo.bpm() - 90.0) < 0.1);
    CHECK(std::abs(clock.off_ms(24.0)) < 5.0);

    // The filter goes by the voltage, and the envelope by the gate.
    const double closed = rig.engine.modulated(cutoff).value();
    rig.volts = 3.0;
    clock.send_beats(1);
    clock.run();
    const double open = rig.engine.modulated(cutoff).value();
    CHECK(open > 1.5 * closed);
    const double quiet = rig.engine.modulated(volume).value();
    rig.gate(4, clock.at, 24'000.0);
    clock.send_beats(1);
    clock.run();
    CHECK(rig.engine.modulated(volume).value() > quiet + 3.0);

    // Reset puts the song at its start, with the next pulse.
    rig.gate(1, clock.at - 50.0);
    clock.send_beats(4);
    clock.run();
    CHECK(std::abs(clock.off_ms(4.0)) < 5.0);

    // Pulled out, it is lost; put back, it is found.
    CHECK(rig.lost == 0);
    clock.at += 3.0 * rate;
    clock.run();
    CHECK(rig.lost == 1);
    CHECK(rig.engine.transport().state().clock_lost);
    clock.send_beats(8);
    clock.run();
    CHECK_FALSE(rig.engine.transport().state().clock_lost);
    CHECK(rig.engine.modulated(cutoff).value() > 1.5 * closed);
}
